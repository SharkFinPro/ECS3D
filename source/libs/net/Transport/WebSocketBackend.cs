using System;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;

namespace ECS3DNetTransport;

// WebSocket backend. Each protocol message travels as a single binary WebSocket message whose first byte
// is the type and whose remaining bytes are the payload; WebSocket delimits messages for us, so there is
// no length prefix on the wire.
//
// The server speaks WebSocket over a raw TCP accept: it performs the RFC 6455 upgrade handshake by hand
// (so it can bind any address without an HttpListener URL reservation) and then wraps the stream with
// WebSocket.CreateFromStream. The client uses ClientWebSocket against ws://host:port/. Inbound delivery is
// push (Transport.DeliverServer/DeliverClient). Server outbound is queued per connection and written by that
// connection's own sender thread, so the tick thread never blocks on a peer; the client queues the same way,
// so the thread that draws never blocks on the server.
internal sealed class WebSocketBackend : TransportBackend
{
  // RFC 6455 magic GUID, concatenated with the client's Sec-WebSocket-Key to compute the accept token.
  private const string WebSocketGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
  private static readonly TimeSpan KeepAlive = TimeSpan.FromSeconds(30);

  // Why these two settings exist: unlike the raw-TCP backend (which writes whole frames with a blocking
  // Stream.Write that never touches the thread pool), the WebSocket API is async-only, so every send goes
  // through SendAsync().GetResult(). A send that fits the socket's send buffer completes synchronously and
  // returns inline; one that doesn't falls back to the async path, whose continuation needs a thread-pool
  // thread. Because our socket threads block on .GetResult(), the pool has to *inject* that thread, which
  // it throttles to ~one per 15.6ms - a per-message stall that made WebSocket feel laggy versus TCP.
  //
  //  - A send buffer larger than a typical message keeps the common case on the synchronous path.
  //  - Raising the thread-pool minimum removes the injection delay for the rare oversized message that
  //    still goes async, so it degrades to plain bandwidth cost (same as TCP) instead of a 15ms hitch.
  private const int SocketBufferSize = 1 << 20; // 1 MiB per direction.

  // How long one message's send to one peer may block that peer's own sender thread before the peer is
  // dropped. SendAsync completes only once the message has reached the socket's send buffer. The tick
  // thread never waits on it: it only queues. Two seconds because a peer that cannot take a message in that
  // long has stopped draining its socket, while it is far longer than any plausible snapshot send takes on
  // a healthy link. Internal and mutable so ECS3DManagedTests can shorten it.
  internal int SendTimeoutMs = 2000;

  // Instance copy of the shared default, internal so ECS3DManagedTests can shrink it.
  internal long MaxQueuedSendBytes = DefaultMaxQueuedSendBytes;

  static WebSocketBackend()
  {
    ThreadPool.GetMinThreads(out var worker, out var io);
    ThreadPool.SetMinThreads(Math.Max(worker, 64), Math.Max(io, 64));
  }

  // -- Server --
  private TcpListener? _listener;
  private Thread? _acceptThread;
  private volatile bool _serverRunning;
  private int _boundPort;

  private readonly List<Connection> _connections = new();
  private readonly object _clientsLock = new();

  // A stable, monotonically-increasing id handed to each accepted connection, surfaced to C++ on every
  // inbound message so the server can keep per-client state (e.g. input). Never reused within a run.
  private int _nextConnId;

  // Every per-connection thread the accept loop has started, so ServerStop can join them all before
  // returning - closing a socket only unblocks the thread's blocked receive, it doesn't wait for the
  // thread to actually exit. A finished thread removes itself here from its own cleanup path.
  private readonly List<Thread> _connectionThreads = new();

  // -- Client --
  // One object per connection so a swap (Interlocked.Exchange/CompareExchange) moves all of it atomically -
  // no torn reads of a socket from one connection paired with another's token or queue, and a sender only
  // ever writes to its own socket.
  private sealed class ClientConnection(WebSocket socket, CancellationTokenSource cts, HttpMessageInvoker invoker,
    SendQueue outbox)
  {
    public readonly WebSocket Socket = socket;
    public readonly CancellationTokenSource Cts = cts;
    public readonly HttpMessageInvoker Invoker = invoker;
    public readonly SemaphoreSlim SendLock = new(1, 1);
    public readonly SendQueue Outbox = outbox;
    // Set once, before the connection is published.
    public Thread? Sender;
    // Set while ClientDisconnect flushes, so what still arrives is no longer delivered.
    public volatile bool Closing;
  }

