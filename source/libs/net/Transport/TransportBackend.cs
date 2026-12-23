using System;
using System.Buffers.Binary;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Threading;

namespace ECS3DNetTransport;

// The wire transports ECS3DNet can speak. Selected (hardcoded) by Transport.Protocol.
public enum TransportProtocol
{
  Tcp,
  WebSocket,
  // Udp, -- coming later
}

// A backend is one self-contained implementation of the socket layer for a single wire protocol. It owns
// its own listener/connection state and socket threads; Transport just forwards the native exports to the
// selected instance. Inbound messages are pushed up to C++ via Transport.DeliverServer/DeliverClient.
//
// Everything below the handshake is transport-specific and lives in the concrete subclasses (TcpBackend,
// WebSocketBackend). What's shared - and must stay identical across transports - is the connection
// handshake/authorization policy, which lives here.
internal abstract class TransportBackend
{
  // Type bytes from FirstReservedType up are reserved: outside the C++ MessageType enum, consumed here and never
  // delivered to C++. The connection handshake is the first message on every connection, carrying [protocol
  // version, uint16 big-endian][role byte][token UTF-8]. The server answers each with ConnectAnswerType
  // [ConnectResult byte]. A connected client then sends an empty heartbeat by itself, which is how the server
  // tells an idle client from a dead one.
  protected const byte HandshakeType = 0xFF;
  protected const byte ConnectAnswerType = 0xFE;
  protected const byte HeartbeatType = 0xFD;
  protected const byte FirstReservedType = 0xFC;
  protected const byte RolePlayer = 0;
  protected const byte RoleEditor = 1;

  // Raise whenever an incompatible wire change ships; a server refuses any other version.
  internal const ushort ProtocolVersion = 3;

  // The version this backend's client sends, internal so ECS3DManagedTests can send another.
  internal ushort AnnouncedVersion = ProtocolVersion;

  // How long a refused peer is given to take its answer and close.
  private const int RefusalBoundMs = 1000;

  // Bounds a whole connect attempt, the server's answer included. Comfortably under the callers' 15 s retry
  // budget so several attempts fit, and long enough for a real WAN handshake. Unbounded, one attempt against a
  // host that routes but never answers runs to the OS connect timeout (~21 s on Windows) and outlives the whole
  // budget on its own.
  internal int ConnectTimeoutMs = 3000;

  // The liveness timings, internal so ECS3DManagedTests can shrink them.
  internal int HeartbeatIntervalMs = 5000;
  internal int SilenceTimeoutMs = 20000;

  // The current client connection's heartbeat thread, for ECS3DManagedTests to watch it end.
  internal volatile Thread? ClientHeartbeatThread;

  // Lets a test hold a client's receive thread before its first read.
  internal Action? ClientReceiveStarting;

  private PeriodicThread? _silenceCheck;

  // clientTimeoutSeconds of 0 never drops a silent peer.
  public void SetClientTimeout(int clientTimeoutSeconds)
  {
    SilenceTimeoutMs = clientTimeoutSeconds * 1000;
  }

  protected void StartSilenceCheck()
  {
    if (SilenceTimeoutMs <= 0)
    {
      return;
    }

    // About once a second, so a drop comes within a second of the timeout.
    var interval = Math.Clamp(SilenceTimeoutMs / 5, 10, 1000);
    var clock = new SilenceClock(interval, Environment.TickCount64);
    _silenceCheck = new PeriodicThread(interval, "ecs3d-net-silence",
      () => CheckSilence(clock.Stalled(Environment.TickCount64)));
  }

  protected void StopSilenceCheck()
  {
    Interlocked.Exchange(ref _silenceCheck, null)?.Stop();
  }

  // Drops the silent connections, or after a stall gives every connection a fresh start instead.
  protected abstract void CheckSilence(bool stalled);

  // Started by a client's receive thread, which stops it when the connection ends.
  private protected PeriodicThread StartClientHeartbeat(SendQueue outbox, byte[] beat)
  {
    var heartbeat = new PeriodicThread(HeartbeatIntervalMs, "ecs3d-net-heartbeat",
      () => outbox.EnqueueIfIdle(beat));
    ClientHeartbeatThread = heartbeat.Thread;

    return heartbeat;
  }

  // The connection caps, internal so ECS3DManagedTests can shrink them. A connection counts
  // against the caps from accept, so one still in its handshake counts too.
  internal int MaxConnections = 100;
  internal int MaxConnectionsPerAddress = 32;

  private protected readonly ConnectionLimiter Limiter = new();
  private protected readonly Refusals Refusing = new(8);
  private protected readonly RateLimitedLog Rejections = new(3, 1000, () => Environment.TickCount64);

