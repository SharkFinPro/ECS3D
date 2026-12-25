using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Net.WebSockets;
using System.Threading;
using System.Threading.Tasks;
using ECS3DNetTransport;
using Xunit;

namespace ECS3DManagedTests;

// The client's queued sends, for both backends over loopback: what happens while the server is not reading
// and when the client leaves.
[Collection("Transport")]
public sealed class ClientSendLoopbackTests : IDisposable
{
  private const byte RoleEditor = 1;
  private const byte HandshakeType = 0xFF;
  private const byte ConnectAnswerType = 0xFE;
  private const byte InputType = 30;
  private const byte EditType = 31;
  private const int MiB = 1 << 20;
  private const int WaitMs = 10000;

  private readonly List<TransportBackend> _clients = new();
  private readonly List<TransportBackend> _servers = new();
  private readonly List<StalledServer> _stalled = new();

  public ClientSendLoopbackTests()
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

    foreach (var stalled in _stalled)
    {
      stalled.Dispose();
    }

    foreach (var server in _servers)
    {
      try { server.ServerStop(); } catch { /* best effort */ }
    }

    TransportRecorder.Unregister();
  }

  // Accepts and answers one client, and reads nothing from it until the test asks.
  private sealed class StalledServer : IDisposable
  {
    private readonly TcpListener _listener = new(IPAddress.Loopback, 0);
    private readonly Task<TcpClient> _accepted;
    private readonly bool _webSocket;
    private WebSocket? _socket;

    public StalledServer(bool webSocket)
    {
      _webSocket = webSocket;
      // Inherited by the accepted socket, so little of what the client sends is absorbed unread.
      _listener.Server.ReceiveBufferSize = 64 * 1024;
      _listener.Start();
      Port = ((IPEndPoint)_listener.LocalEndpoint).Port;
      _accepted = Task.Run(Accept);
    }

    public int Port { get; }

    private TcpClient Accept()
    {
      var tcp = _listener.AcceptTcpClient();
      if (_webSocket)
      {
        Assert.True(WebSocketBackend.PerformServerHandshake(tcp.GetStream()));
      }

      SendTo(tcp.GetStream(), ConnectAnswerType, new[] { (byte)ConnectResult.Accepted });

      return tcp;
    }

    private NetworkStream Stream()
    {
      Assert.True(_accepted.Wait(WaitMs), "The client was never accepted.");
      return _accepted.Result.GetStream();
    }

    private WebSocket Upgraded(NetworkStream stream)
    {
      return _socket ??= WebSocket.CreateFromStream(stream, isServer: true, subProtocol: null,
        keepAliveInterval: TimeSpan.Zero);
    }

    public (byte Type, byte[] Payload) Read()
    {
      var message = ReadNext();
      Assert.True(message.HasValue, "The stream ended early.");
      return message.Value;
    }

    // Null once the client has ended its side cleanly; a reset fails the test.
    public (byte Type, byte[] Payload)? ReadNext()
    {
      var stream = Stream();

      if (!_webSocket)
      {
        stream.ReadTimeout = WaitMs;
        return TcpBackend.ReadFrame(stream, out var type, out var payload) ? (type, payload) : null;
      }

      var socket = Upgraded(stream);
      using var timeout = new CancellationTokenSource(WaitMs);
      var message = WebSocketBackend.ReceiveMessage(socket, timeout.Token);
      if (message is null)
      {
        Assert.Equal(WebSocketState.CloseReceived, socket.State);
        return null;
      }

      return (message[0], message[1..]);
    }

    public void Send(byte type, byte[] payload)
    {
      SendTo(Stream(), type, payload);
    }

    private void SendTo(NetworkStream stream, byte type, byte[] payload)
    {
      if (!_webSocket)
      {
        var frame = TcpBackend.FrameBytes(type, payload);
        stream.Write(frame, 0, frame.Length);
        return;
      }

      var message = new byte[1 + payload.Length];
      message[0] = type;
      payload.CopyTo(message, 1);

      using var timeout = new CancellationTokenSource(WaitMs);
      Upgraded(stream)
        .SendAsync(new ArraySegment<byte>(message), WebSocketMessageType.Binary, endOfMessage: true, timeout.Token)
        .GetAwaiter().GetResult();
    }

    public void KeepSending(CancellationToken stop)
    {
      var payload = new byte[1024];
      try
      {
        while (!stop.IsCancellationRequested)
        {
          Send(EditType, payload);
          Thread.Sleep(1);
        }
      }
      catch (Exception)
      {
        // The client is gone; the reading side reports how the connection ended.
      }
    }

    public void Drop()
    {
      Assert.True(_accepted.Wait(WaitMs), "The client was never accepted.");
      _accepted.Result.Close();
    }

    public void Dispose()
    {
      _listener.Stop();
      if (_accepted.IsCompletedSuccessfully)
      {
        _accepted.Result.Close();
      }

      _socket?.Dispose();
    }
  }

  private static TransportBackend Create(bool webSocket)
  {
    return webSocket ? new WebSocketBackend() : new TcpBackend();
  }

  private TransportBackend Connect(bool webSocket, int port, Action? receiveStarting = null)
  {
    var client = Create(webSocket);
    client.ClientReceiveStarting = receiveStarting;
    _clients.Add(client);
    Assert.Equal(1, client.ClientConnect("127.0.0.1", port, RoleEditor, ""));
    return client;
  }

  private StalledServer Stall(bool webSocket)
  {
    var server = new StalledServer(webSocket);
    _stalled.Add(server);
    return server;
  }

  private int StartServer(bool webSocket)
  {
    var server = Create(webSocket);
    server.BindAddress = IPAddress.Loopback;
    _servers.Add(server);
    // An edit server, as only its editors may send messages this large.
    return server.ServerStart(0, true, "");
  }

  private static byte[] Big(int index)
  {
    var payload = new byte[MiB];
    BinaryPrimitives.WriteInt32LittleEndian(payload, index);
    return payload;
  }

  private static void RunWithDeadline(Action action, string what)
  {
    AwaitDone(Task.Run(action), what);
  }

  private static void AwaitDone(Task task, string what)
  {
    Assert.True(task.Wait(WaitMs), $"{what} did not return.");
    task.GetAwaiter().GetResult();
  }

  private static string[] LossWarnings()
  {
    return TransportRecorder.Logs.Where(line => line.Contains("lost", StringComparison.Ordinal)).ToArray();
  }

  private static void SendBig(TransportBackend client, int count)
  {
    for (var i = 0; i < count; ++i)
    {
      TransportRecorder.ClientSend(client, EditType, Big(i));
    }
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

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void UnreadServer_BlocksNoSend_AndOnlyOldInputIsDropped(bool webSocket)
  {
    const int bigMessages = 64;
    const int inputs = 100;
    var server = Stall(webSocket);
    var client = Connect(webSocket, server.Port);
    client.ClientFlushTimeoutMs = 100;

    // The inputs sit behind far more than the socket buffers hold, so none is sent before all are queued.
    RunWithDeadline(() =>
    {
      for (var i = 0; i < bigMessages; ++i)
      {
        TransportRecorder.ClientSend(client, EditType, Big(i));
      }

      for (var i = 0; i < inputs; ++i)
      {
        TransportRecorder.ClientSendDroppable(client, InputType, new[] { (byte)i });
      }

      TransportRecorder.ClientSend(client, EditType, new byte[] { bigMessages });
    }, "Sending to a server that does not read");

    Assert.Equal(HandshakeType, server.Read().Type);
    for (var i = 0; i < bigMessages; ++i)
    {
      var (type, payload) = server.Read();
      Assert.Equal(EditType, type);
      Assert.Equal(MiB, payload.Length);
      Assert.Equal(i, BinaryPrimitives.ReadInt32LittleEndian(payload));
    }

    foreach (var i in Enumerable.Range(inputs - SendQueue.MaxQueuedDroppable, SendQueue.MaxQueuedDroppable))
    {
      var (type, payload) = server.Read();
      Assert.Equal(InputType, type);
      Assert.Equal(new[] { (byte)i }, payload);
    }

    var last = server.Read();
    Assert.Equal(EditType, last.Type);
    Assert.Equal(new byte[] { bigMessages }, last.Payload);
    Assert.Equal(0, TransportRecorder.ClientDisconnects);
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void MessagesSentRightBeforeDisconnect_Arrive(bool webSocket)
  {
    const int messages = 16;
    var client = Connect(webSocket, StartServer(webSocket));
    // Generous, so a loaded machine still drains it all.
    client.ClientFlushTimeoutMs = WaitMs;

    SendBig(client, messages);

    RunWithDeadline(client.ClientDisconnect, "ClientDisconnect");

    WaitFor(() => TransportRecorder.ServerReceived.Count == messages, "every message to arrive");
    Assert.Empty(LossWarnings());
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void DisconnectWhileTheServerKeepsSending_DeliversEverything_AndReceivesNothingMore(bool webSocket)
  {
    const int messages = 16;
    var server = Stall(webSocket);
    var client = Connect(webSocket, server.Port);
    client.ClientFlushTimeoutMs = 2 * WaitMs;
    using var began = new ManualResetEventSlim();
    client.ClientFlushStarted = began.Set;

    server.Send(InputType, new byte[] { 1 });
    WaitFor(() => TransportRecorder.ClientReceived.Count == 1, "delivery before the disconnect");

    SendBig(client, messages);
    var disconnect = Task.Run(client.ClientDisconnect);
    Assert.True(began.Wait(WaitMs), "The flush never started.");

    // Some arrive while the client is certainly still flushing, then more for as long as it takes.
    for (var i = 0; i < 32; ++i)
    {
      server.Send(EditType, new byte[1024]);
    }

    using var stop = new CancellationTokenSource();
    var sending = Task.Run(() => server.KeepSending(stop.Token));

    Assert.Equal(HandshakeType, server.Read().Type);
    for (var i = 0; i < messages; ++i)
    {
      var (type, payload) = server.Read();
      Assert.Equal(EditType, type);
      Assert.Equal(MiB, payload.Length);
      Assert.Equal(i, BinaryPrimitives.ReadInt32LittleEndian(payload));
    }

    Assert.Null(server.ReadNext());

    stop.Cancel();
    AwaitDone(sending, "The server's sending");
    server.Drop();
    AwaitDone(disconnect, "ClientDisconnect");

    Assert.Single(TransportRecorder.ClientReceived);
    Assert.Empty(LossWarnings());
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void ConnectionFailingDuringTheFlush_WarnsOnce(bool webSocket)
  {
    var server = Stall(webSocket);
    var client = Connect(webSocket, server.Port);
    client.ClientFlushTimeoutMs = 2 * WaitMs;
    using var began = new ManualResetEventSlim();
    client.ClientFlushStarted = began.Set;
    SendBig(client, 16);

    var disconnect = Task.Run(client.ClientDisconnect);
    Assert.True(began.Wait(WaitMs), "The flush never started.");
    server.Drop();
    AwaitDone(disconnect, "ClientDisconnect");

    Assert.Contains("failed while disconnecting", Assert.Single(LossWarnings()));
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void ServerThatNeverCloses_WarnsOnce(bool webSocket)
  {
    var client = Connect(webSocket, Stall(webSocket).Port);
    client.ClientFlushTimeoutMs = 500;
    TransportRecorder.ClientSend(client, EditType, new byte[] { 1 });

    RunWithDeadline(client.ClientDisconnect, "ClientDisconnect");

    Assert.Contains("did not close the connection", Assert.Single(LossWarnings()));
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void DisconnectBeforeTheFirstRead_StillWaitsForTheServerToClose(bool webSocket)
  {
    using var release = new ManualResetEventSlim();
    var server = Stall(webSocket);
    var client = Connect(webSocket, server.Port, () => release.Wait(WaitMs));
    client.ClientFlushTimeoutMs = 2000;
    TransportRecorder.ClientSend(client, EditType, new byte[] { 1 });

    var disconnect = Task.Run(client.ClientDisconnect);
    Assert.Equal(HandshakeType, server.Read().Type);
    Assert.Equal(EditType, server.Read().Type);
    Assert.Null(server.ReadNext());
    release.Set();
    AwaitDone(disconnect, "ClientDisconnect");

    Assert.Contains("did not close the connection", Assert.Single(LossWarnings()));
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void LeavingOnlyDroppableMessagesBehind_DoesNotWarn(bool webSocket)
  {
    var client = Connect(webSocket, Stall(webSocket).Port);
    client.ClientFlushTimeoutMs = 300;
    for (var i = 0; i <= SendQueue.MaxQueuedDroppable; ++i)
    {
      TransportRecorder.ClientSendDroppable(client, InputType, Big(i));
    }

    RunWithDeadline(client.ClientDisconnect, "ClientDisconnect");

    Assert.Empty(LossWarnings());

    // The same stall with messages that must arrive does warn.
    Assert.Equal(1, client.ClientConnect("127.0.0.1", Stall(webSocket).Port, RoleEditor, ""));
    SendBig(client, 16);
    RunWithDeadline(client.ClientDisconnect, "The second ClientDisconnect");

    Assert.Single(LossWarnings());
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void DisconnectFromAnUnreadServer_ReturnsWithinTheFlushBound_AndAReconnectWorks(bool webSocket)
  {
    var server = Stall(webSocket);
    var client = Connect(webSocket, server.Port);
    client.ClientFlushTimeoutMs = 300;
    RunWithDeadline(() => SendBig(client, 16), "Sending to a server that does not read");

    var clock = Stopwatch.StartNew();
    RunWithDeadline(client.ClientDisconnect, "ClientDisconnect");

    // Short of the thread join timeout, which a sender left blocked on the socket would run into.
    Assert.InRange(clock.ElapsedMilliseconds, 0, 2500);
    Assert.True(TransportRecorder.LogContains("did not take the queued messages"));
    Assert.False(TransportRecorder.LogContains("Timed out after"));

    Assert.Equal(1, client.ClientConnect("127.0.0.1", StartServer(webSocket), RoleEditor, ""));
    TransportRecorder.ClientSend(client, EditType, new byte[] { 7 });
    WaitFor(() => TransportRecorder.ServerReceived.Any(m => m.Payload is [7]), "the reconnected client's message");
  }

  [Theory]
  [InlineData(false)]
  [InlineData(true)]
  public void BacklogPastTheCap_ClosesTheConnectionAndReportsItLost(bool webSocket)
  {
    var server = Stall(webSocket);
    var client = Create(webSocket);
    _clients.Add(client);
    // Before connecting, as the connection's queue takes the cap when it is made.
    client.MaxQueuedClientBytes = 4 * MiB;
    Assert.Equal(1, client.ClientConnect("127.0.0.1", server.Port, RoleEditor, ""));

    RunWithDeadline(() =>
    {
      for (var i = 0; i < 64 && !TransportRecorder.LogContains("Closing the connection"); ++i)
      {
        TransportRecorder.ClientSend(client, EditType, Big(i));
      }
    }, "Sending past the cap");

    Assert.True(TransportRecorder.LogContains($"{4 * MiB} bytes are already waiting to be sent to the server"));
    WaitFor(() => TransportRecorder.ClientDisconnects == 1, "the lost connection to be reported");
  }
}
