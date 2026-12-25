using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using ECS3DNetTransport;
using Xunit;

namespace ECS3DManagedTests;

// Transport's callbacks are process-wide statics, so every test that observes them runs alone.
[CollectionDefinition("Transport", DisableParallelization = true)]
public class TransportCollection
{
}

// Drives a real TcpBackend over loopback sockets. Every wait polls a condition against a deadline so a
// regression fails with a message instead of hanging the run; the timeouts a test needs to see fire are
// shortened through the backend's internal fields.
[Collection("Transport")]
public sealed class TcpBackendLoopbackTests : IDisposable
{
  private const byte RolePlayer = 0;
  private const byte RoleEditor = 1;
  private const byte HandshakeType = 0xFF;
  private const byte ConnectAnswerType = 0xFE;
  private const int WaitMs = 5000;

  // A stalled peer is dropped about SendTimeoutMs (4000 in the test that waits for it) after its sender thread
  // blocks, so the wait must outlast that.
  private const int DropWaitMs = 15000;

  // Long enough that a drop seen inside any wait is the refusal, never the server's handshake timeout.
  private const int NoHandshakeTimeoutMs = 60000;

  // A refusal is immediate on a healthy machine; the longer wait only absorbs scheduler stalls on a loaded
  // runner and costs nothing when it passes.
  private const int RefusalWaitMs = 20000;
  private const int MaxStartAttempts = 5;

  private readonly List<TcpBackend> _servers = new();
  private readonly List<TcpBackend> _clients = new();
  private readonly List<RawPeer> _peers = new();
  private readonly List<TcpClient> _silent = new();

  public TcpBackendLoopbackTests()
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

    foreach (var peer in _peers)
    {
      peer.Dispose();
    }

    foreach (var silent in _silent)
    {
      try { silent.Close(); } catch { /* ignore */ }
    }

    foreach (var server in _servers)
    {
      try { server.ServerStop(); } catch { /* best effort */ }
    }