  private ClientConnection? _connection;
  private Thread? _clientThread;
  private volatile bool _clientRunning;

  // Lets a test hold a connection's thread between dropping it and delivering its disconnect.
  internal Action<int>? ServerConnectionExiting;

  // Lets a test reconnect inside the window between the receive loop stopping and releasing its connection.
  internal Action? ClientReceiveLoopExiting;

  private static readonly byte[] HeartbeatMessage = [HeartbeatType];

  // A WebSocket is safe for one concurrent send and one concurrent receive, but not for concurrent sends.
  // Only the connection's sender thread sends server-side; the send lock keeps any future sender honest.
  private sealed class Connection(WebSocket socket, CancellationTokenSource cts, int connId, SendQueue outbox)
  {
    public readonly WebSocket Socket = socket;
    public readonly CancellationTokenSource Cts = cts;
    public readonly SemaphoreSlim SendLock = new(1, 1);
    // The id C++ knows this connection by, so a send that fails on the broadcast path can name it.
    public readonly int ConnId = connId;
    public readonly SendQueue Outbox = outbox;
    // Drains Outbox onto the socket. Set once, before the connection joins the broadcast list.
    public Thread? Sender;
    public readonly PeerLiveness Liveness = new();
  }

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
      $"WebSocket server listening on port {boundPort} at {BindAddress} (editMode={EditMode}).");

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

      foreach (var conn in _connections)
      {
        Close(conn.Socket, conn.Cts);
      }

      _connections.Clear();

      connectionThreads = _connectionThreads.ToArray();
    }

    // Closing the sockets above only unblocks each thread's blocked accept/receive; it does not wait for
    // the thread to actually finish. Join here so ServerStop (and therefore NetServer::stop, and therefore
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
      return _connections.Count;
    }
  }

  public override void ServerDisconnect(int connId)
  {
    Connection? target;
    lock (_clientsLock)
    {
      target = _connections.Find(conn => conn.ConnId == connId);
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

    var message = BuildMessage(type, data, len);

    // The fan-out runs off a snapshot so queuing happens outside _clientsLock.
    Connection[] connections;
    lock (_clientsLock)
    {
      connections = _connections.ToArray();
    }

    Enqueue(connections, message);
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
      foreach (var conn in _connections)
      {
        if (idSet.Contains(conn.ConnId))
        {
          targets.Add(conn);
        }
      }
    }

    if (targets.Count == 0)
    {
      // Every named connection has since disconnected - nothing to send to, and no point building a message.
      return;
    }

    Enqueue(targets.ToArray(), BuildMessage(type, data, len));
  }

  // Shared by ServerBroadcast and ServerSendToMany. The one message is shared by every queue, which is safe
  // because it is never mutated after it is built. A peer whose queue is already backed up past the cap has
  // fallen hopelessly behind and is dropped.
  private void Enqueue(Connection[] targets, byte[] message)
  {
    foreach (var conn in targets)
    {
      if (!conn.Outbox.TryEnqueue(message) && Reap(conn))
      {
        Transport.Log(TransportLogLevel.Warn,
          $"Dropping connection {conn.ConnId}: {MaxQueuedSendBytes} bytes are already waiting to be sent to it.");
      }
    }
  }

  // Runs on the connection's sender thread. Each send is bounded by SendTimeoutMs, so a peer that stops
  // reading costs only this thread until it is dropped.
  private void SendLoop(Connection conn)
  {
    while (conn.Outbox.Take() is { } message)
    {
      if (!SendMessage(conn, message, SendTimeoutMs))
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

  protected override void CheckSilence(bool stalled)
  {
    Connection[] connections;
    lock (_clientsLock)
    {
      connections = _connections.ToArray();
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

  // The answer as one unmasked binary frame written to the raw stream, so the linger can follow it.
  private static byte[] AnswerFrame(ConnectResult result)
  {
    return [0x82, 0x02, ConnectAnswerType, (byte)result];
  }

  private static void RefuseOverCap(TcpClient tcp, ConnectResult result)
  {
    if (PerformServerHandshake(tcp.GetStream(), RefusalDeadline()))
    {
      AnswerAndLinger(tcp, AnswerFrame(result));
    }
  }

  // Closes a connection and takes it off the broadcast list. Called from the tick thread (queue overflow)
  // and from the connection's sender thread (failed send). True only when this call is the one that
  // removed it: a peer that closed itself is reaped by its own receive loop, and that is an ordinary
  // disconnect rather than something to warn about.
  //
  // Closing makes the connection's blocked receive return, and HandleClient's cleanup owns the
  // DeliverServerDisconnect for it - delivering one here too would free the player slot twice. Closing an
  // already-closed connection is harmless.
  //
  // Removed before closing: the close wakes the sender and the receive loop, and either of them removing
  // the connection first would make this call return false and lose the reason it was dropped.
  private bool Reap(Connection conn)
  {
    bool removed;
    lock (_clientsLock)
    {
      // By reference rather than by index: the list may have changed since the broadcast's snapshot.
      removed = _connections.Remove(conn);
    }

    Close(conn.Socket, conn.Cts);

    return removed;
  }

  private void AcceptLoop()
  {
    while (_serverRunning)
    {
      TcpClient tcp;
      try
      {
        tcp = _listener!.AcceptTcpClient();
      }
      catch
      {
        break;
      }

      if (!TryClaimSlot(tcp, RefuseOverCap, out var address))
      {
        continue;
      }

      var thread = new Thread(() => HandleClient(tcp, address))
      {
        IsBackground = true,
        Name = "ecs3d-net-client"
      };

      // ServerStop can run concurrently with this: it may have already taken _clientsLock, closed every
      // connection, snapshotted _connectionThreads and returned by the time a socket that was queued by
      // the OS just before _listener.Stop() reaches here. Checking _serverRunning and registering this
      // thread in the one critical section ServerStop also flips the flag and takes its snapshot under
      // closes that window: either this call finds the flag already false and closes the socket without
      // ever starting a thread, or it registers the thread before ServerStop can take its snapshot -
      // there is no ordering where a thread starts without being one ServerStop goes on to join.
      bool accepted;
      lock (_clientsLock)
      {
        accepted = _serverRunning;
        if (accepted)
        {
          _connectionThreads.Add(thread);
        }
      }

      if (!accepted)
      {
        try { tcp.Close(); } catch { /* ignore */ }
        Limiter.Release(address);
        continue;
      }

      thread.Start();
    }
  }

  private void HandleClient(TcpClient tcp, IPAddress address)
  {
    WebSocket? ws = null;
    CancellationTokenSource? cts = null;
    Connection? conn = null;
    var connId = 0;

    try
    {
      tcp.NoDelay = true;
      tcp.SendBufferSize = SocketBufferSize;
      tcp.ReceiveBufferSize = SocketBufferSize;
      var stream = tcp.GetStream();

      // One deadline bounds the upgrade request and the first message together. ReadHttpHeaders caps each
      // blocking read to the time left, so a peer that sends nothing, or trickles bytes just fast enough
      // that no single read times out, is dropped at the deadline rather than a read timeout later.
      var handshakeTimeoutMs = HandshakeTimeoutMs;
      var handshakeDeadline = Environment.TickCount64 + handshakeTimeoutMs;

      // Upgrade the raw TCP connection to WebSocket, then let the BCL handle framing from here on.
      if (!PerformServerHandshake(stream, handshakeDeadline))
      {
        return;
      }

      tcp.ReceiveTimeout = 0;

      ws = WebSocket.CreateFromStream(stream, isServer: true, subProtocol: null, keepAliveInterval: KeepAlive);
      cts = new CancellationTokenSource();

      // The first message must be the connection handshake. Authorize from it (e.g. reject an editor
      // against a play-only server, or one with a bad token) before delivering any protocol message.
      // The handshake gets the tighter ceiling: it is the one message read before the peer is authorized.
      byte[]? first;
      using (var handshakeCts = CancellationTokenSource.CreateLinkedTokenSource(cts.Token))
      {
        handshakeCts.CancelAfter((int)Math.Max(1, handshakeDeadline - Environment.TickCount64));
        first = ReceiveMessage(ws, handshakeCts.Token, MaxHandshakeBytes);
      }

      if (first is null || first.Length < 1)
      {
        Rejections.Warn("Rejected a connection that failed the handshake.");
        return;
      }

      var result = TryAuthorizeHandshake(first[0], Payload(first), out var grantedRole);
      if (result != ConnectResult.Accepted)
      {
        Rejections.Warn($"Rejected a connection that failed the handshake. ({result})");
        AnswerAndLinger(tcp, AnswerFrame(result));
        return;
      }

      connId = Interlocked.Increment(ref _nextConnId);

      // The handshake was authorized: tell the native side which role this connection was actually granted, so it
      // can enforce that role on every later message rather than trusting one the sender claims.
      Transport.DeliverServerAuthorized(connId, grantedRole);

      var admitted = new Connection(ws, cts, connId, new SendQueue(MaxQueuedSendBytes));
      admitted.Sender = new Thread(() => SendLoop(admitted)) { IsBackground = true, Name = "ecs3d-net-send" };
      conn = admitted;
      // Queued before the connection can be broadcast to, so it is the first message the peer gets.
      admitted.Outbox.TryEnqueue([ConnectAnswerType, (byte)ConnectResult.Accepted]);
      admitted.Sender.Start();

      lock (_clientsLock)
      {
        _connections.Add(conn);
      }

      ReceiveUntilClosed(admitted, LimitsFor(grantedRole));
    }
    catch
    {
      // fall through to cleanup
    }
    finally
    {
      lock (_clientsLock)
      {
        if (conn != null)
        {
          _connections.Remove(conn);
        }
      }

      try
      {
        if (conn != null)
        {
          ServerConnectionExiting?.Invoke(connId);

          // Release any player slot the server bound to this connection (only admitted connections, which
          // are the ones that got a connId, reach here with conn != null).
          Transport.DeliverServerDisconnect(connId);
        }
      }
      finally
      {
        if (ws != null)
        {
          Close(ws, cts);
        }
        else
        {
          cts?.Dispose();
        }

        try { tcp.Close(); } catch { /* ignore */ }
        Limiter.Release(address);

        if (conn != null)
        {
          // After the socket close, which releases a sender blocked in SendAsync. Joined here, before this
          // thread leaves _connectionThreads, so ServerStop's join of this thread covers the sender too.
          conn.Outbox.Close();
          JoinThread(conn.Sender, "send");
        }

        // Last, so ServerStop's join covers this thread through the disconnect delivery above.
        lock (_clientsLock)
        {
          _connectionThreads.Remove(Thread.CurrentThread);
        }
      }
    }
  }

  private void ReceiveUntilClosed(Connection conn, InboundLimits limits)
  {
    var budget = new InboundBudget(conn.ConnId, limits, () => Environment.TickCount64);
    Action heard = conn.Liveness.Heard;

    while (_serverRunning)
    {
      var message = ReceiveMessage(conn.Socket, conn.Cts.Token, limits.MaxMessageBytes, budget, heard);
      if (message is null || message.Length < 1)
      {
        return;
      }

      heard();

      if (message[0] < FirstReservedType && !Transport.DeliverServer(conn.ConnId, message[0], Payload(message)))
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

    // Held out here so a failure before _connection takes ownership can still dispose them.
    ClientWebSocket? ws = null;
    HttpMessageInvoker? invoker = null;
    ClientConnection? connection = null;
    ConnectResult result;

    try
    {
      ws = new ClientWebSocket();
      ws.Options.KeepAliveInterval = KeepAlive;
      invoker = NoDelayInvoker();

      // One deadline for the upgrade and the server's answer. Scoped to them alone: disposing the source kills
      // its pending timer, so a slow but successful connect cannot be aborted once the connection is live.
      using var connectCts = new CancellationTokenSource(ConnectTimeoutMs);
      ws.ConnectAsync(new Uri($"ws://{host}:{port}/"), invoker, connectCts.Token).GetAwaiter().GetResult();

      connection = new ClientConnection(ws, new CancellationTokenSource(), invoker,
        new SendQueue(MaxQueuedClientBytes));

      // Send version + role + token as the first message so the server can authorize this connection (in
      // particular grant Role.editor) before any protocol message. Same wire format everywhere.
      SendHandshake(connection, role, token);
      result = AwaitAnswer(ws, connectCts.Token);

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
      DisconnectClient();
      DisposeClientPieces(ws, invoker);
      return (byte)result;
    }

    // Started after the handshake is sent, so nothing can reach the socket ahead of it.
    var admitted = connection!;
    admitted.Sender = new Thread(() => ClientSendLoop(admitted)) { IsBackground = true, Name = "ecs3d-net-send" };
    admitted.Sender.Start();
    _connection = admitted;
    _clientRunning = true;

    _clientThread = new Thread(() => ClientReceiveLoop(admitted))
    {
      IsBackground = true,
      Name = "ecs3d-net-recv"
    };
    _clientThread.Start();

    Transport.Log(TransportLogLevel.Info, $"Connected to {host}:{port}.");
    return (byte)result;
  }

  // ClientWebSocket gives no way to set NoDelay on its socket, so it would otherwise leave Nagle's algorithm
  // enabled - small per-tick messages get held ~40ms (Nagle + delayed ACK), the lag the TCP backend avoids by
  // setting NoDelay on both ends. A ConnectCallback lets us own the socket and disable Nagle ourselves.
  private static HttpMessageInvoker NoDelayInvoker()
  {
    return new HttpMessageInvoker(new SocketsHttpHandler
    {
      ConnectCallback = static async (context, ct) =>
      {
        var socket = new Socket(SocketType.Stream, ProtocolType.Tcp)
        {
          NoDelay = true,
          SendBufferSize = SocketBufferSize,
          ReceiveBufferSize = SocketBufferSize,
        };
        try
        {
          await socket.ConnectAsync(context.DnsEndPoint, ct).ConfigureAwait(false);
          return new NetworkStream(socket, ownsSocket: true);
        }
        catch
        {
          socket.Dispose();
          throw;
        }
      }
    });
  }

  private static ConnectResult AwaitAnswer(WebSocket ws, CancellationToken deadline)
  {
    var message = ReceiveMessage(ws, deadline, MaxHandshakeBytes);
    if (message is null || message.Length < 1)
    {
      return deadline.IsCancellationRequested ? ConnectResult.TimedOut : ConnectResult.Failed;
    }

    return ReadAnswer(message[0], Payload(message));
  }

  // A connect that fails before the client fields take ownership leaves the socket and its invoker as
  // locals that DisconnectClient cannot see, so a retry loop would otherwise drop a pair per attempt.
  // Safe to call once the fields did take them: both disposals are idempotent.
  private static void DisposeClientPieces(ClientWebSocket? ws, HttpMessageInvoker? invoker)
  {
    try { ws?.Dispose(); } catch { /* ignore */ }
    try { invoker?.Dispose(); } catch { /* ignore */ }
  }

  public override void ClientDisconnect()
  {
    DisconnectClient();
  }

  private void DisconnectClient()
  {
    // Take ownership atomically so ClientSend queues nothing more and a racing send failure leaves the
    // socket to this call.
    var connection = Interlocked.Exchange(ref _connection, null);
    if (connection != null)
    {
      FlushClient(connection);
    }

    // Cleared after the flush, which needs the receive loop to keep reading.
    _clientRunning = false;

    if (connection != null)
    {
      Release(connection);
    }

    // Even when connection was already null (e.g. the receive loop just tore itself down), the thread
    // may not have fully exited yet - join unconditionally so this call (and therefore
    // NetClient::disconnect) never returns while that thread can still call back into the C++ NetClient
    // it is tearing down. Closing/aborting the socket above only unblocks a blocked ReceiveAsync; it does
    // not wait for the thread itself to finish.
    JoinThread(_clientThread, "client receive");
    _clientThread = null;
    JoinThread(connection?.Sender, "send");
  }

  // Gives the queued messages up to ClientFlushTimeoutMs to reach the server.
  private void FlushClient(ClientConnection connection)
  {
    var deadline = Environment.TickCount64 + ClientFlushTimeoutMs;
    connection.Closing = true;
    connection.Outbox.Complete();
    ClientFlushStarted?.Invoke();

    var drained = JoinUntil(connection.Sender, deadline);
    if (!drained)
    {
      connection.Outbox.Abandon();
    }

    if (connection.Outbox.LostMessages)
    {
      LogQueuedLoss(drained);
      return;
    }

    // Only droppable messages were left behind.
    if (!drained)
    {
      return;
    }

    // Send the close frame, then wait for the server to close: aborting a socket with unread data resets the
    // connection, which can discard what was just sent.
    try
    {
      using var timeout = new CancellationTokenSource((int)Math.Max(0, deadline - Environment.TickCount64));
      connection.Socket.CloseOutputAsync(WebSocketCloseStatus.NormalClosure, null, timeout.Token)
        .GetAwaiter().GetResult();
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

  private static void Release(ClientConnection connection)
  {
    connection.Outbox.Close();
    Close(connection.Socket, connection.Cts);
    connection.Invoker.Dispose();
  }

  public override void ClientSend(byte type, nint data, int len, bool droppable)
  {
    var connection = _connection;
    if (connection is null || TooLargeToSend(len))
    {
      return;
    }

    if (!connection.Outbox.TryEnqueue(BuildMessage(type, data, len), droppable) && DropClient(connection))
    {
      Transport.Log(TransportLogLevel.Warn,
        $"Closing the connection: {connection.Outbox.MaxQueuedBytes} bytes are already waiting " +
        "to be sent to the server.");
    }
  }

  // Runs on the connection's sender thread. A server that stops reading blocks only this thread.
  private void ClientSendLoop(ClientConnection connection)
  {
    while (connection.Outbox.Take() is { } message)
    {
      if (!SendToServer(connection, message))
      {
        // Closing makes the receive loop report the loss.
        connection.Outbox.Abandon();
        DropClient(connection);
        return;
      }
    }
  }

  private static bool SendToServer(ClientConnection connection, byte[] message)
  {
    try
    {
      return SendRaw(connection.Socket, connection.SendLock, message, connection.Cts.Token);
    }
    catch (ObjectDisposedException)
    {
      // A racing teardown already disposed this connection; nothing left to send to.
      return false;
    }
  }

  // Drops this instance specifically, not whatever is current - a reconnect may have replaced it. False when
  // something else already took it.
  private bool DropClient(ClientConnection connection)
  {
    if (Interlocked.CompareExchange(ref _connection, null, connection) != connection)
    {
      return false;
    }

    Release(connection);

    return true;
  }

  private void ClientReceiveLoop(ClientConnection connection)
  {
    ClientReceiveStarting?.Invoke();
    var heartbeat = StartClientHeartbeat(connection.Outbox, HeartbeatMessage);

    try
    {
      var token = connection.Cts.Token;
      while (_clientRunning)
      {
        var message = ReceiveMessage(connection.Socket, token);
        if (message is null || message.Length < 1)
        {
          break;
        }

        if (message[0] < FirstReservedType && !connection.Closing)
        {
          Transport.DeliverClient(message[0], Payload(message));
        }
      }
    }
    catch
    {
      // fall through
    }

    _clientRunning = false;
    ClientReceiveLoopExiting?.Invoke();

    // Clear before closing so ClientSend never reaches a closed instance; the CAS leaves a newer
    // connection alone.
    var previous = Interlocked.CompareExchange(ref _connection, null, connection);
    Release(connection);

    heartbeat.Stop();

    // A different non-null value means a reconnect already replaced this connection; it was not lost.
    if (previous == connection || previous == null)
    {
      // The single delivery point for a lost connection - the native side tells a real loss apart from
      // its own ClientDisconnect via m_disconnectRequested.
      Transport.DeliverClientDisconnect();
    }

    // Last, so a sender slow to leave a blocked send cannot delay the notice.
    JoinThread(connection.Sender, "send");
  }

  // -- WebSocket helpers --

  // RFC 6455 section 4.2.2 step 5.4: concatenate the client's Sec-WebSocket-Key with the magic GUID,
  // SHA-1 the result and base64-encode it. Split out (rather than inlined in PerformServerHandshake) so
  // it is covered by the RFC's own worked example in ECS3DManagedTests via InternalsVisibleTo (see
  // Transport/AssemblyInfo.cs) without going through a socket.
  internal static string ComputeAcceptKey(string secWebSocketKey)
  {
    return Convert.ToBase64String(SHA1.HashData(Encoding.ASCII.GetBytes(secWebSocketKey + WebSocketGuid)));
  }

  // Reads the HTTP/1.1 Upgrade request, replies with the 101 Switching Protocols handshake, and leaves
  // the stream positioned at the first WebSocket frame. Returns false if the request isn't a valid
  // WebSocket upgrade.
  //
  // Takes Stream rather than NetworkStream (its only caller passes a NetworkStream, which is one) and is
  // internal rather than private so ECS3DManagedTests can drive it off an in-memory duplex stream via
  // InternalsVisibleTo (see Transport/AssemblyInfo.cs), without a real socket. deadline is an
  // Environment.TickCount64 value the request must be fully read by, or null for no outer bound.
  internal static bool PerformServerHandshake(Stream stream, long? deadline = null)
  {
    var request = ReadHttpHeaders(stream, deadline);
    if (request is null)
    {
      return false;
    }

    string? key = null;
    foreach (var line in request)
    {
      var sep = line.IndexOf(':');
      if (sep < 0)
      {
        continue;
      }

      if (line.AsSpan(0, sep).Trim().Equals("Sec-WebSocket-Key", StringComparison.OrdinalIgnoreCase))
      {
        key = line[(sep + 1)..].Trim();
        break;
      }
    }

    if (string.IsNullOrEmpty(key))
    {
      return false;
    }

    var accept = ComputeAcceptKey(key);
    var response =
      "HTTP/1.1 101 Switching Protocols\r\n" +
      "Upgrade: websocket\r\n" +
      "Connection: Upgrade\r\n" +
      $"Sec-WebSocket-Accept: {accept}\r\n\r\n";

    var bytes = Encoding.ASCII.GetBytes(response);
    stream.Write(bytes, 0, bytes.Length);
    return true;
  }

  // Reads request lines up to (and consuming) the terminating blank line. Reads one byte at a time so we
  // never swallow bytes belonging to the first WebSocket frame.
  //
  // Internal (rather than private) so ECS3DManagedTests can exercise it directly - including the exact
  // stream position it leaves behind - via InternalsVisibleTo (see Transport/AssemblyInfo.cs).
  internal static List<string>? ReadHttpHeaders(Stream stream, long? deadline = null)
  {
    var lines = new List<string>();
    var line = new StringBuilder();
    var buffer = new byte[1];

    while (true)
    {
      // Checked before each read: a per-read timeout alone never trips on a peer that sends one byte just
      // inside it each time.
      if (deadline.HasValue)
      {
        var remaining = deadline.Value - Environment.TickCount64;
        if (remaining <= 0)
        {
          return null;
        }

        // The blocking read itself must not outlast the deadline either, or a peer that sends one byte just
        // before it and goes silent holds the upgrade for up to a whole extra timeout.
        if (stream.CanTimeout)
        {
          stream.ReadTimeout = (int)Math.Min(remaining, int.MaxValue);
        }
      }

      var n = stream.Read(buffer, 0, 1);
      if (n <= 0)
      {
        return null;
      }

      var c = (char)buffer[0];
      if (c == '\r')
      {
        continue;
      }

      if (c == '\n')
      {
        if (line.Length == 0)
        {
          return lines;
        }

        lines.Add(line.ToString());
        line.Clear();
        continue;
      }

      line.Append(c);

      // Guard against an unbounded request from a misbehaving or malicious client.
      if (line.Length > 8192 || lines.Count > 100)
      {
        return null;
      }
    }
  }

  // Receives one whole WebSocket message (reassembling fragments) as [type byte][payload]. Returns null
  // on close or error.
  //
  // Internal (rather than private) so ECS3DManagedTests can drive it against a server-side WebSocket
  // built over hand-built client frames via InternalsVisibleTo (see Transport/AssemblyInfo.cs).
  internal static byte[]? ReceiveMessage(WebSocket ws, CancellationToken token, int maxBytes = MaxMessageBytes,
    InboundBudget? budget = null, Action? progressed = null)
  {
    var buffer = new byte[8192];
    using var assembled = new MemoryStream();

    while (true)
    {
      WebSocketReceiveResult result;
      try
      {
        result = ws.ReceiveAsync(new ArraySegment<byte>(buffer), token).GetAwaiter().GetResult();
      }
      catch
      {
        return null;
      }

      if (result.MessageType == WebSocketMessageType.Close)
      {
        return null;
      }

      // The per-message charge falls on the last fragment only.
      var charge = result.Count + (result.EndOfMessage ? InboundBudget.MessageOverheadBytes : 0);
      if (!Admits(assembled.Length + result.Count, charge, maxBytes, budget))
      {
        return null;
      }

      assembled.Write(buffer, 0, result.Count);
      // A large message still arriving counts as a sign of life.
      progressed?.Invoke();

      if (result.EndOfMessage)
      {
        break;
      }
    }

    return assembled.ToArray();
  }

  // A fragmented message has no declared length, so both limits apply to what has actually arrived: a peer
  // can otherwise keep sending continuation frames, never set the end bit, and grow the buffer without end.
  private static bool Admits(long assembledBytes, int charge, int maxBytes, InboundBudget? budget)
  {
    var who = budget == null ? "" : $"Dropping connection {budget.ConnId}. ";

    if (assembledBytes > maxBytes)
    {
      Transport.Log(TransportLogLevel.Warn, $"{who}Refused a message past {maxBytes} bytes; the peer kept sending.");
      return false;
    }

    if (budget != null && !budget.TryCharge(charge))
    {
      Transport.Log(TransportLogLevel.Warn,
        $"{who}Refused a message; over the limit of {budget.BytesPerSecond} bytes per second.");
      return false;
    }

    return true;
  }

  private void SendHandshake(ClientConnection connection, byte role, string token)
  {
    byte[] message = [HandshakeType, .. HandshakePayload(role, token)];

    SendRaw(connection.Socket, connection.SendLock, message, connection.Cts.Token);
  }

  // Packs a native (type, payload) pair into a single [type byte][payload] message.
  private static byte[] BuildMessage(byte type, nint data, int len)
  {
    var message = new byte[1 + len];
    message[0] = type;
    if (len > 0)
    {
      Marshal.Copy(data, message, 1, len);
    }

    return message;
  }

  private static byte[] Payload(byte[] message)
  {
    return message.Length > 1 ? message[1..] : Array.Empty<byte>();
  }

  // Bounded by a linked source so a peer that has stopped reading cannot hold its sender thread forever:
  // the send is cancelled once timeoutMs elapses, which fails it and takes the caller's close-and-reap path.
  private static bool SendMessage(Connection conn, byte[] message, int timeoutMs)
  {
    CancellationTokenSource? linked = null;
    try
    {
      linked = CancellationTokenSource.CreateLinkedTokenSource(conn.Cts.Token);
      linked.CancelAfter(timeoutMs);

      return SendRaw(conn.Socket, conn.SendLock, message, linked.Token);
    }
    catch
    {
      // Reading Cts.Token throws once the receive loop has closed and disposed this connection; there is
      // nothing left to send to, so report the failure and let the caller drop it.
      return false;
    }
    finally
    {
      linked?.Dispose();
    }
  }

  private static bool SendRaw(WebSocket ws, SemaphoreSlim sendLock, byte[] message, CancellationToken token)
  {
    sendLock.Wait();
    try
    {
      ws.SendAsync(new ArraySegment<byte>(message), WebSocketMessageType.Binary, endOfMessage: true, token)
        .GetAwaiter().GetResult();
      return true;
    }
    catch
    {
      return false;
    }
    finally
    {
      sendLock.Release();
    }
  }

  private static void Close(WebSocket ws, CancellationTokenSource? cts)
  {
    try { cts?.Cancel(); } catch { /* ignore */ }
    try { ws.Abort(); } catch { /* ignore */ }
    try { ws.Dispose(); } catch { /* ignore */ }
    try { cts?.Dispose(); } catch { /* ignore */ }
  }
}
