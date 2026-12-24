using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using ECS3DNetTransport;
using Xunit;

namespace ECS3DManagedTests;

// Drives a real WebSocketBackend over loopback sockets. Every wait polls a condition against a deadline so
// a regression fails with a message instead of hanging the run; the timeouts a test needs to see fire are
// shortened through the backend's internal fields.
[Collection("Transport")]
public sealed class WebSocketBackendLoopbackTests : IDisposable
{
  private const byte RolePlayer = 0;
  private const byte RoleEditor = 1;
  private const byte HandshakeType = 0xFF;
  private const byte ConnectAnswerType = 0xFE;
  private const int WaitMs = 5000;

  // A stalled peer is dropped about SendTimeoutMs (4000 in the test that waits for it) after its sender thread
  // blocks, so the wait must outlast that.
  private const int DropWaitMs = 15000;

  // Long enough that a drop seen inside any wait is never the server's handshake timeout.
  private const int NoHandshakeTimeoutMs = 60000;

  // Only absorbs scheduler stalls on a loaded runner; costs nothing when it passes.
  private const int RefusalWaitMs = 20000;
  private const int MaxStartAttempts = 5;

  private readonly List<WebSocketBackend> _servers = new();
  private readonly List<WebSocketBackend> _clients = new();
  private readonly List<RawPeer> _peers = new();
  private readonly List<TcpClient> _tcpPeers = new();

  public WebSocketBackendLoopbackTests()
  {
    TransportRecorder.Register();
    TransportRecorder.Reset();
  }

  public void Dispose()
  {
    foreach (var client in _clients)
    {
      try { client.ClientReceiveLoopExiting = null; } catch { /* best effort */ }
      try { client.ClientDisconnect(); } catch { /* best effort */ }
    }

    foreach (var peer in _peers)
    {
      peer.Dispose();
    }

    foreach (var tcpPeer in _tcpPeers)
    {
      try { tcpPeer.Dispose(); } catch { /* best effort */ }
    }

    foreach (var server in _servers)
    {
      try { server.ServerStop(); } catch { /* best effort */ }
    }

    TransportRecorder.Unregister();
  }

  // A ClientWebSocket the test drives by hand, so it controls exactly when (and whether) the peer reads
  // or writes. The connect callback owns the socket so the receive buffer can be made small.
  private sealed class RawPeer : IDisposable
  {
    private readonly ClientWebSocket _socket = new();
    private HttpMessageInvoker? _invoker;
    private Socket? _tcp;

    // The server's answer to the handshake, the first message it sends; Failed when none was sent.
    public ConnectResult Answer { get; private set; }

    public RawPeer(int port, byte role, string token, int? receiveBufferBytes, bool sendHandshake)
    {
      try
      {
        Connect(port, role, token, receiveBufferBytes, sendHandshake);
      }
      catch
      {
        Dispose();
        throw;
      }
    }

    private void Connect(int port, byte role, string token, int? receiveBufferBytes, bool sendHandshake)
    {
      _invoker = new HttpMessageInvoker(new SocketsHttpHandler
      {
        ConnectCallback = async (context, ct) =>
        {
          var socket = new Socket(SocketType.Stream, ProtocolType.Tcp) { NoDelay = true };
          if (receiveBufferBytes.HasValue)
          {
            socket.ReceiveBufferSize = receiveBufferBytes.Value;
          }

          try
          {
            await socket.ConnectAsync(context.DnsEndPoint, ct).ConfigureAwait(false);
            _tcp = socket;
            return new NetworkStream(socket, ownsSocket: true);
          }
          catch
          {
            socket.Dispose();
            throw;
          }
        }
      });

      using (var cts = new CancellationTokenSource(WaitMs))
      {
        _socket.ConnectAsync(new Uri($"ws://127.0.0.1:{port}/"), _invoker, cts.Token).GetAwaiter().GetResult();
      }

      if (sendHandshake)
      {
        var handshake = new byte[] { HandshakeType, 0, (byte)TransportBackend.ProtocolVersion, role }
          .Concat(Encoding.UTF8.GetBytes(token)).ToArray();
        Send(handshake);

        var answer = Receive();
        Assert.Equal(2, answer.Length);
        Assert.Equal(ConnectAnswerType, answer[0]);
        Answer = (ConnectResult)answer[1];
      }
    }

    // True once bytes are waiting in this peer's kernel receive buffer, unread by the WebSocket.
    public bool HasUnreadData => _tcp is { Connected: true } tcp && tcp.Available > 0;

    public void Send(byte[] bytes, bool endOfMessage = true)
    {
      using var cts = new CancellationTokenSource(WaitMs);
      _socket.SendAsync(new ArraySegment<byte>(bytes), WebSocketMessageType.Binary, endOfMessage, cts.Token)
        .GetAwaiter().GetResult();
    }

    // One whole binary message, reassembled from however many frames it arrived in.
    public byte[] Receive()
    {
      using var cts = new CancellationTokenSource(WaitMs);
      var buffer = new byte[8192];
      using var assembled = new MemoryStream();

      while (true)
      {
        var result = _socket.ReceiveAsync(new ArraySegment<byte>(buffer), cts.Token).GetAwaiter().GetResult();
        Assert.Equal(WebSocketMessageType.Binary, result.MessageType);
        assembled.Write(buffer, 0, result.Count);

        if (result.EndOfMessage)
        {
          return assembled.ToArray();
        }
      }
    }

    public void Dispose()
    {
      try { _socket.Abort(); } catch { /* ignore */ }
      try { _socket.Dispose(); } catch { /* ignore */ }
      try { _invoker?.Dispose(); } catch { /* ignore */ }
    }
  }

  private static int FreePort()
  {
    var listener = new TcpListener(IPAddress.Loopback, 0);
    listener.Start();
    var port = ((IPEndPoint)listener.LocalEndpoint).Port;
    listener.Stop();
    return port;
  }

  private int Start(WebSocketBackend server, bool editMode = false, string token = "")
  {
    _servers.Add(server);

    // The port is free when picked but could be taken before the bind, so retry a few times.
    for (var attempt = 1; attempt < MaxStartAttempts; ++attempt)
    {
      var port = FreePort();
      try
      {
        server.ServerStart(port, editMode, token);
        return port;
      }
      catch (SocketException)
      {
        // Another process took the probed port; pick a new one.
      }
    }

    var lastPort = FreePort();
    server.ServerStart(lastPort, editMode, token);
    return lastPort;
  }

