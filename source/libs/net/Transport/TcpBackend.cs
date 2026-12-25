using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Threading;

namespace ECS3DNetTransport;

// Raw-TCP backend. Each message is framed on the wire as a 4-byte big-endian length (1 type byte +
// payload) followed by the bytes. Inbound delivery is push: a per-connection thread reads frames and
// invokes the C++ callback (via Transport.DeliverServer/DeliverClient) on the socket thread. Server outbound
// is queued per connection and written by that connection's own sender thread, so the tick thread never
// blocks on a peer; the client queues the same way, so the thread that draws never blocks on the server.
internal sealed class TcpBackend : TransportBackend
{
  // -- Server --
  private TcpListener? _listener;
  private Thread? _acceptThread;
  private volatile bool _serverRunning;
  private int _boundPort;

  private readonly List<Connection> _clients = new();
  // Accepted sockets that have not yet cleared the handshake. Tracked separately from _clients so an
  // unauthorized peer is never on the broadcast list, and so ServerStop still closes it.
  private readonly List<TcpClient> _pending = new();
  private readonly object _clientsLock = new();

  // Every per-connection receive thread the accept loop has started, so ServerStop can join them all
  // before returning - closing a socket only unblocks the thread's read, it doesn't wait for the thread
  // to actually exit. A finished thread removes itself here from its own cleanup path.
  private readonly List<Thread> _connectionThreads = new();

  // A socket that cleared the handshake, paired with the id C++ knows it by so a send that fails on the
  // broadcast path can name the connection it dropped. A class rather than a record on purpose: the
  // broadcast snapshot and the receive loop both drop a connection with List.Remove, which must match by
  // reference identity so it removes that one connection and nothing that merely looks like it.
  private sealed class Connection(TcpClient client, int connId, SendQueue outbox)
  {
    public readonly TcpClient Client = client;
    public readonly int ConnId = connId;
    public readonly SendQueue Outbox = outbox;
    // Drains Outbox onto the socket. Set once, before the connection joins the broadcast list.
    public Thread? Sender;
    public readonly PeerLiveness Liveness = new();
  }

  // A stable, monotonically-increasing id handed to each accepted connection, surfaced to C++ on every
  // inbound message so the server can keep per-client state (e.g. input). Never reused within a run.
  private int _nextConnId;

  // How long one socket send to one peer may block that peer's own sender thread before the peer is
  // dropped. It applies per underlying send, not per message, so a peer that drips a few bytes at a time is
  // caught by MaxQueuedSendBytes instead. The tick thread never waits on it: it only queues. Two seconds
  // because a peer that takes nothing for that long has stopped draining its socket.
  // Internal and mutable so ECS3DManagedTests can shorten it; the default is the production value.
  internal int SendTimeoutMs = 2000;

  // Instance copy of the shared default, internal so ECS3DManagedTests can shrink it.
  internal long MaxQueuedSendBytes = DefaultMaxQueuedSendBytes;

  // When set, accepted sockets get this send buffer size instead of the OS default, which some platforms
  // auto-tune large enough that a stalled peer never blocks a send. Left unset in production.
  internal int? AcceptedSendBufferBytes;

  // Lets a test hold a connection's thread between closing its socket and delivering its disconnect.
  internal Action<int>? ServerConnectionExiting;

  private static readonly byte[] HeartbeatFrame = FrameBytes(HeartbeatType, []);

  // -- Client --
  // One object per connection, so a swap moves the socket, its queue and its sender together and a sender
  // only ever writes to its own socket.
  private sealed class ClientLink(TcpClient client, SendQueue outbox)
  {
    public readonly TcpClient Client = client;
    // Taken before either thread starts: GetStream throws once the send side is shut down, which would end a
    // receive thread that had yet to read and skip the wait for the server to close.
    public readonly NetworkStream Stream = client.GetStream();
    public readonly SendQueue Outbox = outbox;
    // Set once, before the link is published.
    public Thread? Sender;
    // Set while ClientDisconnect flushes, so what still arrives is no longer delivered.
    public volatile bool Closing;
  }

  private ClientLink? _link;
  private Thread? _clientThread;
  private volatile bool _clientRunning;