  // Applies to connections accepted from now on.
  public void SetConnectionCaps(int maxConnections, int maxConnectionsPerAddress)
  {
    MaxConnections = maxConnections;
    MaxConnectionsPerAddress = maxConnectionsPerAddress;
  }

  // The most a single inbound message may be before the connection is dropped. A peer declares its own
  // frame length, so without a ceiling a peer that has not even handshaked yet can name any number and
  // have the server allocate it - four bytes of input for gigabytes of memory, repeatable per connection.
  //
  // Generous rather than tight: the largest legitimate message is a full project snapshot, which carries
  // every scene, prefab body and asset record, and the point is to refuse the absurd rather than to
  // predict the biggest real project. Shared here so both transports refuse the same thing.
  //
  // This is the handshake-authorized ceiling for an edit server's editor and for outbound messages; a player
  // is held to PlayerLimits instead.
  //
  // Note this bounds the declared length, not the memory: a message at the ceiling is held two or three
  // times over while it is assembled and copied out, so budget a multiple of this rather than this.
  protected const int MaxMessageBytes = 64 * 1024 * 1024;

  // The most outbound bytes one connection may have queued before it is dropped. One maximum-size message
  // always fits an empty queue, and a backlog past the size of one maximum message means the peer has
  // fallen hopelessly behind.
  protected const long DefaultMaxQueuedSendBytes = MaxMessageBytes;

  // The most a client may have waiting to be sent, not counting droppable messages, before the connection
  // is closed. Internal and mutable so ECS3DManagedTests can shrink it.
  internal long MaxQueuedClientBytes = 4L * MaxMessageBytes;

  // How long ClientDisconnect lets queued messages reach the server before it closes the socket anyway.
  // Internal and mutable so ECS3DManagedTests can change it.
  internal int ClientFlushTimeoutMs = 1000;

  // Lets a test act once ClientDisconnect has stopped delivery and begun to flush.
  internal Action? ClientFlushStarted;

  // The handshake is [version][role byte][token], so it has no business being large - and it is the one frame
  // read before the peer has been authorized at all. Capping it separately means the pre-auth surface is
  // a few kilobytes rather than the whole ceiling above, which everything after the handshake gets.
  protected const int MaxHandshakeBytes = 4 * 1024;

  // Bounds how long an accepted socket may sit unauthorized before it is dropped. Without this, a peer
  // that opens a connection and sends nothing holds a thread and a socket forever. One deadline covers the
  // whole pre-auth stage in both backends.
  protected const int DefaultHandshakeTimeoutMs = 5000;

  // Instance copy of the default above, internal so ECS3DManagedTests can change it.
  internal int HandshakeTimeoutMs = DefaultHandshakeTimeoutMs;

  // An outbound message over the ceiling would be refused by every peer that received it, and refused
  // silently - the receiving loop cannot tell an over-long frame from a closed socket. Caught at the
  // sender instead, where there is something useful to say about it.
  protected static bool TooLargeToSend(int len)
  {
    if (1 + len <= MaxMessageBytes)
    {
      return false;
    }

    Transport.Log(TransportLogLevel.Error, $"Refusing to send a {1 + len} byte message; the limit is {MaxMessageBytes}.");

    return true;
  }

  // drained is whether the sender finished its queue inside the flush bound.
  protected void LogQueuedLoss(bool drained)
  {
    Transport.Log(TransportLogLevel.Warn, drained
      ? "The connection failed while disconnecting; queued messages are lost."
      : $"The server did not take the queued messages within {ClientFlushTimeoutMs} ms; they are lost.");
  }

  protected void LogUnconfirmedClose()
  {
    Transport.Log(TransportLogLevel.Warn,
      $"The server did not close the connection within {ClientFlushTimeoutMs} ms; the last messages may be lost.");
  }

  // editMode is the launch-capability gate: only an edit-mode server may grant Role.editor at the
  // handshake, and only when the presented token matches expectedToken (see TryAuthorizeHandshake). Set at ServerStart.
  // Internal (rather than protected) so ECS3DManagedTests can drive TryAuthorizeHandshake directly against a concrete
  // backend instance via InternalsVisibleTo (see Transport/AssemblyInfo.cs).
  internal bool EditMode;
  internal string ExpectedToken = "";
  // The interface ServerStart listens on; any interface by default.
  internal IPAddress BindAddress = IPAddress.Any;

