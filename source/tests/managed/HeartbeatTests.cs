using System;
using System.Collections.Generic;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Threading;
using System.Threading.Tasks;
using ECS3DNetTransport;
using Xunit;

namespace ECS3DManagedTests;

// The client heartbeat and the server's silence timeout, over loopback sockets on both backends.
[Collection("Transport")]
public sealed class HeartbeatTests : IDisposable
{
  private const byte RolePlayer = 0;
  private const byte HandshakeType = 0xFF;
  private const byte ConnectAnswerType = 0xFE;
  private static readonly byte[] PlayerHandshake = [0, (byte)TransportBackend.ProtocolVersion, RolePlayer];
  private const int WaitMs = 10000;

  // Long enough that a client never beats during a test.
  private const int Mute = 600_000;

  private readonly List<TransportBackend> _servers = new();
  private readonly List<TransportBackend> _clients = new();
  // Hand-driven peers, kept open until Dispose so their connections outlive the sending helpers.
  private readonly List<IDisposable> _raw = new();

  public HeartbeatTests()
  {
    TransportRecorder.Register();
    TransportRecorder.Reset();
  }

  public void Dispose()
  {
    foreach (var client in _clients)
    {
      try { client.ClientDisconnect(); } catch { /* best effort */ }
    }

    foreach (var peer in _raw)
    {
      peer.Dispose();
    }

    foreach (var server in _servers)
    {
      try { server.ServerStop(); } catch { /* best effort */ }
    }

    TransportRecorder.Unregister();
  }

  private static TransportBackend Create(bool webSocket)
  {
    return webSocket ? new WebSocketBackend() : new TcpBackend();
  }

  private int Start(TransportBackend server)
  {
    _servers.Add(server);
    server.BindAddress = IPAddress.Loopback;
    return server.ServerStart(0, false, "");
  }

  private TransportBackend Connect(bool webSocket, int port, int heartbeatMs)
  {
    var client = Create(webSocket);
    client.HeartbeatIntervalMs = heartbeatMs;
    _clients.Add(client);
    Assert.Equal(1, client.ClientConnect("127.0.0.1", port, RolePlayer, ""));
    return client;
  }

  private static void WaitFor(Func<bool> condition, string what)
  {
    var deadline = Environment.TickCount64 + WaitMs;
    while (!condition())
    {
      Assert.True(Environment.TickCount64 < deadline, $"Timed out waiting for {what}.");
      Thread.Sleep(5);
    }
  }