  public override int ServerStart(int port, bool editMode, string expectedToken)
  {
    if (_serverRunning)
    {
      return _boundPort;
    }

    EditMode = editMode;
    ExpectedToken = expectedToken;

    _listener = CreateListener(BindAddress, port);

    try
    {
      _listener.Start();
    }
    catch
    {
      // Leave the backend not running so a later ServerStart can succeed.
      try { _listener.Stop(); } catch { /* never started */ }
      _listener = null;
      throw;
    }

    var boundPort = BoundPort();
    _boundPort = boundPort;
    _serverRunning = true;
    StartSilenceCheck();
    Refusing.Open();

    _acceptThread = new Thread(AcceptLoop) { IsBackground = true, Name = "ecs3d-net-accept" };
    _acceptThread.Start();

    Transport.Log(TransportLogLevel.Info,
      $"TCP server listening on port {boundPort} at {BindAddress} (editMode={EditMode}).");

    return boundPort;
  }

  // Null while the server is not listening.
  internal IPEndPoint? ListenerEndpoint => (IPEndPoint?)_listener?.LocalEndpoint;

  private int BoundPort()
  {
    return ((IPEndPoint)_listener!.LocalEndpoint).Port;
  }

  public override void ServerStop()
  {
    try { _listener?.Stop(); } catch { /* already closed */ }
    _listener = null;

    Thread[] connectionThreads;
    lock (_clientsLock)
    {
      // Flipped under the same lock AcceptLoop checks it (and registers a new connection's thread) under,
      // and before the _connectionThreads snapshot below: either AcceptLoop's check runs first and its
      // thread is already in the list this snapshot walks, or this flip runs first and AcceptLoop's check
      // sees _serverRunning false and closes that socket without ever starting a thread. There is no
      // ordering where a thread starts without being one this call joins.
      _serverRunning = false;

      foreach (var conn in _clients)
      {
        try { conn.Client.Close(); } catch { /* ignore */ }
      }

      _clients.Clear();

      foreach (var client in _pending)
      {
        try { client.Close(); } catch { /* ignore */ }
      }

      _pending.Clear();

      connectionThreads = _connectionThreads.ToArray();
    }

    // Closing the sockets above only unblocks each thread's blocked read/accept; it does not wait for the
    // thread to actually finish. Join here so ServerStop (and therefore NetServer::stop, and therefore
    // ServerApp's destructor) does not return while a socket thread can still call back into the C++
    // NetServer it is tearing down.
    StopSilenceCheck();
    JoinThread(_acceptThread, "accept");
    Refusing.Stop();
    foreach (var thread in connectionThreads)
    {
      JoinThread(thread, "connection");
    }

    _acceptThread = null;
  }

  public override int ServerConnectionCount()
  {
    lock (_clientsLock)
    {
      return _clients.Count;
    }
  }

  public override void ServerDisconnect(int connId)
  {
    Connection? target;
    lock (_clientsLock)
    {
      target = _clients.Find(conn => conn.ConnId == connId);
    }

    if (target != null)
    {
      Reap(target);
    }
  }

  public override void ServerBroadcast(byte type, nint data, int len)
  {
    if (TooLargeToSend(len))
    {
      return;
    }

    var frame = Frame(type, data, len);

    // The fan-out runs off a snapshot so queuing happens outside _clientsLock.
    Connection[] clients;
    lock (_clientsLock)
    {
      clients = _clients.ToArray();
    }

    Enqueue(clients, frame);
  }

  public override void ServerSendToMany(nint connIds, int connIdCount, byte type, nint data, int len)
  {
    if (connIdCount <= 0 || TooLargeToSend(len))
    {
      return;
    }

    var ids = new int[connIdCount];
    Marshal.Copy(connIds, ids, 0, connIdCount);
    var idSet = new HashSet<int>(ids);

    // Same snapshot shape as ServerBroadcast, just filtered to the named connections instead of every
    // connection.
    var targets = new List<Connection>(idSet.Count);
    lock (_clientsLock)
    {
      foreach (var conn in _clients)
      {
        if (idSet.Contains(conn.ConnId))
        {
          targets.Add(conn);
        }
      }
    }

    if (targets.Count == 0)
    {
      // Every named connection has since disconnected - nothing to send to, and no point building a frame.
      return;
    }

    Enqueue(targets.ToArray(), Frame(type, data, len));
  }

  // Shared by ServerBroadcast and ServerSendToMany. The one frame is shared by every queue, which is safe
  // because it is never mutated after it is built. A peer whose queue is already backed up past the cap has
  // fallen hopelessly behind and is dropped.
  private void Enqueue(Connection[] targets, byte[] frame)
  {
    foreach (var conn in targets)
    {
      if (!conn.Outbox.TryEnqueue(frame) && Reap(conn))
      {
        Transport.Log(TransportLogLevel.Warn,
          $"Dropping connection {conn.ConnId}: {MaxQueuedSendBytes} bytes are already waiting to be sent to it.");
      }
    }
  }