  // Windows lets a loopback listener share a port with a wildcard one unless both are exclusive, and the loopback
  // one then takes the local connections. Elsewhere the default reuse behavior is kept, for quick restarts.
  internal static TcpListener CreateListener(IPAddress address, int port)
  {
    var listener = new TcpListener(address, port);

    if (OperatingSystem.IsWindows())
    {
      listener.ExclusiveAddressUse = true;
    }

    return listener;
  }

  // Inbound limits after the handshake, chosen per connection by LimitsFor.
  internal InboundLimits PlayerLimits = InboundLimits.Player(InboundLimits.DefaultPlayerMaxMessageBytes,
    InboundLimits.DefaultPlayerBytesPerSecond);
  internal InboundLimits EditorLimits = InboundLimits.Editor(MaxMessageBytes);

  // A play server admits an editor without a token, so only an edit server's editor gets the editor limits.
  internal InboundLimits LimitsFor(byte grantedRole)
  {
    return grantedRole == RoleEditor && EditMode ? EditorLimits : PlayerLimits;
  }

  // Clamped to what a message may be at all; a rate of 0 or less means unlimited.
  internal void SetPlayerLimits(int maxMessageBytes, int bytesPerSecond)
  {
    PlayerLimits = InboundLimits.Player(Math.Clamp(maxMessageBytes, 1, MaxMessageBytes), bytesPerSecond);
  }

  // Returns the port actually bound (differs from port when port is 0). Throws if the listener cannot start.
  public abstract int ServerStart(int port, bool editMode, string expectedToken);
  public abstract void ServerStop();
  public abstract int ServerConnectionCount();
  public abstract void ServerBroadcast(byte type, nint data, int len);

  // Closes one connection; its receive loop delivers the disconnect. A connId that is gone is ignored.
  public abstract void ServerDisconnect(int connId);

  // Sends to exactly the connIdCount connections named by connIds (a native int32 array), rather than
  // every connection like ServerBroadcast - for data only those connections may see (a join's snapshot, the
  // server's own log for editors). One call for the whole fan-out. Sends are queued per connection and
  // written by each connection's own sender thread, so this never blocks the caller on a slow peer. A connId
  // that has since disconnected is silently skipped.
  public abstract void ServerSendToMany(nint connIds, int connIdCount, byte type, nint data, int len);

  public abstract byte ClientConnect(string host, int port, byte role, string token);
  public abstract void ClientDisconnect();

  // Queues the message for the connection's sender thread, so the caller never blocks on the server. A
  // droppable one may be discarded in favor of newer ones while the server is behind.
  public abstract void ClientSend(byte type, nint data, int len, bool droppable);

  // Decides whether a connection whose first frame is (type, payload) is allowed onto the server at all.
  // The frame must be a handshake of this version. Players connect freely. An editor is admitted too - even
  // against a non-edit server, where it gets a read-only view (the server simply honors no edits from it).
  // Hard rejections: a wrong frame type or shape, another protocol version, a role that is neither player nor
  // editor, and an editor offering the wrong token to an edit server that configured one. The token is
  // compared in constant time. grantedRole is always one of our own constants, never the byte the peer
  // sent, and is only meaningful when this returns Accepted. Whether an admitted editor may actually edit is
  // conveyed separately via editStatus.
  // Internal (rather than protected) so ECS3DManagedTests can call it directly against a concrete backend
  // instance via InternalsVisibleTo (see Transport/AssemblyInfo.cs).
  internal ConnectResult TryAuthorizeHandshake(byte type, byte[] payload, out byte grantedRole)
  {
    grantedRole = RolePlayer;

    if (type != HandshakeType || payload.Length < 3)
    {
      return ConnectResult.BadHandshake;
    }

    if (BinaryPrimitives.ReadUInt16BigEndian(payload) != ProtocolVersion)
    {
      return ConnectResult.WrongVersion;
    }

    var role = payload[2];
    if (role == RolePlayer)
    {
      return ConnectResult.Accepted;
    }

    if (role != RoleEditor)
    {
      return ConnectResult.BadHandshake;
    }

    if (EditMode && ExpectedToken.Length != 0)
    {
      var presented = new ReadOnlySpan<byte>(payload, 3, payload.Length - 3);

      if (!CryptographicOperations.FixedTimeEquals(presented, Encoding.UTF8.GetBytes(ExpectedToken)))
      {
        return ConnectResult.WrongToken;
      }
    }

    grantedRole = RoleEditor;

    return ConnectResult.Accepted;
  }

  protected byte[] HandshakePayload(byte role, string token)
  {
    var tokenBytes = Encoding.UTF8.GetBytes(token);

    var payload = new byte[3 + tokenBytes.Length];
    BinaryPrimitives.WriteUInt16BigEndian(payload, AnnouncedVersion);
    payload[2] = role;
    Array.Copy(tokenBytes, 0, payload, 3, tokenBytes.Length);

    return payload;
  }