  private WebSocketBackend Connect(int port, byte role, string token = "")
  {
    var client = new WebSocketBackend();
    _clients.Add(client);
    Assert.Equal(1, client.ClientConnect("127.0.0.1", port, role, token));
    return client;
  }

  private ConnectResult Attempt(int port, byte role = RolePlayer, string token = "", ushort? version = null)
  {
    var client = new WebSocketBackend();
    _clients.Add(client);
    if (version.HasValue)
    {
      client.AnnouncedVersion = version.Value;
    }

    return (ConnectResult)client.ClientConnect("127.0.0.1", port, role, token);
  }

  // A closed socket frees its slot just after the peer can see the close, so the connect is retried.
  private void ConnectOnceASlotFrees(int port)
  {
    var client = new WebSocketBackend();
    _clients.Add(client);
    WaitFor(() => client.ClientConnect("127.0.0.1", port, RolePlayer, "") == 1, "a slot to free", RefusalWaitMs);
  }

  private RawPeer ConnectRaw(int port, int? receiveBufferBytes = null, byte role = RolePlayer,
    bool sendHandshake = true)
  {
    var peer = new RawPeer(port, role, "", receiveBufferBytes, sendHandshake);
    _peers.Add(peer);
    return peer;
  }

  private static void WaitFor(Func<bool> condition, string what, int timeoutMs = WaitMs)
  {
    var deadline = Environment.TickCount64 + timeoutMs;
    while (!condition())
    {
      Assert.True(Environment.TickCount64 < deadline, $"Timed out waiting for {what} after {timeoutMs} ms.");
      Thread.Sleep(5);
    }
  }

  // The negative half of a check: the count must still be `expected` after it has had time to move.
  private static void AssertStays(Func<int> count, int expected, string what)
  {
    var until = Environment.TickCount64 + 200;
    while (Environment.TickCount64 < until)
    {
      var current = count();
      Assert.True(current == expected, $"{what}: expected it to stay {expected} but it became {current}.");
      Thread.Sleep(20);
    }
  }

  // A refused socket is closed at accept: end of stream or a reset. A read that times out throws instead.
  private static bool ServerClosesSocket(int port)
  {
    using var tcp = new TcpClient();
    tcp.Connect(IPAddress.Loopback, port);
    var stream = tcp.GetStream();
    stream.ReadTimeout = WaitMs;
    try
    {
      return stream.Read(new byte[1], 0, 1) == 0;
    }
    catch (IOException error) when (error.InnerException is not SocketException
      { SocketErrorCode: SocketError.TimedOut })
    {
      return true;
    }
  }

  private static void RunWithDeadline(Action action, string what)
  {
    var task = Task.Run(action);
    Assert.True(task.Wait(10000), $"{what} did not return.");
    task.GetAwaiter().GetResult();
  }

  private static (int ConnId, byte Role)[] Authorized()
  {
    return TransportRecorder.ServerAuthorized.ToArray();
  }