  // Runs on the connection's sender thread. Each write is bounded by the socket's SendTimeout, so a peer
  // that stops reading costs only this thread until it is dropped.
  private void SendLoop(Connection conn)
  {
    while (conn.Outbox.Take() is { } frame)
    {
      var sent = false;
      try
      {
        conn.Client.GetStream().Write(frame, 0, frame.Length);
        sent = true;
      }
      catch
      {
        // The connection dropped mid-send, or the peer did not accept the frame inside SendTimeoutMs.
      }

      if (!sent)
      {
        if (Reap(conn))
        {
          Transport.Log(TransportLogLevel.Warn,
            $"Dropping connection {conn.ConnId}: the send failed or timed out.");
        }

        return;
      }
    }
  }

  // Closes a connection and takes it off the broadcast list. Called from the tick thread (queue overflow)
  // and from the connection's sender thread (failed send). True only when this call is the one that
  // removed it: a peer that closed itself is reaped by its own receive loop, and that is an ordinary
  // disconnect rather than something to warn about.
  //
  // Closing the socket makes the connection's blocked read throw, and ServerReceiveLoop's exit path owns
  // the DeliverServerDisconnect for it - delivering one here too would free the player slot twice. Closing
  // an already-closed socket is harmless.
  //
  // Removed before closing: the close wakes the sender and the receive loop, and either of them removing
  // the connection first would make this call return false and lose the reason it was dropped.
  private bool Reap(Connection conn)
  {
    bool removed;
    lock (_clientsLock)
    {
      // By reference rather than by index: the list may have changed since the broadcast's snapshot.
      removed = _clients.Remove(conn);
    }

    try { conn.Client.Close(); } catch { /* ignore */ }

    return removed;
  }

  protected override void CheckSilence(bool stalled)
  {
    Connection[] connections;
    lock (_clientsLock)
    {
      connections = _clients.ToArray();
    }

    foreach (var conn in connections)
    {
      if (stalled)
      {
        conn.Liveness.Heard();
      }
      else if (conn.Liveness.IsSilent(SilenceTimeoutMs) && Reap(conn))
      {
        Transport.Log(TransportLogLevel.Warn,
          $"Dropping connection {conn.ConnId}: nothing arrived from it for {SilenceTimeoutMs} ms.");
      }
    }
  }

  private static void RefuseOverCap(TcpClient client, ConnectResult result)
  {
    AnswerAndLinger(client, FrameBytes(ConnectAnswerType, [(byte)result]));
  }

  private void AcceptLoop()
  {
    while (_serverRunning)
    {
      TcpClient client;
      try
      {
        client = _listener!.AcceptTcpClient();
      }
      catch
      {
        break;
      }

      client.NoDelay = true;

      if (AcceptedSendBufferBytes.HasValue)
      {
        client.SendBufferSize = AcceptedSendBufferBytes.Value;
      }

      // A socket defaults to no send timeout at all; this bounds each write the connection's sender
      // thread makes.
      client.SendTimeout = SendTimeoutMs;

      if (!TryClaimSlot(client, RefuseOverCap, out var address))
      {
        continue;
      }

      var connId = Interlocked.Increment(ref _nextConnId);

      // Not added to _clients yet - it has not proven itself with a handshake, and _clients is the
      // broadcast list. Tracked in _pending instead so ServerStop can still close it.
      var thread = new Thread(() => ServerReceiveLoop(client, connId, address))
      {
        IsBackground = true,
        Name = "ecs3d-net-client"
      };

      // ServerStop can run concurrently with this: it may have already taken _clientsLock, closed and
      // cleared _pending, snapshotted _connectionThreads and returned by the time a connection that was
      // queued by the OS just before _listener.Stop() reaches here. Checking _serverRunning and
      // registering both the pending socket and this thread in the one critical section ServerStop also
      // flips the flag and takes its snapshot under closes that window: either this call finds the flag
      // already false and closes the socket without ever starting a thread, or it registers the thread
      // before ServerStop can take its snapshot - there is no ordering where a thread starts without
      // being one ServerStop goes on to join.
      bool accepted;
      lock (_clientsLock)
      {
        accepted = _serverRunning;
        if (accepted)
        {
          _pending.Add(client);
          _connectionThreads.Add(thread);
        }
      }

      if (!accepted)
      {
        try { client.Close(); } catch { /* ignore */ }
        Limiter.Release(address);
        continue;
      }

      thread.Start();
    }
  }