  // The result a server's first frame carries; Failed for anything that is not an answer.
  private protected static ConnectResult ReadAnswer(byte type, byte[] payload)
  {
    if (type != ConnectAnswerType || payload.Length != 1 || !Enum.IsDefined((ConnectResult)payload[0]))
    {
      return ConnectResult.Failed;
    }

    return (ConnectResult)payload[0];
  }

  private protected static ConnectResult FailureFrom(Exception error)
  {
    for (Exception? e = error; e != null; e = e.InnerException)
    {
      if (e is SocketException socketError)
      {
        return socketError.SocketErrorCode switch
        {
          SocketError.ConnectionRefused => ConnectResult.Refused,
          SocketError.TimedOut => ConnectResult.TimedOut,
          _ => ConnectResult.Failed,
        };
      }
    }

    return ConnectResult.Failed;
  }

  // Writes a refusal, ends the send side, then reads until the peer closes. Closing with unread bytes waiting
  // resets the connection, which can lose the answer before the peer reads it.
  private protected static void AnswerAndLinger(TcpClient client, byte[] answer)
  {
    client.SendTimeout = RefusalBoundMs;
    var stream = client.GetStream();
    stream.Write(answer, 0, answer.Length);
    client.Client.Shutdown(SocketShutdown.Send);

    var deadline = Environment.TickCount64 + RefusalBoundMs;
    var discard = new byte[1024];
    while (Environment.TickCount64 < deadline)
    {
      stream.ReadTimeout = (int)Math.Max(1, deadline - Environment.TickCount64);
      if (stream.Read(discard, 0, discard.Length) <= 0)
      {
        return;
      }
    }
  }

  // Logged when C++ will not queue a message because too much from this connection is already waiting.
  protected static void LogQueueFull(int connId)
  {
    Transport.Log(TransportLogLevel.Warn,
      $"Dropping connection {connId}: its messages waiting to be handled reached the queue limit.");
  }

  // Claims a slot for a just-accepted socket. Over a cap, the socket is handed to a refusal thread, which
  // runs answer, and this returns false. Never blocks the accept thread.
  private protected bool TryClaimSlot(TcpClient client, Action<TcpClient, ConnectResult> answer,
    out IPAddress address)
  {
    address = IPAddress.None;
    try
    {
      address = ((IPEndPoint)client.Client.RemoteEndPoint!).Address;
    }
    catch
    {
      // Already gone.
      try { client.Close(); } catch { /* ignore */ }
      return false;
    }

    var result = Limiter.TryClaim(address, MaxConnections, MaxConnectionsPerAddress);
    if (result == ConnectResult.Accepted)
    {
      return true;
    }

    Rejections.Warn($"Rejected a connection: {result}.");
    Refusing.Run(client, refused => answer(refused, result));

    return false;
  }

  private protected static long RefusalDeadline()
  {
    return Environment.TickCount64 + RefusalBoundMs;
  }

  // How long ServerStop/DisconnectClient wait for a socket thread to exit after its socket is closed.
  // Bounded so a stuck thread (e.g. one wedged in native socket teardown) cannot hang process shutdown;
  // logged as a warning when it fires, since it should not happen in the normal case. Shared by both
  // backends' shutdown paths.
  protected const int ShutdownJoinTimeoutMs = 3000;

  // Waits for thread until deadline, an Environment.TickCount64 value. True when there is nothing left to
  // wait for; the calling thread itself counts as that, as joining it would deadlock.
  protected static bool JoinUntil(Thread? thread, long deadline)
  {
    if (thread == null || thread == Thread.CurrentThread || !thread.IsAlive)
    {
      return true;
    }

    return thread.Join((int)Math.Clamp(deadline - Environment.TickCount64, 0, int.MaxValue));
  }

  // Waits up to ShutdownJoinTimeoutMs for thread to exit, logging a warning if it takes longer than that
  // instead of waiting past it. A no-op for null, an already-finished thread, or the calling thread
  // itself - joining the current thread would deadlock, and ServerStop/DisconnectClient could in
  // principle be reached from a callback running on one of these threads.
  internal static void JoinThread(Thread? thread, string label)
  {
    if (thread == null || thread == Thread.CurrentThread || !thread.IsAlive)
    {
      return;
    }

    if (!thread.Join(ShutdownJoinTimeoutMs))
    {
      Transport.Log(TransportLogLevel.Warn,
        $"Timed out after {ShutdownJoinTimeoutMs} ms waiting for the {label} thread to exit during shutdown.");
    }
  }
}