    TransportRecorder.Unregister();
  }

  // A raw socket speaking the wire format by hand, so a test controls exactly when (and whether) it reads
  // or writes.
  private sealed class RawPeer : IDisposable
  {
    private readonly TcpClient _tcp;

    public NetworkStream Stream { get; }

    // The server's answer to the handshake, the first frame it sends.
    public ConnectResult Answer { get; }

    public RawPeer(int port, byte role, string token, int? receiveBufferBytes)
    {
      _tcp = new TcpClient { NoDelay = true };
      if (receiveBufferBytes.HasValue)
      {
        _tcp.ReceiveBufferSize = receiveBufferBytes.Value;
      }

      _tcp.Connect(IPAddress.Loopback, port);
      Stream = _tcp.GetStream();
      Stream.ReadTimeout = WaitMs;

      Write(TcpBackend.FrameBytes(HandshakeType, HandshakePayload(role, token)));

      Assert.True(TcpBackend.ReadFrame(Stream, out var type, out var answer));
      Assert.Equal(ConnectAnswerType, type);
      Answer = (ConnectResult)Assert.Single(answer);
    }

    public void Write(byte[] bytes, int offset = 0, int count = -1)
    {
      Stream.Write(bytes, offset, count < 0 ? bytes.Length - offset : count);
    }

    public void Dispose()
    {
      try { _tcp.Close(); } catch { /* ignore */ }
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

  private int Start(TcpBackend server, bool editMode = false, string token = "")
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

  private TcpBackend Connect(int port, byte role, string token = "")
  {
    var client = new TcpBackend();
    _clients.Add(client);
    Assert.Equal(1, client.ClientConnect("127.0.0.1", port, role, token));
    return client;
  }

  private static byte[] HandshakePayload(byte role, string token = "")
  {
    return new byte[] { 0, (byte)TransportBackend.ProtocolVersion, role }.Concat(Encoding.UTF8.GetBytes(token))
      .ToArray();
  }

  private RawPeer ConnectRaw(int port, int? receiveBufferBytes = null, byte role = RolePlayer)
  {
    var peer = new RawPeer(port, role, "", receiveBufferBytes);
    _peers.Add(peer);
    return peer;
  }

  private ConnectResult Attempt(int port, byte role = RolePlayer, string token = "", ushort? version = null)
  {
    var client = new TcpBackend();
    _clients.Add(client);
    if (version.HasValue)
    {
      client.AnnouncedVersion = version.Value;
    }

    return (ConnectResult)client.ClientConnect("127.0.0.1", port, role, token);
  }

  private static void WaitFor(Func<bool> condition, string what, int timeoutMs = WaitMs, Func<string>? state = null)
  {
    var deadline = Environment.TickCount64 + timeoutMs;
    while (!condition())
    {
      Assert.True(Environment.TickCount64 < deadline,
        $"Timed out waiting for {what} after {timeoutMs} ms{(state == null ? "" : $" ({state()})")}.");
      Thread.Sleep(5);
    }
  }

  private static string RecorderState()
  {
    var authorized = string.Join(", ",
      TransportRecorder.ServerAuthorized.ToArray().Select(a => $"{a.ConnId}:{a.Role}"));
    return $"server disconnects [{string.Join(", ", TransportRecorder.ServerDisconnected.ToArray())}], " +
           $"authorized [{authorized}], client disconnects {TransportRecorder.ClientDisconnects}, " +
           $"logs [{string.Join(" | ", TransportRecorder.Logs.ToArray())}]";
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
  private int ConnectAndAwait(TcpBackend server, int port, int expectedCount)
  {
    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == expectedCount, $"connection {expectedCount} to join");
    return Authorized()[expectedCount - 1].ConnId;
  }

  [Fact]
  public void ServerDisconnect_DropsThatConnectionAloneAndReportsItOnce()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = NoHandshakeTimeoutMs };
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
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = NoHandshakeTimeoutMs };
    var port = Start(server, editMode: true, token: "secret");

    // The wrong token goes first so its refusal is settled before anything else is on the server.
    Assert.Equal(ConnectResult.WrongToken, Attempt(port, RoleEditor, "wrong"));
    WaitFor(() => !TransportRecorder.ServerDisconnected.IsEmpty, "the refused editor to be dropped", RefusalWaitMs,
      RecorderState);
    var refusedId = TransportRecorder.ServerDisconnected.Single();
    Assert.True(TransportRecorder.LogContains("Rejected a connection that failed the handshake."));

    var editor = Connect(port, RoleEditor, "secret");
    var player = Connect(port, RolePlayer);
    WaitFor(() => Authorized().Length == 2, "the two accepted connections to be authorized");
    WaitFor(() => server.ServerConnectionCount() == 2, "both accepted connections to be listed");

    var granted = Authorized();
    Assert.Equal(new[] { RolePlayer, RoleEditor }, granted.Select(a => a.Role).OrderBy(role => role).ToArray());
    Assert.DoesNotContain(granted, a => a.ConnId == refusedId);
    Assert.Equal(3, granted.Select(a => a.ConnId).Append(refusedId).Distinct().Count());
    Assert.Single(TransportRecorder.ServerDisconnected);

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
  public void Handshake_RefusesAFrameOverTheHandshakeCeilingButAdmitsOneAtIt()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = NoHandshakeTimeoutMs };
    var port = Start(server);

    // The body is the type byte, the version, the role byte and the token, so a 4092 byte token makes exactly 4096.
    Connect(port, RolePlayer, new string('a', 4092));
    WaitFor(() => server.ServerConnectionCount() == 1, "the handshake at the ceiling to be admitted",
      state: RecorderState);
    Assert.Empty(TransportRecorder.ServerDisconnected);

    using var oversized = new TcpClient();
    oversized.Connect(IPAddress.Loopback, port);
    var frame = TcpBackend.FrameBytes(HandshakeType, new byte[5000]);
    oversized.GetStream().Write(frame, 0, frame.Length);

    WaitFor(() => !TransportRecorder.ServerDisconnected.IsEmpty, "the oversized handshake to be dropped",
      RefusalWaitMs, RecorderState);
    Assert.True(TransportRecorder.LogContains("Refused a 5001 byte frame; the limit here is 4096."),
      RecorderState());
    Assert.Single(TransportRecorder.ServerAuthorized);
    Assert.Equal(1, server.ServerConnectionCount());
  }

  [Fact]
  public void Handshake_DropsAPeerThatTricklesItPastTheDeadline()
  {
    // One byte every 300 ms keeps each read well inside the 1200 ms receive timeout, so only the overall
    // deadline can end it, and the whole handshake takes over 8 s to trickle.
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = 1200 };
    var port = Start(server);

    using var trickler = new TcpClient { NoDelay = true };
    trickler.Connect(IPAddress.Loopback, port);
    var stream = trickler.GetStream();
    var frame = TcpBackend.FrameBytes(HandshakeType, HandshakePayload(RolePlayer, new string('a', 20)));
    var sent = 0;
    var writer = Task.Run(() =>
    {
      try
      {
        foreach (var b in frame)
        {
          stream.Write(new[] { b }, 0, 1);
          Interlocked.Increment(ref sent);
          Thread.Sleep(300);
        }
      }
      catch (Exception)
      {
        // The server dropped the connection mid-trickle, which is what the test waits for.
      }
    });

    WaitFor(() => !TransportRecorder.ServerDisconnected.IsEmpty, "the trickled handshake to be dropped",
      RefusalWaitMs, RecorderState);
    Assert.True(Volatile.Read(ref sent) < frame.Length, "the drop came only after the whole handshake was sent.");

    // Closed with no answer frame.
    stream.ReadTimeout = WaitMs;
    try
    {
      Assert.Equal(0, stream.Read(new byte[1], 0, 1));
    }
    catch (IOException)
    {
      // A reset is a drop too.
    }

    Assert.True(writer.Wait(RefusalWaitMs));
    Assert.Empty(TransportRecorder.ServerAuthorized);
    Assert.Equal(0, server.ServerConnectionCount());
  }

  // A peer that sends one byte at 90% of the handshake timeout and then goes quiet must be dropped at the
  // timeout, not a whole read timeout later. Returns how long the server took to close the socket.
  private static long MillisecondsUntilDropped(int port, byte[] firstSend, byte[] lateSend, int handshakeTimeoutMs)
  {
    using var peer = new TcpClient { NoDelay = true };
    var clock = System.Diagnostics.Stopwatch.StartNew();
    peer.Connect(IPAddress.Loopback, port);
    var stream = peer.GetStream();
    stream.ReadTimeout = handshakeTimeoutMs * 4;
    stream.Write(firstSend, 0, firstSend.Length);
    Thread.Sleep(handshakeTimeoutMs * 9 / 10);
    stream.Write(lateSend, 0, lateSend.Length);

    try
    {
      Assert.Equal(0, stream.Read(new byte[1], 0, 1));
    }
    catch (IOException)
    {
      // A reset is a drop too.
    }

    return clock.ElapsedMilliseconds;
  }

  [Fact]
  public void Handshake_DropsAPeerThatSendsOneLateHeaderByteThenStalls()
  {
    const int handshakeTimeoutMs = 1000;
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = handshakeTimeoutMs };
    var port = Start(server);

    var elapsed = MillisecondsUntilDropped(port, [], [0], handshakeTimeoutMs);

    Assert.InRange(elapsed, handshakeTimeoutMs * 9 / 10, handshakeTimeoutMs * 7 / 4);
    WaitFor(() => !TransportRecorder.ServerDisconnected.IsEmpty, "the stalled handshake to be reported", WaitMs,
      RecorderState);
    Assert.Empty(TransportRecorder.ServerAuthorized);
  }

  [Fact]
  public void Handshake_DropsAPeerThatSendsOneLateBodyByteThenStalls()
  {
    const int handshakeTimeoutMs = 1000;
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = handshakeTimeoutMs };
    var port = Start(server);

    // Declares a 10 byte body right away, then sends the first body byte at 90% of the timeout.
    var header = new byte[4];
    BinaryPrimitives.WriteInt32BigEndian(header, 10);
    var elapsed = MillisecondsUntilDropped(port, header, [HandshakeType], handshakeTimeoutMs);

    Assert.InRange(elapsed, handshakeTimeoutMs * 9 / 10, handshakeTimeoutMs * 7 / 4);
    WaitFor(() => !TransportRecorder.ServerDisconnected.IsEmpty, "the stalled handshake to be reported", WaitMs,
      RecorderState);
    Assert.True(TransportRecorder.LogContains("handshake deadline passed"));
    Assert.False(TransportRecorder.LogContains("no body progress"));
    Assert.Empty(TransportRecorder.ServerAuthorized);
  }

  [Fact]
  public void Handshake_NeverReportsARoleThePeerMadeUp()
  {
    const byte unknownRole = 2;
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = NoHandshakeTimeoutMs };
    var port = Start(server, editMode: true, token: "secret");

    Assert.Equal(ConnectResult.BadHandshake, ConnectRaw(port, role: unknownRole).Answer);
    WaitFor(() => !TransportRecorder.ServerDisconnected.IsEmpty, "the unknown-role peer to be dropped", RefusalWaitMs,
      RecorderState);
    Assert.Single(TransportRecorder.ServerDisconnected);
    Assert.True(TransportRecorder.LogContains("Rejected a connection that failed the handshake."));

    Connect(port, RolePlayer);
    WaitFor(() => Authorized().Length == 1, "the player to be authorized");
    WaitFor(() => server.ServerConnectionCount() == 1, "the player to be listed");

    Assert.Equal(RolePlayer, Authorized().Single().Role);
    Assert.Equal(1, server.ServerConnectionCount());
  }

  [Fact]
  public void Handshake_DropsAPeerThatNeverSendsOneOnceTheTimeoutPasses()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = 100 };
    var port = Start(server);

    // Connects and says nothing. The read times out with an exception, so no refusal is logged.
    var silent = new TcpClient();
    _silent.Add(silent);
    silent.Connect(IPAddress.Loopback, port);

    // Short of the default, so a backend that ignored the field fails this wait, while leaving seconds of
    // room for a stalled runner past the 100 ms it should take.
    WaitFor(() => !TransportRecorder.ServerDisconnected.IsEmpty, "the silent peer to be dropped", 4000, RecorderState);

    Assert.Single(TransportRecorder.ServerDisconnected);
    Assert.Empty(TransportRecorder.ServerAuthorized);
    Assert.False(TransportRecorder.LogContains("Rejected a connection that failed the handshake."));
  }

  [Fact]
  public void ClientMessageArrivesWithItsConnectionId_AndBroadcastReachesEveryClient()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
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

    var broadcast = new byte[] { 9, 8, 7 };
    TransportRecorder.ServerBroadcast(server, 6, broadcast);

    WaitFor(() => TransportRecorder.ClientReceived.Count == 1, "the client to receive the broadcast");
    var clientGot = TransportRecorder.ClientReceived.Single();
    Assert.Equal(6, clientGot.Type);
    Assert.Equal(broadcast, clientGot.Payload);

    Assert.True(TcpBackend.ReadFrame(viewer.Stream, out var rawType, out var rawPayload));
    Assert.Equal(6, rawType);
    Assert.Equal(broadcast, rawPayload);
  }

  [Fact]
  public void SendToMany_ReachesOnlyTheNamedConnection()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the first client to join");
    var viewer = ConnectRaw(port);
    WaitFor(() => server.ServerConnectionCount() == 2, "the second client to join");
    var viewerId = Authorized()[1].ConnId;

    TransportRecorder.ServerSendToMany(server, new[] { viewerId }, 11, new byte[] { 1 });
    TransportRecorder.ServerBroadcast(server, 12, new byte[] { 2 });

    // Frames arrive in order on a stream, so the viewer seeing 11 then 12 proves the named send reached
    // it; the other client seeing only the broadcast proves it was left out of the named one.
    Assert.True(TcpBackend.ReadFrame(viewer.Stream, out var first, out _));
    Assert.True(TcpBackend.ReadFrame(viewer.Stream, out var second, out _));
    Assert.Equal(new byte[] { 11, 12 }, new[] { first, second });

    WaitFor(() => TransportRecorder.ClientReceived.Count >= 1, "the first client to receive the broadcast");
    AssertStays(() => TransportRecorder.ClientReceived.Count, 1, "messages the first client received");
    Assert.Equal(12, TransportRecorder.ClientReceived.Single().Type);
  }

  [Fact]
  public void SendToMany_ReachesEveryNamedLiveConnectionOnceAndSkipsAStaleId()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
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

    // Frames arrive in order on a stream: a named peer sees 11 then a single 12, so a duplicated id sends it
    // nothing extra; the unnamed peer sees only the broadcast.
    Assert.True(TcpBackend.ReadFrame(peers[0].Stream, out var firstA, out _));
    Assert.True(TcpBackend.ReadFrame(peers[0].Stream, out var secondA, out _));
    Assert.Equal(new byte[] { 11, 12 }, new[] { firstA, secondA });

    Assert.True(TcpBackend.ReadFrame(peers[2].Stream, out var firstC, out _));
    Assert.True(TcpBackend.ReadFrame(peers[2].Stream, out var secondC, out _));
    Assert.Equal(new byte[] { 11, 12 }, new[] { firstC, secondC });

    Assert.True(TcpBackend.ReadFrame(peers[1].Stream, out var firstB, out _));
    Assert.Equal(12, firstB);
    Assert.Equal(3, server.ServerConnectionCount());
  }

  [Fact]
  public void EmptyPayloads_TravelInBothDirections()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    var client = Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the client to join");
    var clientId = Authorized()[0].ConnId;

    TransportRecorder.ClientSend(client, 5, Array.Empty<byte>());
    WaitFor(() => TransportRecorder.ServerReceived.Count == 1, "the server to receive the empty message",
      state: RecorderState);
    var received = TransportRecorder.ServerReceived.Single();
    Assert.Equal(clientId, received.ConnId);
    Assert.Equal(5, received.Type);
    Assert.Equal(0, received.Length);

    TransportRecorder.ServerBroadcast(server, 6, Array.Empty<byte>());
    WaitFor(() => TransportRecorder.ClientReceived.Count == 1, "the client to receive the empty broadcast",
      state: RecorderState);
    Assert.Equal(6, TransportRecorder.ClientReceived.Single().Type);
    Assert.Equal(0, TransportRecorder.ClientReceived.Single().Length);
    Assert.Equal(1, server.ServerConnectionCount());
  }

  [Fact]
  public void SendToMany_DeliversASnapshotSizedFrameToOneConnectionOnly()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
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
    var read = Task.Run(() =>
    {
      var ok = TcpBackend.ReadFrame(viewer.Stream, out var frameType, out var framePayload);
      return (ok, frameType, framePayload);
    });

    TransportRecorder.ServerSendToMany(server, new[] { viewerId }, 11, snapshot);

    Assert.True(read.Wait(WaitMs), "the viewer to read the snapshot-sized frame");
    var (ok, type, payload) = read.Result;
    Assert.True(ok);
    Assert.Equal(11, type);
    Assert.Equal(snapshot, payload);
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
    // the stalled peer's sender then blocks in a send before that peer, and only that peer, is dropped. A
    // small server-side send buffer stops platforms that auto-tune it large from absorbing the frames, and
    // the loop is the backstop: a peer that never reads can only be sent so many bytes before a send blocks.
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, SendTimeoutMs = 4000, AcceptedSendBufferBytes = 64 * 1024 };
    var port = Start(server);

    var healthyA = ConnectAndAwait(server, port, 1);
    var healthyB = ConnectAndAwait(server, port, 2);

    // A tiny receive buffer and no reads, so the frames below cannot fit in the kernel's buffers.
    ConnectRaw(port, receiveBufferBytes: 1024);
    WaitFor(() => server.ServerConnectionCount() == 3, "the stalled peer to join");
    var stalledId = Authorized()[2].ConnId;

    const int bigBytes = 4 * 1024 * 1024;
    const int maxBigFrames = 8;
    var bigFrames = 0;
    while (bigFrames < maxBigFrames && !TransportRecorder.ServerDisconnected.Contains(stalledId))
    {
      TransportRecorder.ServerBroadcast(server, 7, new byte[bigBytes]);
      ++bigFrames;
    }

    WaitFor(() => TransportRecorder.ServerDisconnected.Contains(stalledId), "the stalled peer to be dropped",
      DropWaitMs);
    WaitFor(() => TransportRecorder.ClientReceived.Count(m => m.Length == bigBytes) == 2 * bigFrames,
      "both healthy peers to receive every large frame", DropWaitMs);

    TransportRecorder.ServerBroadcast(server, 8, new byte[] { 1, 2, 3 });
    WaitFor(() => TransportRecorder.ClientReceived.Count(m => m.Type == 8) == 2,
      "both healthy peers to receive the next broadcast");

    Assert.DoesNotContain(healthyA, TransportRecorder.ServerDisconnected);
    Assert.DoesNotContain(healthyB, TransportRecorder.ServerDisconnected);
    Assert.Equal(2, server.ServerConnectionCount());
  }

  [Fact]
  public void StalledPeer_NeverBlocksTheBroadcastCaller()
  {
    // A send timeout of a whole minute: a broadcast that waited on the stalled peer would blow the deadline
    // below many times over. Only the stalled peer's own sender thread waits on it.
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, SendTimeoutMs = 60000, AcceptedSendBufferBytes = 64 * 1024 };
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
    WaitFor(() => stalled.Stream.DataAvailable, "the stalled peer to have unread data");

    // The positive proof that the broadcasts did not wait out the timeout: the stalled peer is still
    // connected, because its sender is still inside its first send.
    Assert.DoesNotContain(stalledId, TransportRecorder.ServerDisconnected);
    Assert.DoesNotContain(healthy, TransportRecorder.ServerDisconnected);
    Assert.Equal(2, server.ServerConnectionCount());
  }

  [Fact]
  public void StalledPeer_WhoseQueueOverflows_IsDroppedWithoutWaitingForTheSendTimeout()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, SendTimeoutMs = 60000, MaxQueuedSendBytes = 1024 * 1024, AcceptedSendBufferBytes = 64 * 1024 };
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

    WaitFor(() => TransportRecorder.ServerDisconnected.Contains(stalledId), "the stalled peer to be dropped",
      state: RecorderState);
    Assert.True(TransportRecorder.LogContains("bytes are already waiting to be sent to it"),
      $"Expected the queue cap to drop the stalled peer after {sent} message(s): {RecorderState()}");

    TransportRecorder.ServerBroadcast(server, 8, new byte[] { 1, 2, 3 });
    WaitFor(() => TransportRecorder.ClientReceived.Count(m => m.Type == 8) == 1,
      "the healthy peer to receive the next broadcast");

    Assert.DoesNotContain(healthy, TransportRecorder.ServerDisconnected);
    Assert.Equal(0, TransportRecorder.ClientDisconnects);
    Assert.Equal(1, server.ServerConnectionCount());
  }

  [Fact]
  public void FrameLargerThanOneReadBuffer_ArrivesIntactWhenWrittenInSmallChunks()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, PlayerLimits = InboundLimits.Player(1 << 20, 0) };
    var port = Start(server);
    var peer = ConnectRaw(port);
    WaitFor(() => server.ServerConnectionCount() == 1, "the peer to join");
    var peerId = Authorized()[0].ConnId;

    var payload = new byte[200_000];
    for (var i = 0; i < payload.Length; ++i)
    {
      payload[i] = (byte)(i * 31 % 251);
    }

    var frame = TcpBackend.FrameBytes(0x21, payload);
    const int chunk = 7000;
    for (var offset = 0; offset < frame.Length; offset += chunk)
    {
      peer.Write(frame, offset, Math.Min(chunk, frame.Length - offset));
      Thread.Sleep(1);
    }

    WaitFor(() => TransportRecorder.ServerReceived.Count == 1, "the whole frame to arrive");

    var received = TransportRecorder.ServerReceived.Single();
    Assert.Equal(peerId, received.ConnId);
    Assert.Equal(0x21, received.Type);
    Assert.Equal(payload, received.Payload);
  }

  [Fact]
  public void FrameThatStopsPartwayThroughItsBody_DropsOnlyThatConnection()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, BodyReadTimeoutMs = 300, PlayerLimits = InboundLimits.Player(1 << 20, 0) };
    var port = Start(server);

    var healthy = Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the healthy client to join");
    var healthyId = Authorized()[0].ConnId;
    var stalled = ConnectRaw(port);
    WaitFor(() => server.ServerConnectionCount() == 2, "the stalling peer to join");
    var stalledId = Authorized()[1].ConnId;

    // Declares a 100000 byte body, then sends ten bytes of it and goes quiet.
    var header = new byte[4 + 1 + 10];
    BinaryPrimitives.WriteInt32BigEndian(header, 100_000);
    header[4] = 3;
    stalled.Write(header);

    WaitFor(() => TransportRecorder.ServerDisconnected.Contains(stalledId), "the stalled frame's connection to drop");
    Assert.True(TransportRecorder.LogContains("no body progress for 300 ms"));

    var message = new byte[] { 4, 5 };
    TransportRecorder.ClientSend(healthy, 4, message);
    WaitFor(() => TransportRecorder.ServerReceived.Count == 1, "the healthy client's message");

    var received = TransportRecorder.ServerReceived.Single();
    Assert.Equal(healthyId, received.ConnId);
    Assert.Equal(message, received.Payload);
    Assert.DoesNotContain(healthyId, TransportRecorder.ServerDisconnected);
    Assert.Equal(1, server.ServerConnectionCount());
  }

  [Fact]
  public void ClientConnect_FailsWhereNothingListens_AndRecoversAgainstARealServer()
  {
    var client = new TcpBackend();
    _clients.Add(client);

    // Bound but never listening, so the port stays unused for the whole attempt. A slow refusal logs the
    // timeout instead of the failure.
    using (var holder = new Socket(AddressFamily.InterNetwork, SocketType.Stream, ProtocolType.Tcp))
    {
      holder.Bind(new IPEndPoint(IPAddress.Loopback, 0));
      var heldPort = ((IPEndPoint)holder.LocalEndPoint!).Port;

      var failure = (ConnectResult)client.ClientConnect("127.0.0.1", heldPort, RolePlayer, "");
      Assert.Contains(failure, new[] { ConnectResult.Refused, ConnectResult.TimedOut });
      Assert.True(TransportRecorder.LogContains("Client failed to connect") ||
                  TransportRecorder.LogContains("timed out"), RecorderState());
    }

    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);
    Assert.Equal(1, client.ClientConnect("127.0.0.1", port, RolePlayer, ""));
    WaitFor(() => server.ServerConnectionCount() == 1, "the retried connection to join");
  }

  [Fact]
  public void ClientConnect_TimesOutOnAListenerThatNeverAnswersTheHandshake()
  {
    // The connect completes at the TCP level, so only the wait for the server's answer can end the attempt.
    var silent = new TcpListener(IPAddress.Loopback, 0);
    silent.Start();
    try
    {
      var port = ((IPEndPoint)silent.LocalEndpoint).Port;
      var client = new TcpBackend { ConnectTimeoutMs = 500 };
      _clients.Add(client);

      Assert.Equal((byte)ConnectResult.TimedOut, client.ClientConnect("127.0.0.1", port, RolePlayer, ""));

      // A failed connect is its result alone, never also a lost connection.
      AssertStays(() => TransportRecorder.ClientDisconnects, 0, "client disconnect callbacks");
    }
    finally
    {
      silent.Stop();
    }
  }

  [Fact]
  public void ServerStop_ClosesConnectedClientsAndDeliversNothingAfterItReturns()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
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
    var late = new TcpBackend();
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
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, ServerConnectionExiting = holdExit };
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
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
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
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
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

  // Two players, the second of which does `flood`: only that one must be dropped, and the first still sends
  // and receives.
  private void AssertOnlyTheFlooderIsDropped(TcpBackend server, int port, Action<TcpBackend> flood, string reason)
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
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, PlayerLimits = new InboundLimits(64 * 1024, 1, 4096) };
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
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, PlayerLimits = new InboundLimits(64 * 1024, 1, 4096) };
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
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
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
  public void AHeaderDeclaringAnOversizedFrame_IsRefusedWithoutWaitingForItsBody()
  {
    // A server that waited for the body would keep this connection past every wait here.
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, BodyReadTimeoutMs = 60000 };
    var port = Start(server);
    var peer = ConnectRaw(port);
    WaitFor(() => server.ServerConnectionCount() == 1, "the peer to join");
    var peerId = Authorized()[0].ConnId;

    var header = new byte[4];
    BinaryPrimitives.WriteInt32BigEndian(header, 1_000_000);
    peer.Write(header);

    WaitFor(() => TransportRecorder.ServerDisconnected.Contains(peerId), "the peer to be dropped", RefusalWaitMs,
      RecorderState);
    Assert.True(TransportRecorder.LogContains("Refused a 1000000 byte frame; the limit here is 65536."),
      RecorderState());
  }

  [Fact]
  public void APlayerMessageOverTheDefaultCeiling_DropsThatPlayerAlone()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);

    AssertOnlyTheFlooderIsDropped(server, port,
      flooder => TransportRecorder.ClientSend(flooder, 40, new byte[64 * 1024]), "the limit here is 65536");

    Assert.DoesNotContain(TransportRecorder.ServerReceived, m => m.Type == 40);
  }

  [Fact]
  public void APlayerWhoseMessageCannotBeQueued_IsDroppedAlone()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
    var port = Start(server);
    TransportRecorder.RefuseType(40);

    AssertOnlyTheFlooderIsDropped(server, port,
      flooder => TransportRecorder.ClientSend(flooder, 40, new byte[] { 1 }), "reached the queue limit");
  }

  [Fact]
  public void AnEditorOnAnEditServer_CanSendAMegabyteMessage()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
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
    var first = new TcpBackend { BindAddress = IPAddress.Loopback };
    var heldPort = Start(first);
    var second = new TcpBackend { BindAddress = IPAddress.Loopback };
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

    var loopback = new TcpBackend { BindAddress = IPAddress.Loopback };
    var heldPort = Start(loopback);
    // Refused at the bind, so it never listens on every interface.
    var wildcard = new TcpBackend { BindAddress = IPAddress.Any };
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
    var loopback = new TcpBackend { BindAddress = IPAddress.Loopback };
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
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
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
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
    _servers.Add(server);

    var port = server.ServerStart(0, false, "");
    Assert.True(port > 0);
    Assert.True(TransportRecorder.LogContains($"TCP server listening on port {port} "));

    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the client to join the OS-picked port");

    Assert.Equal(port, server.ServerStart(0, false, ""));
  }

  [Fact]
  public void Handshake_AWrongVersionIsToldSo()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, HandshakeTimeoutMs = NoHandshakeTimeoutMs };
    var port = Start(server);

    Assert.Equal(ConnectResult.WrongVersion, Attempt(port, version: TransportBackend.ProtocolVersion + 1));
    Assert.Empty(Authorized());
    Assert.Equal(ConnectResult.Accepted, Attempt(port));
  }

  [Fact]
  public void Handshake_AcceptedIsTheFirstFrameEvenWhileTheServerBroadcasts()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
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
        // RawPeer asserts its first frame is the answer.
        var peer = ConnectRaw(port);
        Assert.Equal(ConnectResult.Accepted, peer.Answer);
        Assert.True(TcpBackend.ReadFrame(peer.Stream, out var type, out _));
        Assert.Equal(12, type);
      }
    }
    finally
    {
      stop.Cancel();
      broadcasts.Wait(WaitMs);
    }
  }

  [Fact]
  public void Caps_AFullServerSaysSoAndAdmitsOnceAConnectionLeaves()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, MaxConnections = 2 };
    var port = Start(server);

    var first = Connect(port, RolePlayer);
    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 2, "both clients to join");

    Assert.Equal(ConnectResult.ServerFull, Attempt(port));
    Assert.Equal(2, server.ServerConnectionCount());

    RunWithDeadline(first.ClientDisconnect, "ClientDisconnect");
    WaitFor(() => TransportRecorder.ServerDisconnected.Count == 1, "the server to release the slot");

    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 2, "the next client to take the slot");
  }

  [Fact]
  public void Caps_OneAddressIsHeldToItsOwnLimit()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, MaxConnectionsPerAddress = 1 };
    var port = Start(server);

    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the first client to join");

    Assert.Equal(ConnectResult.TooManyFromAddress, Attempt(port));
    Assert.Equal(1, server.ServerConnectionCount());
  }

  [Fact]
  public void Caps_AConnectionStillInItsHandshakeHoldsASlot()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, MaxConnections = 1, HandshakeTimeoutMs = NoHandshakeTimeoutMs };
    var port = Start(server);
    var silent = new TcpClient();
    _silent.Add(silent);
    silent.Connect(IPAddress.Loopback, port);

    Assert.Equal(ConnectResult.ServerFull, Attempt(port));
  }

  [Fact]
  public void Caps_RefusalsPastTheThreadBoundAreClosedUnansweredAndStopEndsTheRest()
  {
    var listener = new TcpListener(IPAddress.Loopback, 0);
    listener.Start();
    using var peer = new TcpClient();
    peer.Connect((IPEndPoint)listener.LocalEndpoint);
    using var held = listener.AcceptTcpClient();
    listener.Stop();
    using var extra = new TcpClient(AddressFamily.InterNetwork);
    using var late = new TcpClient(AddressFamily.InterNetwork);
    using var started = new ManualResetEventSlim();
    var refusals = new Refusals(1);
    var answered = 0;
    var ended = false;

    // The peer sends nothing, so only closing the socket ends this read.
    refusals.Run(held, client =>
    {
      Interlocked.Increment(ref answered);
      var stream = client.GetStream();
      started.Set();
      try
      {
        stream.ReadByte();
      }
      finally
      {
        ended = true;
      }
    });
    Assert.True(started.Wait(WaitMs), "the refusal thread did not start.");

    refusals.Run(extra, _ => Interlocked.Increment(ref answered));
    Assert.Null(extra.Client);

    RunWithDeadline(refusals.Stop, "Refusals.Stop");
    Assert.True(ended, "Stop returned with a refusal still running.");

    refusals.Run(late, _ => Interlocked.Increment(ref answered));
    Assert.Null(late.Client);
    Assert.Equal(1, answered);
  }

  [Fact]
  public void ServerStop_EndsRefusing()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
    Start(server);
    RunWithDeadline(server.ServerStop, "ServerStop");

    using var late = new TcpClient(AddressFamily.InterNetwork);
    server.Refusing.Run(late, _ => { });
    Assert.Null(late.Client);
  }

  [Fact]
  public void Caps_RejectionWarningsAreLimitedPerWindowAndTheRestCounted()
  {
    static int Rejected() => TransportRecorder.Logs.Count(line => line.StartsWith("Rejected", StringComparison.Ordinal));

    long now = 10_000;
    var log = new RateLimitedLog(3, 1000, () => now);

    for (var i = 0; i < 12; ++i)
    {
      log.Warn("Rejected one.");
    }

    now += 999;
    log.Flush();
    Assert.Equal(3, Rejected());

    now += 1;
    log.Flush();
    Assert.True(TransportRecorder.LogContains("Rejected 9 more connections without logging each one."));

    log.Warn("Rejected one.");
    Assert.Equal(5, Rejected());
  }

  [Fact]
  public void Caps_AHandshakeThatTimesOutReleasesItsSlot()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, MaxConnections = 1, HandshakeTimeoutMs = 200 };
    var port = Start(server);
    var silent = new TcpClient();
    _silent.Add(silent);
    silent.Connect(IPAddress.Loopback, port);

    WaitFor(() => TransportRecorder.ServerDisconnected.Count == 1, "the silent peer to be dropped", RefusalWaitMs,
      RecorderState);

    // The real client gets the default room for its handshake, however slow the machine.
    server.HandshakeTimeoutMs = NoHandshakeTimeoutMs;
    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the next client to take the slot", state: RecorderState);
  }

  [Fact]
  public void Caps_ARefusedTokenReleasesItsSlot()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, MaxConnections = 1, HandshakeTimeoutMs = NoHandshakeTimeoutMs };
    var port = Start(server, editMode: true, token: "secret");

    Assert.Equal(ConnectResult.WrongToken, Attempt(port, RoleEditor, "wrong"));
    WaitFor(() => TransportRecorder.ServerDisconnected.Count == 1, "the refused editor to be dropped", RefusalWaitMs,
      RecorderState);

    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the next client to take the slot", state: RecorderState);
  }

  [Fact]
  public void Caps_ADisconnectReleasesItsSlot()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback, MaxConnections = 1 };
    var port = Start(server);

    var first = Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the first client to join");
    RunWithDeadline(first.ClientDisconnect, "ClientDisconnect");
    WaitFor(() => TransportRecorder.ServerDisconnected.Count == 1, "the server to release the slot",
      state: RecorderState);

    Connect(port, RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the next client to take the slot", state: RecorderState);
  }

  [Fact]
  public void ServerStart_OnALoopbackAddress_ListensThereOnly()
  {
    var server = new TcpBackend { BindAddress = IPAddress.Loopback };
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
    var server = new TcpBackend { BindAddress = IPAddress.Parse("192.0.2.1") };
    _servers.Add(server);

    var error = Assert.Throws<SocketException>(() => server.ServerStart(0, false, ""));
    Assert.Equal(SocketError.AddressNotAvailable, error.SocketErrorCode);
    Assert.Null(server.ListenerEndpoint);

    server.BindAddress = IPAddress.Loopback;
    Connect(server.ServerStart(0, false, ""), RolePlayer);
    WaitFor(() => server.ServerConnectionCount() == 1, "the restarted backend to accept a client");
  }
}