  // Reads and answers the handshake. Returns the connection once it is on the broadcast list, else null.
  private Connection? Admit(TcpClient client, NetworkStream stream, int connId, out byte grantedRole)
  {
    grantedRole = RolePlayer;

    // The first frame must be the handshake. Authorize from it (e.g. reject an editor with a bad token)
    // before delivering any protocol message to C++, and before this socket is added to the broadcast list.
    // Bounded two ways: ReceiveTimeout unblocks a syscall against a peer that sends nothing at all, and the
    // deadline below bounds the whole handshake against a peer that trickles bytes just fast enough to keep
    // individual reads from timing out (ReadExact loops per partial read, so a per-read timeout alone doesn't
    // bound the total).
    var handshakeTimeoutMs = HandshakeTimeoutMs;
    client.ReceiveTimeout = handshakeTimeoutMs;
    var handshakeDeadline = Environment.TickCount64 + handshakeTimeoutMs;
    if (!ReadFrame(stream, out var handshakeType, out var handshakePayload, MaxHandshakeBytes, handshakeDeadline,
          BodyReadTimeoutMs))
    {
      Rejections.Warn("Rejected a connection that failed the handshake.");
      return null;
    }

    var result = TryAuthorizeHandshake(handshakeType, handshakePayload, out grantedRole);
    if (result != ConnectResult.Accepted)
    {
      Rejections.Warn($"Rejected a connection that failed the handshake. ({result})");
      AnswerAndLinger(client, FrameBytes(ConnectAnswerType, [(byte)result]));
      return null;
    }

    // The handshake was authorized: tell the native side which role this connection was actually granted, so
    // it can enforce that role on every later message rather than trusting one the sender claims.
    Transport.DeliverServerAuthorized(connId, grantedRole);

    client.ReceiveTimeout = 0;

    var admitted = new Connection(client, connId, new SendQueue(MaxQueuedSendBytes));
    admitted.Sender = new Thread(() => SendLoop(admitted)) { IsBackground = true, Name = "ecs3d-net-send" };
    // Queued before the connection can be broadcast to, so it is the first frame the peer gets.
    admitted.Outbox.TryEnqueue(FrameBytes(ConnectAnswerType, [(byte)ConnectResult.Accepted]));
    admitted.Sender.Start();

    lock (_clientsLock)
    {
      _pending.Remove(client);
      _clients.Add(admitted);
    }

    return admitted;
  }

  private void ServerReceiveLoop(TcpClient client, int connId, IPAddress address)
  {
    Connection? conn = null;

    try
    {
      var stream = client.GetStream();
      conn = Admit(client, stream, connId, out var grantedRole);

      if (conn != null)
      {
        ReadUntilClosed(stream, conn, LimitsFor(grantedRole));
      }
    }
    catch
    {
      // fall through to cleanup
    }

    lock (_clientsLock)
    {
      if (conn != null)
      {
        _clients.Remove(conn);
      }

      _pending.Remove(client);
    }

    try { client.Close(); } catch { /* ignore */ }
    Limiter.Release(address);

    try
    {
      ServerConnectionExiting?.Invoke(connId);

      // Let the server release any player slot bound to this connection. A no-op on the C++ side if the
      // connection never joined (e.g. a rejected handshake), since it holds no slot for it.
      Transport.DeliverServerDisconnect(connId);
    }
    finally
    {
      if (conn != null)
      {
        // After the delivery, so a sender slow to leave a blocked Write cannot hold the disconnect past
        // ServerStop's bounded join. Still before this thread leaves _connectionThreads, so that join
        // covers the sender too.
        conn.Outbox.Close();
        JoinThread(conn.Sender, "send");
      }

      // Last, so ServerStop's join covers this thread through the delivery above. Removed any earlier, a
      // stop that raced the exit would return before the callback, which could then land in the next
      // registrant of the transport callbacks (the next test, or a NetServer after it cleared its
      // active-server pointer).
      lock (_clientsLock)
      {
        _connectionThreads.Remove(Thread.CurrentThread);
      }
    }
  }

  private void ReadUntilClosed(NetworkStream stream, Connection conn, InboundLimits limits)
  {
    var budget = new InboundBudget(conn.ConnId, limits, () => Environment.TickCount64);
    Action heard = conn.Liveness.Heard;

    while (_serverRunning)
    {
      if (!ReadFrame(stream, out var type, out var payload, limits.MaxMessageBytes,
            bodyReadTimeoutMs: BodyReadTimeoutMs, budget: budget, progressed: heard))
      {
        return;
      }

      heard();

      if (type < FirstReservedType && !Transport.DeliverServer(conn.ConnId, type, payload))
      {
        LogQueueFull(conn.ConnId);
        return;
      }
    }
  }