  // Connects one more player and waits until the server has put it on its broadcast list, so the list
  // order matches the order of the calls. Returns that connection's id.
  private int ConnectAndAwait(WebSocketBackend server, int port, int expectedCount)
  {
    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == expectedCount, $"connection {expectedCount} to join");
    return Authorized()[expectedCount - 1].ConnId;
  }

  // A bare socket the test writes to byte by byte, so it controls exactly when the upgrade request and the
  // first message arrive.
  private TcpClient ConnectTcp(int port)
  {
    var tcp = new TcpClient { NoDelay = true };
    _tcpPeers.Add(tcp);
    tcp.Connect(IPAddress.Loopback, port);
    return tcp;
  }

  // The padding makes the request long enough that trickling it takes far longer than any wait below.
  private static byte[] UpgradeRequest()
  {
    var request =
      "GET / HTTP/1.1\r\n" +
      "Host: 127.0.0.1\r\n" +
      "Upgrade: websocket\r\n" +
      "Connection: Upgrade\r\n" +
      "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n" +
      "Sec-WebSocket-Version: 13\r\n" +
      $"X-Padding: {new string('a', 200)}\r\n\r\n";
    return Encoding.ASCII.GetBytes(request);
  }

  // True once the server closed the socket (end of stream or a reset); false if it was still open when the
  // wait ran out. Bytes the server sends meanwhile, such as the 101 response, are read and ignored.
  private static bool ServerClosesWithin(TcpClient tcp, int timeoutMs)
  {
    var stream = tcp.GetStream();
    var deadline = Environment.TickCount64 + timeoutMs;
    var buffer = new byte[512];

    while (Environment.TickCount64 < deadline)
    {
      stream.ReadTimeout = (int)Math.Max(1, deadline - Environment.TickCount64);
      try
      {
        if (stream.Read(buffer, 0, buffer.Length) == 0)
        {
          return true;
        }
      }
      catch (IOException error) when (error.InnerException is SocketException { SocketErrorCode: SocketError.TimedOut })
      {
        return false;
      }
      catch (IOException)
      {
        return true;
      }
    }

    return false;
  }

  [Fact]
  public void ServerDisconnect_DropsThatConnectionAloneAndReportsItOnce()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);
    var dropped = ConnectAndAwait(server, port, 1);
    var kept = ConnectAndAwait(server, port, 2);

    server.ServerDisconnect(dropped);
    server.ServerDisconnect(dropped);

    WaitFor(() => TransportRecorder.ServerDisconnected.Contains(dropped), "the dropped connection's disconnect");
    WaitFor(() => TransportRecorder.ClientDisconnects == 1, "the dropped client to be told");
    AssertStays(() => TransportRecorder.ServerDisconnected.Count, 1, "disconnects delivered");
    Assert.Equal(1, server.ServerConnectionCount());

    TransportRecorder.ServerSendToMany(server, new[] { kept }, 7, new byte[] { 1 });
    WaitFor(() => TransportRecorder.ClientReceived.Count == 1, "the other connection to still receive");
  }

  [Fact]
  public void Handshake_ReportsTheGrantedRoleAndRefusesAWrongEditorToken()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server, editMode: true, token: "secret");

    // The wrong token goes first so its refusal is settled before anything else is on the server. Unlike
    // TcpBackend, a refused connection never gets an id here, so the server delivers no disconnect for it.
    Assert.Equal(ConnectResult.WrongToken, Attempt(port, RoleEditor, "wrong"));
    Assert.Empty(Authorized());

    var editor = Connect(port, RoleEditor, "secret");
    var player = Connect(port, RolePlayer);
    WaitFor(() => Authorized().Length == 2, "the two accepted connections to be authorized");
    WaitFor(() => server.ServerConnectionCount() == 2, "both accepted connections to be listed");

    var granted = Authorized();
    Assert.Equal(new[] { RolePlayer, RoleEditor }, granted.Select(a => a.Role).OrderBy(role => role).ToArray());
    Assert.Equal(2, granted.Select(a => a.ConnId).Distinct().Count());
    AssertStays(() => TransportRecorder.ServerDisconnected.Count, 0, "disconnects for connections never admitted");
    Assert.Equal(0, TransportRecorder.ClientDisconnects);

    // The connect order need not match the callback order, so tie each id to its role through the
    // messages the connections themselves send.
    TransportRecorder.ClientSend(editor, 21, new byte[] { 1 });
    TransportRecorder.ClientSend(player, 22, new byte[] { 2 });
    WaitFor(() => TransportRecorder.ServerReceived.Count == 2, "both connections' messages to arrive");

    var received = TransportRecorder.ServerReceived.ToArray();
    Assert.Equal(granted.Single(a => a.Role == RoleEditor).ConnId, received.Single(m => m.Type == 21).ConnId);
    Assert.Equal(granted.Single(a => a.Role == RolePlayer).ConnId, received.Single(m => m.Type == 22).ConnId);
  }

  [Fact]
  public void Handshake_DropsAPeerThatNeverSendsAnUpgradeRequestOnceTheTimeoutPasses()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = 200 };
    var port = Start(server);

    var silent = ConnectTcp(port);

    // Far under the production default, so a backend that ignored the field fails this wait, with seconds of
    // room for a stalled runner past the 200 ms it should take.
    Assert.True(ServerClosesWithin(silent, 4000), "the silent peer was not dropped.");
    Assert.Empty(Authorized());
    Assert.Equal(0, server.ServerConnectionCount());
  }

  [Fact]
  public void Handshake_DropsAPeerThatTricklesTheUpgradeRequestSlowerThanTheTimeoutOverall()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = 500 };
    var port = Start(server);

    var trickler = ConnectTcp(port);
    var request = UpgradeRequest();

    // One byte every 20 ms never leaves a read idle for the 500 ms ReceiveTimeout, and the whole request
    // would take over seven seconds. Only the deadline over the whole stage can end it sooner.
    _ = Task.Run(() =>
    {
      var stream = trickler.GetStream();
      try
      {
        foreach (var b in request)
        {
          stream.WriteByte(b);
          Thread.Sleep(20);
        }
      }
      catch (IOException)
      {
        // The server closed the socket mid-request, which is the outcome under test.
      }
      catch (ObjectDisposedException)
      {
        // The test finished and disposed the socket.
      }
    });

    Assert.True(ServerClosesWithin(trickler, 3000), "the trickling peer was not dropped.");
    Assert.Empty(Authorized());
    Assert.Equal(0, server.ServerConnectionCount());
  }

  [Fact]
  public void Handshake_DropsAPeerThatGoesSilentJustBeforeTheDeadlineWithoutWaitingAnotherTimeout()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = 2000 };
    var port = Start(server);

    var stopwatch = System.Diagnostics.Stopwatch.StartNew();
    var peer = ConnectTcp(port);
    Thread.Sleep(1500);
    peer.GetStream().WriteByte((byte)'G');

    // The deadline lands at 2000 ms. A read that kept the full 2000 ms timeout would only give up near 3500 ms.
    Assert.True(ServerClosesWithin(peer, 4000), "the peer was not dropped.");
    Assert.True(stopwatch.ElapsedMilliseconds < 2900, $"dropped after {stopwatch.ElapsedMilliseconds} ms.");
  }

  [Fact]
  public void Handshake_DropsAPeerThatUpgradesButNeverSendsTheHandshakeMessage()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = 300 };
    var port = Start(server);

    var peer = ConnectTcp(port);
    var request = UpgradeRequest();
    peer.GetStream().Write(request, 0, request.Length);

    Assert.True(ServerClosesWithin(peer, 4000), "the peer that never sent the handshake message was not dropped.");
    Assert.Empty(Authorized());
    Assert.Equal(0, server.ServerConnectionCount());
  }

  [Fact]
  public void Handshake_LeavesAnAdmittedConnectionOpenPastTheTimeout()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = 3000 };
    var port = Start(server);

    var client = Connect(port, RolePlayer);
    WaitFor(() => Authorized().Length == 1, "the player to be authorized");
    WaitFor(() => server.ServerConnectionCount() == 1, "the player to be listed");

    Thread.Sleep(3500);

    Assert.Equal(1, server.ServerConnectionCount());
    Assert.Equal(0, TransportRecorder.ClientDisconnects);

    TransportRecorder.ClientSend(client, 5, new byte[] { 1, 2 });
    WaitFor(() => TransportRecorder.ServerReceived.Count == 1, "the server to receive a message after the timeout");
  }

  [Fact]
  public void ClientMessageArrivesWithItsConnectionId_AndBroadcastReachesEveryClient()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    var sender = Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the sender to join");
    var senderId = Authorized()[0].ConnId;
    var viewer = ConnectRaw(port);
    WaitFor(() => server.ServerConnectionCount() == 2, "the viewer to join");

    var message = new byte[] { 1, 2, 3, 4 };
    TransportRecorder.ClientSend(sender, 5, message);
    WaitFor(() => TransportRecorder.ServerReceived.Count == 1, "the server to receive the message");

    var received = TransportRecorder.ServerReceived.Single();
    Assert.Equal(senderId, received.ConnId);
    Assert.Equal(5, received.Type);
    Assert.Equal(message, received.Payload);

    // A message that is only its type byte reaches the native callback as an empty payload.
    TransportRecorder.ClientSend(sender, 6, Array.Empty<byte>());
    WaitFor(() => TransportRecorder.ServerReceived.Count == 2, "the server to receive the empty message");

    var empty = TransportRecorder.ServerReceived.ToArray()[1];
    Assert.Equal(senderId, empty.ConnId);
    Assert.Equal(6, empty.Type);
    Assert.Equal(0, empty.Length);
    Assert.Empty(empty.Payload!);

    var broadcast = new byte[] { 9, 8, 7 };
    TransportRecorder.ServerBroadcast(server, 6, broadcast);

    WaitFor(() => TransportRecorder.ClientReceived.Count == 1, "the client to receive the broadcast");
    var clientGot = TransportRecorder.ClientReceived.Single();
    Assert.Equal(6, clientGot.Type);
    Assert.Equal(broadcast, clientGot.Payload);

    Assert.Equal(new byte[] { 6, 9, 8, 7 }, viewer.Receive());
  }

  [Fact]
  public void SendToMany_ReachesOnlyTheNamedConnection()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the first client to join");
    var viewer = ConnectRaw(port);
    WaitFor(() => server.ServerConnectionCount() == 2, "the second client to join");
    var viewerId = Authorized()[1].ConnId;

    TransportRecorder.ServerSendToMany(server, new[] { viewerId }, 11, new byte[] { 1 });
    TransportRecorder.ServerBroadcast(server, 12, new byte[] { 2 });

    // Messages arrive in order on a connection, so the viewer seeing 11 then 12 proves the named send
    // reached it; the other client seeing only the broadcast proves it was left out of the named one.
    Assert.Equal(new byte[] { 11, 1 }, viewer.Receive());
    Assert.Equal(new byte[] { 12, 2 }, viewer.Receive());

    WaitFor(() => TransportRecorder.ClientReceived.Count >= 1, "the first client to receive the broadcast");
    AssertStays(() => TransportRecorder.ClientReceived.Count, 1, "messages the first client received");
    Assert.Equal(12, TransportRecorder.ClientReceived.Single().Type);
  }

  [Fact]
  public void SendToMany_ReachesEveryNamedLiveConnectionOnceAndSkipsAStaleId()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    var peers = new RawPeer[3];
    var ids = new int[3];
    for (var i = 0; i < peers.Length; ++i)
    {
      peers[i] = ConnectRaw(port);
      var expectedCount = i + 1;
      WaitFor(() => server.ServerConnectionCount() == expectedCount, $"peer {expectedCount} to join");
      ids[i] = Authorized()[i].ConnId;
    }

    const int staleId = 99999;
    TransportRecorder.ServerSendToMany(server, new[] { ids[0], ids[2], staleId, ids[0] }, 11, new byte[] { 1 });
    TransportRecorder.ServerBroadcast(server, 12, new byte[] { 2 });

    // Messages arrive in order on a connection: a named peer sees 11 then a single 12, so a duplicated id sends
    // it nothing extra; the unnamed peer sees only the broadcast.
    Assert.Equal(new byte[] { 11, 1 }, peers[0].Receive());
    Assert.Equal(new byte[] { 12, 2 }, peers[0].Receive());
    Assert.Equal(new byte[] { 11, 1 }, peers[2].Receive());
    Assert.Equal(new byte[] { 12, 2 }, peers[2].Receive());
    Assert.Equal(new byte[] { 12, 2 }, peers[1].Receive());
    Assert.Equal(3, server.ServerConnectionCount());
  }

  [Fact]
  public void SendToMany_DeliversASnapshotSizedFrameToOneConnectionOnly()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    ConnectAndAwait(server, port, 1);
    ConnectAndAwait(server, port, 2);
    var viewer = ConnectRaw(port);
    WaitFor(() => server.ServerConnectionCount() == 3, "the third client to join");
    var viewerId = Authorized()[2].ConnId;

    var snapshot = new byte[256 * 1024];
    for (var i = 0; i < snapshot.Length; ++i)
    {
      snapshot[i] = (byte)(i * 31 + 7);
    }

    // Reading starts before the send so a full socket buffer cannot stall the send past its timeout.
    var read = Task.Run(() => viewer.Receive());

    TransportRecorder.ServerSendToMany(server, new[] { viewerId }, 11, snapshot);

    var expected = new byte[snapshot.Length + 1];
    expected[0] = 11;
    snapshot.CopyTo(expected, 1);
    Assert.True(read.Wait(WaitMs), "the viewer to read the snapshot-sized message");
    Assert.Equal(expected, read.Result);
    AssertStays(() => TransportRecorder.ClientReceived.Count, 0, "messages the other clients received");

    // The positive control: the same two clients do receive a broadcast, so the silence above is the
    // named send leaving them out rather than them being unable to receive.
    TransportRecorder.ServerBroadcast(server, 12, new byte[] { 2 });
    WaitFor(() => TransportRecorder.ClientReceived.Count == 2, "both other clients to receive the broadcast");
    Assert.All(TransportRecorder.ClientReceived.ToArray(), m => Assert.Equal(12, m.Type));
  }

  [Fact]
  public void StalledPeer_IsDroppedWhileTheOtherPeersKeepReceiving()
  {
    // Each peer has its own queue and sender thread, so the broadcasts return at once; 4000 ms is how long
    // the stalled peer's sender then blocks in a send before that peer, and only that peer, is dropped. The
    // server's accepted socket has a 1 MiB send buffer, so 4 MiB sent to a peer that never reads must
    // block; the loop is the backstop for platforms whose kernel buffers absorb more than that.
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, SendTimeoutMs = 4000 };
    var port = Start(server);

    var healthyA = ConnectAndAwait(server, port, 1);
    var healthyB = ConnectAndAwait(server, port, 2);

    // A tiny receive buffer and no reads, so the messages below cannot fit in the kernel's buffers.
    ConnectRaw(port, receiveBufferBytes: 1024);
    WaitFor(() => server.ServerConnectionCount() == 3, "the stalled peer to join");
    var stalledId = Authorized()[2].ConnId;

    const int bigBytes = 4 * 1024 * 1024;
    const int maxBigMessages = 8;
    var bigMessages = 0;
    while (bigMessages < maxBigMessages && !TransportRecorder.ServerDisconnected.Contains(stalledId))
    {
      TransportRecorder.ServerBroadcast(server, 7, new byte[bigBytes]);
      ++bigMessages;
    }

    WaitFor(() => TransportRecorder.ServerDisconnected.Contains(stalledId), "the stalled peer to be dropped",
      DropWaitMs);
    WaitFor(() => TransportRecorder.ClientReceived.Count(m => m.Length == bigBytes) == 2 * bigMessages,
      "both healthy peers to receive every large message", DropWaitMs);

    TransportRecorder.ServerBroadcast(server, 8, new byte[] { 1, 2, 3 });
    WaitFor(() => TransportRecorder.ClientReceived.Count(m => m.Type == 8) == 2,
      "both healthy peers to receive the next broadcast");

    Assert.DoesNotContain(healthyA, TransportRecorder.ServerDisconnected);
    Assert.DoesNotContain(healthyB, TransportRecorder.ServerDisconnected);
    Assert.Equal(0, TransportRecorder.ClientDisconnects);
    Assert.Equal(2, server.ServerConnectionCount());
  }

  [Fact]
  public void StalledPeer_NeverBlocksTheBroadcastCaller()
  {
    // A send timeout of a whole minute: a broadcast that waited on the stalled peer would blow the deadline
    // below many times over. Only the stalled peer's own sender thread waits on it.
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, SendTimeoutMs = 60000 };
    var port = Start(server);

    var healthy = ConnectAndAwait(server, port, 1);

    // A tiny receive buffer and no reads, so the messages below cannot fit in the kernel's buffers.
    var stalled = ConnectRaw(port, receiveBufferBytes: 1024);
    WaitFor(() => server.ServerConnectionCount() == 2, "the stalled peer to join");
    var stalledId = Authorized()[1].ConnId;

    const int bigBytes = 4 * 1024 * 1024;
    const int bigMessages = 8;
    RunWithDeadline(() =>
    {
      for (var i = 0; i < bigMessages; ++i)
      {
        TransportRecorder.ServerBroadcast(server, 7, new byte[bigBytes]);
      }
    }, "broadcasting to a stalled peer");

    WaitFor(() => TransportRecorder.ClientReceived.Count(m => m.Type == 7) == bigMessages,
      "the healthy peer to receive every large message", 15000);

    // Unread data only shows that bytes reached the stalled peer. That the broadcast never blocked is
    // guarded by the healthy peer receiving every message in time, above.
    WaitFor(() => stalled.HasUnreadData, "the stalled peer to have unread data");

    // The positive proof that the broadcasts did not wait out the timeout: the stalled peer is still
    // connected, because its sender is still inside its first send.
    Assert.DoesNotContain(stalledId, TransportRecorder.ServerDisconnected);
    Assert.DoesNotContain(healthy, TransportRecorder.ServerDisconnected);
    Assert.Equal(2, server.ServerConnectionCount());
  }

  [Fact]
  public void StalledPeer_WhoseQueueOverflows_IsDroppedWithoutWaitingForTheSendTimeout()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, SendTimeoutMs = 60000, MaxQueuedSendBytes = 1024 * 1024 };
    var port = Start(server);

    var healthy = ConnectAndAwait(server, port, 1);

    ConnectRaw(port, receiveBufferBytes: 1024);
    WaitFor(() => server.ServerConnectionCount() == 2, "the stalled peer to join");
    var stalledId = Authorized()[1].ConnId;

    // One message at a time, each read by the healthy peer before the next, so only the stalled peer's
    // queue ever backs up.
    const int messageBytes = 512 * 1024;
    const int maxMessages = 64;
    var sent = 0;
    while (sent < maxMessages && !TransportRecorder.ServerDisconnected.Contains(stalledId))
    {
      TransportRecorder.ServerBroadcast(server, 7, new byte[messageBytes]);
      ++sent;

      var expected = sent;
      WaitFor(() => TransportRecorder.ClientReceived.Count(m => m.Type == 7) == expected,
        "the healthy peer to receive the large message", 15000);
    }

    WaitFor(() => TransportRecorder.ServerDisconnected.Contains(stalledId), "the stalled peer to be dropped");
    Assert.True(TransportRecorder.LogContains("bytes are already waiting to be sent to it"));

    TransportRecorder.ServerBroadcast(server, 8, new byte[] { 1, 2, 3 });
    WaitFor(() => TransportRecorder.ClientReceived.Count(m => m.Type == 8) == 1,
      "the healthy peer to receive the next broadcast");

    Assert.DoesNotContain(healthy, TransportRecorder.ServerDisconnected);
    Assert.Equal(0, TransportRecorder.ClientDisconnects);
    Assert.Equal(1, server.ServerConnectionCount());
  }

  [Fact]
  public void HandshakeFragmentedPastTheCeiling_IsRefusedOnWhatHasActuallyArrived()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    // Five 1 KiB fragments with the end bit never set: past the 4 KiB handshake ceiling, with no declared
    // length for the server to check up front.
    var attacker = ConnectRaw(port, sendHandshake: false);
    for (var i = 0; i < 5; ++i)
    {
      attacker.Send(new byte[1024], endOfMessage: false);
    }

    WaitFor(() => TransportRecorder.LogContains("Refused a message past 4096 bytes"), "the oversize refusal");
    AssertStays(() => TransportRecorder.ServerAuthorized.Count, 0, "authorizations for the oversize handshake");
    Assert.Equal(0, server.ServerConnectionCount());

    // Positive control: a normal player is admitted by the same server afterwards.
    Connect(port, RolePlayer);
    WaitFor(() => Authorized().Length == 1, "the player to be authorized");
    WaitFor(() => server.ServerConnectionCount() == 1, "the player to be listed");
  }

  [Fact]
  public void ClientConnect_FailsWhereNothingListens_AndRecoversAgainstARealServer()
  {
    var client = new WebSocketBackend();
    _clients.Add(client);

    // A refused connect surfaces as a general failure, or as the timeout if the OS is slow to refuse. The
    // port is held by a bound socket that never listens, so nothing else can take it during the attempt.
    using (var holder = new Socket(AddressFamily.InterNetwork, SocketType.Stream, ProtocolType.Tcp))
    {
      holder.Bind(new IPEndPoint(IPAddress.Loopback, 0));
      var heldPort = ((IPEndPoint)holder.LocalEndPoint!).Port;

      var failure = (ConnectResult)client.ClientConnect("127.0.0.1", heldPort, RolePlayer, "");
      Assert.Contains(failure, new[] { ConnectResult.Refused, ConnectResult.TimedOut });
      Assert.True(TransportRecorder.LogContains("Client failed to connect") ||
                  TransportRecorder.LogContains("timed out"));
    }

    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);
    Assert.Equal(1, client.ClientConnect("127.0.0.1", port, RolePlayer, ""));
    WaitFor(() => server.ServerConnectionCount() == 1, "the retried connection to join");
  }

  [Fact]
  public void ServerStop_ClosesConnectedClientsAndDeliversNothingAfterItReturns()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    var clientA = Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the first client to join");
    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 2, "the second client to join");
    var ids = Authorized().Select(a => a.ConnId).ToArray();

    TransportRecorder.ClientSend(clientA, 5, new byte[] { 1 });
    WaitFor(() => TransportRecorder.ServerReceived.Count == 1, "a message while the server is up");

    RunWithDeadline(server.ServerStop, "ServerStop");

    Assert.Equal(0, server.ServerConnectionCount());
    Assert.Equal(ids.OrderBy(id => id), TransportRecorder.ServerDisconnected.ToArray().OrderBy(id => id));

    var received = TransportRecorder.ServerReceived.Count;
    var authorized = TransportRecorder.ServerAuthorized.Count;
    var disconnected = TransportRecorder.ServerDisconnected.Count;

    TransportRecorder.ClientSend(clientA, 5, new byte[] { 2 });
    var late = new WebSocketBackend();
    _clients.Add(late);
    Assert.NotEqual((byte)ConnectResult.Accepted, late.ClientConnect("127.0.0.1", port, RolePlayer, ""));

    AssertStays(() => TransportRecorder.ServerReceived.Count, received, "messages received after ServerStop");
    AssertStays(() => TransportRecorder.ServerAuthorized.Count, authorized, "authorizations after ServerStop");
    AssertStays(() => TransportRecorder.ServerDisconnected.Count, disconnected, "disconnects after ServerStop");
  }

  [Fact]
  public void ServerStop_WaitsForAConnectionThatIsAlreadyDeliveringItsDisconnect()
  {
    using var entered = new ManualResetEventSlim();
    using var release = new ManualResetEventSlim();
    Action<int> holdExit = _ =>
    {
      entered.Set();
      release.Wait(10000);
    };
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, ServerConnectionExiting = holdExit };
    var port = Start(server);

    var client = Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the client to join");
    var id = Authorized()[0].ConnId;

    RunWithDeadline(client.ClientDisconnect, "ClientDisconnect");
    WaitFor(() => entered.IsSet, "the server's connection thread to start exiting");

    var stop = Task.Run(server.ServerStop);
    try
    {
      // The thread is parked before its disconnect callback; a stop that returns now could see that
      // callback land after it, in whatever owns the callbacks next.
      Assert.False(stop.Wait(500), "ServerStop returned before the exiting connection delivered its disconnect.");
      Assert.Empty(TransportRecorder.ServerDisconnected);
    }
    finally
    {
      release.Set();
    }

    Assert.True(stop.Wait(10000), "ServerStop did not return once the connection was released.");
    stop.GetAwaiter().GetResult();
    Assert.Equal(new[] { id }, TransportRecorder.ServerDisconnected.ToArray());
    AssertStays(() => TransportRecorder.ServerDisconnected.Count, 1, "disconnects after ServerStop");
  }

  [Fact]
  public void ClientDisconnect_ReturnsAndTheServerSeesTheConnectionGo()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    var client = Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the client to join");
    var id = Authorized()[0].ConnId;

    RunWithDeadline(client.ClientDisconnect, "ClientDisconnect");

    WaitFor(() => server.ServerConnectionCount() == 0, "the server to drop the connection");
    WaitFor(() => TransportRecorder.ServerDisconnected.Contains(id), "the server's disconnect callback");
  }

  [Fact]
  public void ClientWhoseServerGoesAway_IsToldExactlyOnce()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    var client = Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the client to join");
    Assert.Equal(0, TransportRecorder.ClientDisconnects);

    RunWithDeadline(server.ServerStop, "ServerStop");

    WaitFor(() => TransportRecorder.ClientDisconnects == 1, "the client's disconnect callback");
    AssertStays(() => TransportRecorder.ClientDisconnects, 1, "client disconnect callbacks");

    RunWithDeadline(client.ClientDisconnect, "ClientDisconnect");
    AssertStays(() => TransportRecorder.ClientDisconnects, 1, "client disconnect callbacks after ClientDisconnect");
  }

  [Fact]
  public void ReconnectRacingTheOldLoopsExit_IsNotReportedAsALoss()
  {
    var serverA = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var portA = Start(serverA);
    var serverB = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var portB = Start(serverB);

    var client = Connect(portA, RolePlayer);
    WaitFor(() => serverA.ServerConnectionCount() == 1, "the client to join the first server");

    // Runs on the old receive thread after it stopped running and before it releases its connection, so
    // the reconnect installs the replacement ahead of the loop's compare-and-swap.
    var hookStarted = 0;
    var hookDone = 0;
    var reconnectResult = -1;
    client.ClientReceiveLoopExiting = () =>
    {
      if (Interlocked.Exchange(ref hookStarted, 1) != 0)
      {
        return;
      }

      try
      {
        Volatile.Write(ref reconnectResult, client.ClientConnect("127.0.0.1", portB, RolePlayer, ""));
      }
      finally
      {
        Volatile.Write(ref hookDone, 1);
      }
    };

    RunWithDeadline(serverA.ServerStop, "ServerStop of the first server");

    WaitFor(() => Volatile.Read(ref hookDone) == 1, "the reconnect inside the old loop's exit");
    WaitFor(() => serverB.ServerConnectionCount() == 1, "the client to join the second server");
    Assert.Equal(1, Volatile.Read(ref reconnectResult));

    // A loss reported here would be for the connection that was just replaced, not the live one.
    AssertStays(() => TransportRecorder.ClientDisconnects, 0, "client disconnect callbacks after the reconnect");

    TransportRecorder.ServerBroadcast(serverB, 21, new byte[] { 3 });
    WaitFor(() => TransportRecorder.ClientReceived.Count == 1, "the replacement connection to receive");
    Assert.Equal(21, TransportRecorder.ClientReceived.Single().Type);

    // The old loop's compare-and-swap must have left the replacement installed for sends too.
    TransportRecorder.ClientSend(client, 22, new byte[] { 4 });
    WaitFor(() => TransportRecorder.ServerReceived.Any(m => m.Type == 22), "the second server to receive the client's send");

    // The real loss still gets reported, once, for the replacement.
    client.ClientReceiveLoopExiting = null;
    RunWithDeadline(serverB.ServerStop, "ServerStop of the second server");

    WaitFor(() => TransportRecorder.ClientDisconnects == 1, "the replacement's loss to be reported");
    AssertStays(() => TransportRecorder.ClientDisconnects, 1, "client disconnect callbacks after the real loss");
  }

  // Two players, the second of which does `flood`: only that one must be dropped, and the first still sends
  // and receives.
  private void AssertOnlyTheFlooderIsDropped(WebSocketBackend server, int port, Action<WebSocketBackend> flood, string reason)
  {
    var healthy = Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the healthy player to join");
    var flooder = Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 2, "the flooding player to join");
    var healthyId = Authorized()[0].ConnId;
    var flooderId = Authorized()[1].ConnId;

    flood(flooder);

    WaitFor(() => TransportRecorder.ServerDisconnected.Contains(flooderId), "the flooder to be dropped");
    Assert.True(TransportRecorder.LogContains($"Dropping connection {flooderId}"));
    Assert.True(TransportRecorder.LogContains(reason), $"Expected a log containing '{reason}'.");

    TransportRecorder.ClientSend(healthy, 41, new byte[] { 1 });
    WaitFor(() => TransportRecorder.ServerReceived.Any(m => m.Type == 41 && m.ConnId == healthyId),
      "the healthy player's message to arrive");
    TransportRecorder.ServerBroadcast(server, 9, new byte[] { 2 });
    WaitFor(() => TransportRecorder.ClientReceived.Any(m => m.Type == 9), "the broadcast to reach the healthy player");

    Assert.DoesNotContain(healthyId, TransportRecorder.ServerDisconnected);
    Assert.Equal(1, server.ServerConnectionCount());
  }

  [Fact]
  public void APlayerOverItsByteRate_IsDroppedAlone()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, PlayerLimits = new InboundLimits(64 * 1024, 1, 4096) };
    var port = Start(server);

    AssertOnlyTheFlooderIsDropped(server, port, flooder =>
    {
      for (var i = 0; i < 100; ++i)
      {
        TransportRecorder.ClientSend(flooder, 40, new byte[100]);
      }
    }, "over the limit of 1 bytes per second");

    Assert.InRange(TransportRecorder.ServerReceived.Count(m => m.Type == 40), 1, 40);
  }

  [Fact]
  public void APlayerFloodingTinyMessages_IsDroppedAlone()
  {
    // By size alone all 200 two-byte messages fit the burst; the charge per message is what stops them.
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, PlayerLimits = new InboundLimits(64 * 1024, 1, 4096) };
    var port = Start(server);

    AssertOnlyTheFlooderIsDropped(server, port, flooder =>
    {
      for (var i = 0; i < 200; ++i)
      {
        TransportRecorder.ClientSend(flooder, 40, new byte[1]);
      }
    }, "over the limit of 1 bytes per second");

    Assert.InRange(TransportRecorder.ServerReceived.Count(m => m.Type == 40), 1, 4096 / 66);
  }

  [Fact]
  public void APlayerSendingInputAtAHighRate_IsNotDropped()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);
    var player = Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the player to join");

    for (var i = 0; i < 2000; ++i)
    {
      TransportRecorder.ClientSend(player, 40, new byte[215]);
    }

    WaitFor(() => TransportRecorder.ServerReceived.Count(m => m.Type == 40) == 2000, "every input to arrive", 20000);
    Assert.Empty(TransportRecorder.ServerDisconnected);
  }

  [Fact]
  public void APlayerMessageOverTheDefaultCeiling_DropsThatPlayerAlone()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    AssertOnlyTheFlooderIsDropped(server, port,
      flooder => TransportRecorder.ClientSend(flooder, 40, new byte[64 * 1024]), "Refused a message past 65536 bytes");

    Assert.DoesNotContain(TransportRecorder.ServerReceived, m => m.Type == 40);
  }

  [Fact]
  public void APlayerWhoseMessageCannotBeQueued_IsDroppedAlone()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);
    TransportRecorder.RefuseType(40);

    AssertOnlyTheFlooderIsDropped(server, port,
      flooder => TransportRecorder.ClientSend(flooder, 40, new byte[] { 1 }), "reached the queue limit");
  }

  [Fact]
  public void AnEditorOnAnEditServer_CanSendAMegabyteMessage()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server, editMode: true, token: "secret");

    var editor = Connect(port, RoleEditor, "secret");
    WaitFor(() => server.ServerConnectionCount() == 1, "the editor to join");

    TransportRecorder.ClientSend(editor, 40, new byte[1 << 20]);

    WaitFor(() => TransportRecorder.ServerReceived.Any(m => m.Type == 40 && m.Length == 1 << 20),
      "the editor's large message to arrive");
    Assert.Empty(TransportRecorder.ServerDisconnected);
  }

  [Fact]
  public void ServerStart_OnAPortAnotherBackendHolds_ThrowsAddressInUseAndLeavesTheBackendStartable()
  {
    var first = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var heldPort = Start(first);
    var second = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    _servers.Add(second);

    var error = Assert.Throws<SocketException>(() => second.ServerStart(heldPort, false, ""));
    Assert.Equal(SocketError.AddressAlreadyInUse, error.SocketErrorCode);
    Assert.Equal(0, second.ServerConnectionCount());

    var freePort = second.ServerStart(0, false, "");
    Assert.True(freePort > 0);
    Assert.NotEqual(heldPort, freePort);

    Connect(freePort, RolePlayer);
    WaitFor(() => second.ServerConnectionCount() == 1, "the restarted backend to accept a client");

    Connect(heldPort, RolePlayer);
    WaitFor(() => first.ServerConnectionCount() == 1, "the original holder to still accept a client");
  }

  [Fact]
  public void ServerStart_OnEveryInterface_IsRefusedWhileALoopbackServerHoldsThePort()
  {
    // BSD address reuse lets the two share a port on macOS, and the transport keeps that default there.
    if (OperatingSystem.IsMacOS())
    {
      return;
    }

    var loopback = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var heldPort = Start(loopback);
    // Refused at the bind, so it never listens on every interface.
    var wildcard = new WebSocketBackend { BindAddress = IPAddress.Any };
    _servers.Add(wildcard);

    var error = Assert.Throws<SocketException>(() => wildcard.ServerStart(heldPort, false, ""));
    Assert.Equal(ServerStartError.AddressInUse, Transport.StartErrorFor(error.SocketErrorCode));

    Connect(heldPort, RolePlayer);
    WaitFor(() => loopback.ServerConnectionCount() == 1, "the loopback holder to still accept a client");
  }

  [Fact]
  public void ServerStart_OnLoopback_IsRefusedWhileAWildcardListenerHoldsThePort()
  {
    // Elsewhere a socket that is bound but not listening holds nothing against a reusing listener.
    if (!OperatingSystem.IsWindows())
    {
      return;
    }

    // The backends' own listener, bound without listening so that no firewall prompt is raised.
    // Read once: the property sets the option again, which a bound socket refuses.
    var wildcard = TransportBackend.CreateListener(IPAddress.Any, 0).Server;
    var loopback = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    _servers.Add(loopback);
    int heldPort;

    using (wildcard)
    {
      wildcard.Bind(new IPEndPoint(IPAddress.Any, 0));
      heldPort = ((IPEndPoint)wildcard.LocalEndPoint!).Port;

      var error = Assert.Throws<SocketException>(() => loopback.ServerStart(heldPort, false, ""));
      Assert.Equal(ServerStartError.AddressInUse, Transport.StartErrorFor(error.SocketErrorCode));
    }

    Assert.Equal(heldPort, loopback.ServerStart(heldPort, false, ""));
  }

  [Fact]
  public void ServerStart_OnThePortItJustClosed_ListensAgain()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);
    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the first client to join");

    // The server closes first, which leaves its end of the connection lingering on the port.
    RunWithDeadline(server.ServerStop, "ServerStop");

    Assert.Equal(port, server.ServerStart(port, false, ""));
    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "a client to join the restarted server");
  }

  [Fact]
  public void ServerStart_WithPortZero_ReturnsThePortTheOsPickedAndListensOnIt()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    _servers.Add(server);

    var port = server.ServerStart(0, false, "");
    Assert.True(port > 0);
    Assert.True(TransportRecorder.LogContains($"WebSocket server listening on port {port} "));

    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the client to join the OS-picked port");

    Assert.Equal(port, server.ServerStart(0, false, ""));
  }

  [Fact]
  public void Handshake_AWrongVersionIsToldSo()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    Assert.Equal(ConnectResult.WrongVersion, Attempt(port, version: TransportBackend.ProtocolVersion + 1));
    Assert.Empty(Authorized());
    Assert.Equal(ConnectResult.Accepted, Attempt(port));
  }

  [Fact]
  public void Handshake_AcceptedIsTheFirstMessageEvenWhileTheServerBroadcasts()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);
    using var stop = new CancellationTokenSource();
    var broadcasts = Task.Run(() =>
    {
      while (!stop.IsCancellationRequested)
      {
        TransportRecorder.ServerBroadcast(server, 12, new byte[] { 2 });
        Thread.Sleep(1);
      }
    });

    try
    {
      for (var i = 0; i < 10; ++i)
      {
        // RawPeer asserts its first message is the answer.
        var peer = ConnectRaw(port);
        Assert.Equal(ConnectResult.Accepted, peer.Answer);
        Assert.Equal(new byte[] { 12, 2 }, peer.Receive());
      }
    }
    finally
    {
      stop.Cancel();
      broadcasts.Wait(WaitMs);
    }
  }

  [Fact]
  public void Caps_AFullServerClosesTheNextSocketAndAdmitsOnceAConnectionLeaves()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, MaxConnections = 2 };
    var port = Start(server);

    var first = Connect(port, RolePlayer);
    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 2, "both clients to join");

    Assert.True(ServerClosesSocket(port));
    Assert.True(TransportRecorder.LogContains("Rejected a connection: ServerFull."));
    Assert.Equal(2, server.ServerConnectionCount());

    RunWithDeadline(first.ClientDisconnect, "ClientDisconnect");
    WaitFor(() => TransportRecorder.ServerDisconnected.Count == 1, "the server to drop the first client");

    ConnectOnceASlotFrees(port);
    WaitFor(() => server.ServerConnectionCount() == 2, "the next client to take the slot");
  }

  [Fact]
  public void Caps_OneAddressIsHeldToItsOwnLimit()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, MaxConnectionsPerAddress = 1 };
    var port = Start(server);

    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the first client to join");

    Assert.True(ServerClosesSocket(port));
    Assert.True(TransportRecorder.LogContains("Rejected a connection: TooManyFromAddress."));
    Assert.Equal(1, server.ServerConnectionCount());
  }

  [Fact]
  public void Caps_AConnectionStillInItsHandshakeHoldsASlot()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, MaxConnections = 1, HandshakeTimeoutMs = NoHandshakeTimeoutMs };
    var port = Start(server);
    ConnectTcp(port);

    Assert.True(ServerClosesSocket(port));
    Assert.True(TransportRecorder.LogContains("Rejected a connection: ServerFull."));
  }

  [Fact]
  public void Caps_AHandshakeThatTimesOutReleasesItsSlot()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, MaxConnections = 1, HandshakeTimeoutMs = 200 };
    var port = Start(server);
    var silent = ConnectTcp(port);

    Assert.True(ServerClosesWithin(silent, RefusalWaitMs), "the silent peer was not dropped.");

    // The real client gets the default room for its handshake, however slow the machine.
    server.HandshakeTimeoutMs = NoHandshakeTimeoutMs;
    ConnectOnceASlotFrees(port);
    WaitFor(() => server.ServerConnectionCount() == 1, "the next client to take the slot");
  }

  [Fact]
  public void Caps_ARefusedTokenReleasesItsSlot()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, MaxConnections = 1, HandshakeTimeoutMs = NoHandshakeTimeoutMs };
    var port = Start(server, editMode: true, token: "secret");

    Assert.Equal(ConnectResult.WrongToken, Attempt(port, RoleEditor, "wrong"));

    ConnectOnceASlotFrees(port);
    WaitFor(() => server.ServerConnectionCount() == 1, "the next client to take the slot");
    Assert.Single(Authorized());
  }

  [Fact]
  public void Caps_ADisconnectReleasesItsSlot()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback, MaxConnections = 1 };
    var port = Start(server);

    var first = Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the first client to join");
    RunWithDeadline(first.ClientDisconnect, "ClientDisconnect");
    WaitFor(() => TransportRecorder.ServerDisconnected.Count == 1, "the server to drop the first client");

    ConnectOnceASlotFrees(port);
    WaitFor(() => server.ServerConnectionCount() == 1, "the next client to take the slot");
  }

  [Fact]
  public void ServerStart_OnALoopbackAddress_ListensThereOnly()
  {
    var server = new WebSocketBackend { BindAddress = IPAddress.Loopback };
    _servers.Add(server);

    var port = server.ServerStart(0, false, "");
    Assert.Equal(new IPEndPoint(IPAddress.Loopback, port), server.ListenerEndpoint);

    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "a client to join over loopback");
  }

  [Fact]
  public void ServerStart_OnAnAddressThisMachineLacks_ThrowsAndLeavesTheBackendStartable()
  {
    // TEST-NET-1, which is never assigned to a real interface.
    var server = new WebSocketBackend { BindAddress = IPAddress.Parse("192.0.2.1") };
    _servers.Add(server);

    var error = Assert.Throws<SocketException>(() => server.ServerStart(0, false, ""));
    Assert.Equal(SocketError.AddressNotAvailable, error.SocketErrorCode);
    Assert.Null(server.ListenerEndpoint);

    server.BindAddress = IPAddress.Loopback;
    Connect(server.ServerStart(0, false, ""), RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the restarted backend to accept a client");
  }
}