  private static void RunWithDeadline(Action action, string what)
  {
    var task = Task.Run(action);
    Assert.True(task.Wait(WaitMs), $"{what} did not return.");
    task.GetAwaiter().GetResult();
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void KeepsAnIdleClientAndDropsASilentPeer(bool webSocket)
  {
    var server = Create(webSocket);
    server.SilenceTimeoutMs = 2000;
    var port = Start(server);

    var client = Connect(webSocket, port, 100);
    WaitFor(() => server.ServerConnectionCount() == 1, "the client to join");
    Connect(webSocket, port, Mute);
    WaitFor(() => TransportRecorder.ServerAuthorized.Count == 2, "the silent peer to join");
    var silentId = TransportRecorder.ServerAuthorized.ToArray()[1].ConnId;

    WaitFor(() => !TransportRecorder.ServerDisconnected.IsEmpty, "the silent peer to be dropped");

    // Well past the timeout again, the client that has sent nothing itself is still there.
    Thread.Sleep(2500);
    Assert.Equal(new[] { silentId }, TransportRecorder.ServerDisconnected.ToArray());
    Assert.Single(TransportRecorder.Logs.ToArray(), line => line.Contains($"Dropping connection {silentId}:"));
    Assert.Equal(1, server.ServerConnectionCount());
    Assert.Empty(TransportRecorder.ServerReceived);

    // Reserved types are filtered on both receive paths; the ordinary ones after them arrive.
    TransportRecorder.ClientSend(client, 0xFC, []);
    TransportRecorder.ClientSend(client, 4, []);
    TransportRecorder.ServerBroadcast(server, 0xFD, []);
    TransportRecorder.ServerBroadcast(server, 4, []);
    WaitFor(() => !TransportRecorder.ServerReceived.IsEmpty && !TransportRecorder.ClientReceived.IsEmpty,
      "both ordinary messages");
    Assert.Equal(new byte[] { 4 }, TransportRecorder.ServerReceived.ToArray().Select(m => m.Type));
    Assert.Equal(new byte[] { 4 }, TransportRecorder.ClientReceived.ToArray().Select(m => m.Type));
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void WithTheTimeoutOffKeepsASilentPeer(bool webSocket)
  {
    var kept = Create(webSocket);
    kept.SilenceTimeoutMs = 1000;
    kept.SetClientTimeout(0);
    var dropping = Create(webSocket);
    dropping.SilenceTimeoutMs = 1000;

    Connect(webSocket, Start(kept), Mute);
    WaitFor(() => kept.ServerConnectionCount() == 1, "the first silent peer to join");
    Connect(webSocket, Start(dropping), Mute);
    WaitFor(() => TransportRecorder.ServerAuthorized.Count == 2, "the second silent peer to join");

    // The second server drops its peer, so the first has had longer than that to drop its own.
    WaitFor(() => !TransportRecorder.ServerDisconnected.IsEmpty, "the positive control's drop");
    Assert.Equal(0, dropping.ServerConnectionCount());
    Assert.Equal(1, kept.ServerConnectionCount());
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void KeepsAPeerStillSendingOneLargeMessage(bool webSocket)
  {
    var server = Create(webSocket);
    server.SilenceTimeoutMs = 1500;
    var port = Start(server);

    // 30 pieces 100 ms apart, so the message takes twice the timeout.
    if (webSocket)
    {
      SendSlowlyOverWebSocket(port);
    }
    else
    {
      SendSlowlyOverTcp(port);
    }

    WaitFor(() => !TransportRecorder.ServerReceived.IsEmpty, "the whole message to arrive");
    Assert.Empty(TransportRecorder.ServerDisconnected);

    // Once it goes quiet it is dropped like any other.
    WaitFor(() => !TransportRecorder.ServerDisconnected.IsEmpty, "the quiet peer to be dropped");
  }

  private void SendSlowlyOverTcp(int port)
  {
    var peer = new TcpClient { NoDelay = true };
    _raw.Add(peer);
    peer.Connect(IPAddress.Loopback, port);
    var stream = peer.GetStream();
    var handshake = TcpBackend.FrameBytes(HandshakeType, PlayerHandshake);
    stream.Write(handshake, 0, handshake.Length);

    var frame = TcpBackend.FrameBytes(0x21, new byte[30_000]);
    for (var offset = 0; offset < frame.Length; offset += 1000)
    {
      stream.Write(frame, offset, Math.Min(1000, frame.Length - offset));
      Thread.Sleep(100);
    }
  }

  private void SendSlowlyOverWebSocket(int port)
  {
    var peer = new ClientWebSocket();
    _raw.Add(peer);
    using var cts = new CancellationTokenSource(WaitMs * 2);
    peer.ConnectAsync(new Uri($"ws://127.0.0.1:{port}/"), cts.Token).GetAwaiter().GetResult();

    void Send(byte[] bytes, bool endOfMessage)
    {
      peer.SendAsync(new ArraySegment<byte>(bytes), WebSocketMessageType.Binary, endOfMessage, cts.Token)
        .GetAwaiter().GetResult();
    }

    Send([HandshakeType, .. PlayerHandshake], true);

    var piece = new byte[1000];
    piece[0] = 0x21;
    for (var i = 0; i < 30; ++i)
    {
      Send(piece, i == 29);
      Thread.Sleep(100);
    }
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void EndsWithItsConnectionAndAReconnectGetsANewOne(bool webSocket)
  {
    var server = Create(webSocket);
    server.SilenceTimeoutMs = 2000;
    var client = Connect(webSocket, Start(server), 100);
    WaitFor(() => client.ClientHeartbeatThread is { IsAlive: true }, "the heartbeat to start");
    var first = client.ClientHeartbeatThread!;

    server.ServerStop();
    WaitFor(() => !first.IsAlive, "the heartbeat of the lost connection to end");
    WaitFor(() => TransportRecorder.ClientDisconnects == 1, "the client to be told");

    var next = Create(webSocket);
    next.SilenceTimeoutMs = 2000;
    Assert.Equal(1, client.ClientConnect("127.0.0.1", Start(next), RolePlayer, ""));
    WaitFor(() => client.ClientHeartbeatThread != first, "a new heartbeat");
    var second = client.ClientHeartbeatThread!;
    Thread.Sleep(2500);
    Assert.Equal(1, next.ServerConnectionCount());

    RunWithDeadline(client.ClientDisconnect, "ClientDisconnect");
    Assert.False(second.IsAlive);
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void DisconnectJoinsTheHeartbeatWhileTheServerDoesNotRead(bool webSocket)
  {
    using var listener = new TcpListener(IPAddress.Loopback, 0);
    listener.Start();
    // Accepts, upgrades a WebSocket, answers the handshake, and then never reads.
    var accepted = Task.Run(() =>
    {
      var tcp = listener.AcceptTcpClient();
      if (webSocket)
      {
        WebSocketBackend.PerformServerHandshake(tcp.GetStream());
      }

      const byte ok = (byte)ConnectResult.Accepted;
      byte[] answer = webSocket ? [0x82, 0x02, ConnectAnswerType, ok] : TcpBackend.FrameBytes(ConnectAnswerType, [ok]);
      tcp.GetStream().Write(answer, 0, answer.Length);

      return tcp;
    });

    var client = Connect(webSocket, ((IPEndPoint)listener.LocalEndpoint).Port, 20);
    Assert.True(accepted.Wait(WaitMs), "the listener did not accept.");
    using var unread = accepted.Result;
    WaitFor(() => client.ClientHeartbeatThread is { IsAlive: true }, "the heartbeat to start");
    var heartbeat = client.ClientHeartbeatThread!;

    // Large enough to stall in the socket, so the sender is blocked while the client disconnects.
    var send = Task.Run(() => TransportRecorder.ClientSend(client, 4, new byte[32 * 1024 * 1024]));
    Thread.Sleep(100);
    RunWithDeadline(client.ClientDisconnect, "ClientDisconnect");

    Assert.False(heartbeat.IsAlive);
    Assert.True(send.Wait(WaitMs), "the blocked send did not return.");
  }

  [Fact]
  public void SilenceClockReportsOnlyAGapMuchLongerThanItsInterval()
  {
    var clock = new SilenceClock(1000, 0);

    Assert.False(clock.Stalled(1000));
    Assert.False(clock.Stalled(6000));
    Assert.True(clock.Stalled(60000));
    Assert.False(clock.Stalled(61000));
  }
}