  public override byte ClientConnect(string host, int port, byte role, string token)
  {
    if (_clientRunning)
    {
      return (byte)ConnectResult.Accepted;
    }

    var deadline = Environment.TickCount64 + ConnectTimeoutMs;
    ConnectResult result;
    TcpClient? client = null;
    try
    {
      client = new TcpClient();

      // Scoped to the connect alone: disposing the source kills its pending timer, so a slow but
      // successful connect cannot be aborted once the connection is live.
      using (var connectCts = new CancellationTokenSource(ConnectTimeoutMs))
      {
        client.ConnectAsync(host, port, connectCts.Token).AsTask().GetAwaiter().GetResult();
      }

      client.NoDelay = true;

      // Send version + role + token as the first frame so the server can authorize this connection (in
      // particular grant Role.editor) before any protocol message. Same wire format everywhere.
      SendHandshake(client, role, token);
      result = AwaitAnswer(client, deadline);

      if (result != ConnectResult.Accepted)
      {
        Transport.Log(TransportLogLevel.Warn, $"Connection to {host}:{port} was not accepted: {result}.");
      }
    }
    catch (OperationCanceledException)
    {
      Transport.Log(TransportLogLevel.Warn, $"Connect to {host}:{port} timed out after {ConnectTimeoutMs} ms.");
      result = ConnectResult.TimedOut;
    }
    catch (Exception e)
    {
      Transport.Log(TransportLogLevel.Warn, $"Client failed to connect to {host}:{port}: {e.Message}");
      result = FailureFrom(e);
    }

    if (result != ConnectResult.Accepted)
    {
      try { client?.Close(); } catch { /* ignore */ }

      return (byte)result;
    }

    // Started after the handshake is written, so nothing can reach the socket ahead of it.
    var link = new ClientLink(client!, new SendQueue(MaxQueuedClientBytes));
    link.Sender = new Thread(() => ClientSendLoop(link)) { IsBackground = true, Name = "ecs3d-net-send" };
    link.Sender.Start();
    _link = link;
    _clientRunning = true;

    _clientThread = new Thread(() => ClientReceiveLoop(link)) { IsBackground = true, Name = "ecs3d-net-recv" };
    _clientThread.Start();

    Transport.Log(TransportLogLevel.Info, $"Connected to {host}:{port}.");
    return (byte)result;
  }

  // Reads the server's answer to the handshake, within what is left of the connect deadline. Reads exactly
  // that frame, so whatever follows it is left for the receive loop.
  private static ConnectResult AwaitAnswer(TcpClient client, long deadline)
  {
    client.ReceiveTimeout = (int)Math.Max(1, deadline - Environment.TickCount64);
    if (!ReadFrame(client.GetStream(), out var type, out var payload, MaxHandshakeBytes, deadline))
    {
      return Environment.TickCount64 >= deadline ? ConnectResult.TimedOut : ConnectResult.Failed;
    }

    client.ReceiveTimeout = 0;

    return ReadAnswer(type, payload);
  }

  public override void ClientDisconnect()
  {
    DisconnectClient();
  }

  private void DisconnectClient()
  {
    // Take ownership atomically so ClientSend queues nothing more and a racing send failure leaves the
    // socket to this call.
    var link = Interlocked.Exchange(ref _link, null);
    if (link != null)
    {
      FlushClient(link);
    }

    // Cleared after the flush, which needs the receive loop to keep reading.
    _clientRunning = false;

    link?.Outbox.Close();
    try { link?.Client.Close(); } catch { /* already closed */ }

    // Closing the socket only unblocks each thread's blocked read or write; join so this call (and
    // therefore NetClient::disconnect) does not return while the receive thread can still call back into
    // the C++ NetClient it is tearing down.
    JoinThread(_clientThread, "client receive");
    _clientThread = null;
    JoinThread(link?.Sender, "send");
  }

  // Gives the queued messages up to ClientFlushTimeoutMs to reach the server.
  private void FlushClient(ClientLink link)
  {
    var deadline = Environment.TickCount64 + ClientFlushTimeoutMs;
    link.Closing = true;
    link.Outbox.Complete();
    ClientFlushStarted?.Invoke();

    var drained = JoinUntil(link.Sender, deadline);
    if (!drained)
    {
      link.Outbox.Abandon();
    }

    if (link.Outbox.LostMessages)
    {
      LogQueuedLoss(drained);
      return;
    }

    // Only droppable messages were left behind.
    if (!drained)
    {
      return;
    }

    // Half-close, then wait for the server to close: closing a socket with unread data resets the
    // connection, which can discard what was just sent.
    try
    {
      link.Client.Client.Shutdown(SocketShutdown.Send);
    }
    catch
    {
      // The connection is already gone, so there is nothing to wait for.
      return;
    }

    if (!JoinUntil(_clientThread, deadline))
    {
      LogUnconfirmedClose();
    }
  }

  public override void ClientSend(byte type, nint data, int len, bool droppable)
  {
    var link = _link;
    if (link is null || TooLargeToSend(len))
    {
      return;
    }

    if (!link.Outbox.TryEnqueue(Frame(type, data, len), droppable) && DropClient(link))
    {
      Transport.Log(TransportLogLevel.Warn,
        $"Closing the connection: {link.Outbox.MaxQueuedBytes} bytes are already waiting to be sent to the server.");
    }
  }

  // Runs on the link's sender thread. A server that stops reading blocks only this thread.
  private void ClientSendLoop(ClientLink link)
  {
    while (link.Outbox.Take() is { } frame)
    {
      try
      {
        link.Stream.Write(frame, 0, frame.Length);
      }
      catch
      {
        // The connection is gone; closing it makes the receive loop report that.
        link.Outbox.Abandon();
        DropClient(link);
        return;
      }
    }
  }

  // Drops this link specifically, not whatever is current - a reconnect may have replaced it. False when
  // something else already took it.
  private bool DropClient(ClientLink link)
  {
    if (Interlocked.CompareExchange(ref _link, null, link) != link)
    {
      return false;
    }

    link.Outbox.Close();
    try { link.Client.Close(); } catch { /* already closed */ }

    return true;
  }

  private void ClientReceiveLoop(ClientLink link)
  {
    ClientReceiveStarting?.Invoke();
    var heartbeat = StartClientHeartbeat(link.Outbox, HeartbeatFrame);

    try
    {
      while (_clientRunning)
      {
        if (!ReadFrame(link.Stream, out var type, out var payload, bodyReadTimeoutMs: BodyReadTimeoutMs))
        {
          break;
        }

        if (type < FirstReservedType && !link.Closing)
        {
          Transport.DeliverClient(type, payload);
        }
      }
    }
    catch
    {
      // fall through
    }

    _clientRunning = false;

    // Clear before closing so ClientSend never reaches a closed instance; the CAS leaves a newer
    // connection alone.
    var previous = Interlocked.CompareExchange(ref _link, null, link);
    link.Outbox.Close();
    try { link.Client.Close(); } catch { /* already closed */ }

    heartbeat.Stop();

    // A different non-null value means a reconnect already replaced this connection; it was not lost.
    if (previous == link || previous == null)
    {
      // The single delivery point for a lost connection - the native side tells a real loss apart from
      // its own ClientDisconnect via m_disconnectRequested.
      Transport.DeliverClientDisconnect();
    }

    // Last, so a sender slow to leave a blocked write cannot delay the notice.
    JoinThread(link.Sender, "send");
  }

  // -- Framing helpers --

  private void SendHandshake(TcpClient client, byte role, string token)
  {
    var frame = FrameBytes(HandshakeType, HandshakePayload(role, token));
    client.GetStream().Write(frame, 0, frame.Length);
  }

  // Internal (rather than private) so the wire framing - a 4-byte big-endian length covering the type
  // byte plus payload, followed by the bytes - is covered directly by ECS3DManagedTests via
  // InternalsVisibleTo (see Transport/AssemblyInfo.cs) instead of through a socket.
  internal static byte[] FrameBytes(byte type, byte[] payload)
  {
    var frame = new byte[4 + 1 + payload.Length];
    BinaryPrimitives.WriteInt32BigEndian(frame, 1 + payload.Length);
    frame[4] = type;
    Array.Copy(payload, 0, frame, 5, payload.Length);

    return frame;
  }

  private static byte[] Frame(byte type, nint data, int len)
  {
    var frame = new byte[4 + 1 + len];
    BinaryPrimitives.WriteInt32BigEndian(frame, 1 + len);
    frame[4] = type;
    if (len > 0)
    {
      Marshal.Copy(data, frame, 5, len);
    }

    return frame;
  }

  // deadline is an Environment.TickCount64 value the whole frame must be read by, or null for no outer
  // bound - every caller but the handshake read leaves it null, since the steady-state message loop must
  // stay blocking and untimed.
  //
  // Internal (rather than private) so ECS3DManagedTests can decode a frame straight off a MemoryStream
  // via InternalsVisibleTo (see Transport/AssemblyInfo.cs), the counterpart to FrameBytes above.
  internal static bool ReadFrame(Stream stream, out byte type, out byte[] payload, int maxBytes = MaxMessageBytes,
    long? deadline = null, int bodyReadTimeoutMs = DefaultBodyReadTimeoutMs, InboundBudget? budget = null,
    Action? progressed = null)
  {
    type = 0;
    payload = Array.Empty<byte>();

    Span<byte> header = stackalloc byte[4];
    if (!ReadExact(stream, header, deadline))
    {
      return false;
    }

    // The length is the peer's word, and the handshake is itself a frame - so this runs for anything that
    // can open a socket, before TryAuthorizeHandshake has seen a byte. Unbounded, a length just under int.MaxValue
    // asks for a two gigabyte allocation, and the copy below holds it twice over at once. The handshake
    // read passes a far smaller ceiling than the rest, since it carries a role byte and a token.
    var bodyLen = BinaryPrimitives.ReadInt32BigEndian(header);
    if (bodyLen < 1 || !Admits(bodyLen, maxBytes, budget))
    {
      return false;
    }

    var body = ReadBody(stream, bodyLen, deadline, bodyReadTimeoutMs, progressed);
    if (body is null)
    {
      return false;
    }

    type = body[0];
    payload = new byte[bodyLen - 1];
    Array.Copy(body, 1, payload, 0, bodyLen - 1);
    return true;
  }

  // Checked on the declared length, before the body is allocated. A refusal is logged because it and a closed
  // socket are the same false to the caller.
  private static bool Admits(int bodyLen, int maxBytes, InboundBudget? budget)
  {
    var who = budget == null ? "" : $"Dropping connection {budget.ConnId}. ";

    if (bodyLen > maxBytes)
    {
      Transport.Log(TransportLogLevel.Warn, $"{who}Refused a {bodyLen} byte frame; the limit here is {maxBytes}.");
      return false;
    }

    if (budget != null && !budget.TryCharge((long)bodyLen + InboundBudget.MessageOverheadBytes))
    {
      Transport.Log(TransportLogLevel.Warn,
        $"{who}Refused a {bodyLen} byte frame; over the limit of {budget.BytesPerSecond} bytes per second.");
      return false;
    }

    return true;
  }

  // The buffer's starting size, and how far it grows past whatever has arrived once it needs to: large
  // enough that a typical message never triggers a grow, small enough that a peer sending one byte and
  // then stalling doesn't cost more than this either.
  private const int BodyReadChunkBytes = 64 * 1024;

  // How long the body read may go without a single byte of progress before the connection is dropped.
  // Applied to each individual Read call via NetworkStream.ReadTimeout, so it resets on every read rather
  // than bounding the whole frame - a real snapshot at the size ceiling over a slow link keeps making
  // progress and never trips it; only a peer that stops sending outright does. Comfortably above how long
  // even a very slow link takes to deliver one chunk (64 KiB at 7 KB/s, a 56k-modem-class rate, is under
  // 10 s), so this only fires on an actual stall.
  private const int DefaultBodyReadTimeoutMs = 20000;

  // Instance copy of the default above, internal so ECS3DManagedTests can shorten it.
  internal int BodyReadTimeoutMs = DefaultBodyReadTimeoutMs;

  // Reads a bodyLen-byte body into a buffer sized to what has actually arrived rather than to bodyLen up
  // front: it starts at min(BodyReadChunkBytes, bodyLen) and only grows (doubling, capped at bodyLen) once
  // it is full of real bytes, so a peer that declares a huge frame and then trickles it in a byte at a
  // time never costs more than roughly twice what it has actually sent, not the whole declared length.
  // A body that fits the starting size - the common case - fills it exactly with no grow and no extra
  // copy at all; a larger one costs at most O(log(bodyLen / BodyReadChunkBytes)) resize copies on top.
  private static byte[]? ReadBody(Stream stream, int bodyLen, long? deadline, int bodyReadTimeoutMs,
    Action? progressed)
  {
    var buffer = new byte[Math.Min(BodyReadChunkBytes, bodyLen)];
    var filled = 0;

    // Restored in the finally below so it never leaks into the next header read, which must stay
    // unbounded - a peer between messages is idle, not stalled.
    // Skipped for a stream that cannot time out; the deadline alone bounds it then.
    var applyTimeout = stream.CanTimeout;
    var savedTimeout = 0;
    if (applyTimeout)
    {
      savedTimeout = stream.ReadTimeout;
      stream.ReadTimeout = bodyReadTimeoutMs;
    }

    try
    {
      while (filled < bodyLen)
      {
        // Same outer bound as ReadExact uses for the handshake: a per-read timeout alone doesn't cap the
        // total when a peer trickles one byte in just under it, every time.
        if (deadline.HasValue && Environment.TickCount64 >= deadline.Value)
        {
          return null;
        }

        var deadlineBound = CapIfDeadline(stream, deadline, bodyReadTimeoutMs);

        if (filled == buffer.Length)
        {
          Array.Resize(ref buffer, Math.Min(buffer.Length * 2, bodyLen));
        }

        var toRead = Math.Min(buffer.Length - filled, bodyLen - filled);
        int n;
        try
        {
          n = stream.Read(buffer, filled, toRead);
        }
        catch (IOException ex) when (ex.InnerException is SocketException { SocketErrorCode: SocketError.TimedOut })
        {
          // No body progress inside the timeout above - the same kind of stall the ceiling in
          // TransportBackend guards against, just paced instead of declared outright. Logged like the
          // oversized-frame refusal above, since both are the same suspicious pattern: worth seeing, not
          // worth panicking over. The caller tears down only this connection, same as any other read
          // failure.
          LogBodyStall(deadlineBound, bodyReadTimeoutMs);

          return null;
        }
        catch (IOException)
        {
          return null;
        }

        if (n <= 0)
        {
          return null;
        }

        filled += n;
        // A large body still arriving counts as a sign of life.
        progressed?.Invoke();
      }
    }
    finally
    {
      if (applyTimeout)
      {
        stream.ReadTimeout = savedTimeout;
      }
    }

    // filled == bodyLen == buffer.Length here (the last grow, if any, always lands exactly on bodyLen),
    // so buffer already is the exact-length result.
    return buffer;
  }

  // CapReadTimeout when there is a deadline and the stream can time out; false (and no change) otherwise.
  private static bool CapIfDeadline(Stream stream, long? deadline, int normalMs)
  {
    return deadline.HasValue && stream.CanTimeout && CapReadTimeout(stream, deadline.Value, normalMs);
  }

  private static void LogBodyStall(bool deadlineBound, int bodyReadTimeoutMs)
  {
    Transport.Log(TransportLogLevel.Warn, deadlineBound
      ? "Dropped a connection: the handshake deadline passed before its body arrived."
      : $"Dropped a connection: no body progress for {bodyReadTimeoutMs} ms.");
  }

  // Sets the stream's read timeout to the smaller of normalMs (infinite when not positive) and the time left
  // before the deadline, at least 1 ms, so a blocking read never outlasts the deadline. Returns true when the
  // deadline, not normalMs, set the value.
  private static bool CapReadTimeout(Stream stream, long deadline, int normalMs)
  {
    var remaining = (int)Math.Clamp(deadline - Environment.TickCount64, 1, int.MaxValue);
    var deadlineBound = normalMs <= 0 || remaining < normalMs;
    stream.ReadTimeout = deadlineBound ? remaining : normalMs;

    return deadlineBound;
  }

  private static bool ReadExact(Stream stream, Span<byte> buffer, long? deadline = null)
  {
    var capTimeout = deadline.HasValue && stream.CanTimeout;
    var normalMs = capTimeout ? stream.ReadTimeout : 0;

    try
    {
      var read = 0;
      while (read < buffer.Length)
      {
        // Checked before each syscall rather than relying on ReceiveTimeout alone: ReceiveTimeout bounds
        // one Read call, but a partial frame keeps this loop calling Read again, so a peer trickling one
        // byte in just under the timeout each time would otherwise never trip it.
        if (deadline.HasValue && Environment.TickCount64 >= deadline.Value)
        {
          return false;
        }

        // The blocking read must not outlast the deadline either, or a peer that sends one byte just before
        // it and goes silent holds the connection for up to a whole extra timeout.
        if (capTimeout)
        {
          CapReadTimeout(stream, deadline!.Value, normalMs);
        }

        var n = stream.Read(buffer.Slice(read));
        if (n <= 0)
        {
          return false;
        }

        read += n;
      }

      return true;
    }
    finally
    {
      if (capTimeout)
      {
        stream.ReadTimeout = normalMs;
      }
    }
  }
}
