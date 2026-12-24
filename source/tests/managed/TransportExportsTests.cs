using System;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Threading;
using ECS3DNetTransport;
using Xunit;

namespace ECS3DManagedTests;

// Calls Transport's [UnmanagedCallersOnly] exports through function pointers, the way the native side does,
// against the process-wide backend. The test owns both its server and client halves, which is why it shares
// the serialized "Transport" collection with the other tests that touch those statics.
[Collection("Transport")]
public sealed unsafe class TransportExportsTests : IDisposable
{
  private const int WaitMs = 5000;

  public TransportExportsTests()
  {
    TransportRecorder.Register();
    TransportRecorder.Reset();
  }

  public void Dispose()
  {
    try
    {
      delegate* unmanaged<void> clientDisconnect = &Transport.clientDisconnect;
      clientDisconnect();
    }
    catch
    {
      // best effort
    }

    try
    {
      delegate* unmanaged<void> serverStop = &Transport.serverStop;
      serverStop();
    }
    catch
    {
      // best effort
    }

    TransportRecorder.Unregister();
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

  private static int ConnectionCount()
  {
    delegate* unmanaged<int> serverConnectionCount = &Transport.serverConnectionCount;
    return serverConnectionCount();
  }

  private static int StartEditServer(string serverTokenText)
  {
    delegate* unmanaged<int, byte, IntPtr, IntPtr, int> serverStart = &Transport.serverStart;

    var serverToken = Marshal.StringToCoTaskMemUTF8(serverTokenText);
    var address = Marshal.StringToCoTaskMemUTF8("127.0.0.1");
    try
    {
      var port = serverStart(0, 1, serverToken, address);
      Assert.True(port > 0, $"serverStart reported {port}.");
      return port;
    }
    finally
    {
      Marshal.FreeCoTaskMem(serverToken);
      Marshal.FreeCoTaskMem(address);
    }
  }

  private static byte ConnectClient(int port, byte role, string tokenText)
  {
    delegate* unmanaged<IntPtr, int, byte, IntPtr, byte> clientConnect = &Transport.clientConnect;

    var clientToken = Marshal.StringToCoTaskMemUTF8(tokenText);
    var host = Marshal.StringToCoTaskMemUTF8("127.0.0.1");
    try
    {
      return clientConnect(host, port, role, clientToken);
    }
    finally
    {
      Marshal.FreeCoTaskMem(clientToken);
      Marshal.FreeCoTaskMem(host);
    }
  }

  private static void ClientSendMessage(byte type, byte[] payload)
  {
    delegate* unmanaged<byte, IntPtr, int, byte, void> clientSend = &Transport.clientSend;
    fixed (byte* data = payload)
    {
      clientSend(type, (IntPtr)data, payload.Length, 0);
    }
  }

  private static void ServerBroadcastMessage(byte type, byte[] payload)
  {
    delegate* unmanaged<byte, IntPtr, int, void> serverBroadcast = &Transport.serverBroadcast;
    fixed (byte* data = payload)
    {
      serverBroadcast(type, (IntPtr)data, payload.Length);
    }
  }

  private static void ServerSendToConnection(int connId, byte type, byte[] payload)
  {
    delegate* unmanaged<IntPtr, int, byte, IntPtr, int, void> serverSendToMany = &Transport.serverSendToMany;
    var ids = new[] { connId };
    fixed (int* idData = ids)
    fixed (byte* data = payload)
    {
      serverSendToMany((IntPtr)idData, ids.Length, type, (IntPtr)data, payload.Length);
    }
  }

  [Fact]
  public void ServerStart_ReportsTheBoundPortAndNamesWhyItFailedWithoutThrowing()
  {
    delegate* unmanaged<int, byte, IntPtr, IntPtr, int> serverStart = &Transport.serverStart;
    delegate* unmanaged<void> serverStop = &Transport.serverStop;
    delegate* unmanaged<IntPtr, int, byte, IntPtr, byte> clientConnect = &Transport.clientConnect;

    var holder = new TcpListener(IPAddress.Loopback, 0);
    holder.Start();
    var heldPort = ((IPEndPoint)holder.LocalEndpoint).Port;

    var token = Marshal.StringToCoTaskMemUTF8("");
    var host = Marshal.StringToCoTaskMemUTF8("127.0.0.1");
    var junk = Marshal.StringToCoTaskMemUTF8("not-an-address");
    var elsewhere = Marshal.StringToCoTaskMemUTF8("192.0.2.1");
    try
    {
      Assert.Equal(-1, serverStart(heldPort, 0, token, host));
      Assert.Equal(-2, serverStart(65536, 0, token, host));
      Assert.Equal(-2, serverStart(-5, 0, token, host));
      Assert.Equal(-4, serverStart(0, 0, token, junk));
      Assert.Equal(-4, serverStart(0, 0, token, elsewhere));

      var bound = serverStart(0, 0, token, host);
      Assert.True(bound > 0);
      Assert.NotEqual(heldPort, bound);
      Assert.Equal(1, clientConnect(host, bound, 0, token));
      WaitFor(() => ConnectionCount() == 1, "a client to join the port the export reported");
    }
    finally
    {
      serverStop();
      holder.Stop();
      Marshal.FreeCoTaskMem(token);
      Marshal.FreeCoTaskMem(host);
      Marshal.FreeCoTaskMem(junk);
      Marshal.FreeCoTaskMem(elsewhere);
    }
  }

  [Fact]
  public void ServerStart_ReportsAddressInUseWhileAnExclusiveWildcardListenerHoldsThePort()
  {
    // Only Windows lets a bound socket that is not listening hold the port against the server.
    if (!OperatingSystem.IsWindows())
    {
      return;
    }

    delegate* unmanaged<int, byte, IntPtr, IntPtr, int> serverStart = &Transport.serverStart;

    // Read once: the property sets the option again, which a bound socket refuses.
    var wildcard = TransportBackend.CreateListener(IPAddress.Any, 0).Server;
    var token = Marshal.StringToCoTaskMemUTF8("");
    var host = Marshal.StringToCoTaskMemUTF8("127.0.0.1");
    try
    {
      wildcard.Bind(new IPEndPoint(IPAddress.Any, 0));
      var heldPort = ((IPEndPoint)wildcard.LocalEndPoint!).Port;

      Assert.Equal(-1, serverStart(heldPort, 0, token, host));
    }
    finally
    {
      wildcard.Dispose();
      Marshal.FreeCoTaskMem(token);
      Marshal.FreeCoTaskMem(host);
    }
  }

  [Theory]
  [InlineData(null, "0.0.0.0")]
  [InlineData("", "0.0.0.0")]
  [InlineData("127.0.0.1", "127.0.0.1")]
  [InlineData("::1", "::1")]
  public void TryParseBindAddress_AcceptsLiteralsAndTreatsNothingAsEveryInterface(string? text, string expected)
  {
    Assert.True(Transport.TryParseBindAddress(text, out var address));
    Assert.Equal(IPAddress.Parse(expected), address);
  }

  [Theory]
  [InlineData("0")]
  [InlineData("127.1")]
  [InlineData("192.168.1")]
  [InlineData("0x7f.0.0.1")]
  public void TryParseBindAddress_RejectsIpv4Shorthand(string text)
  {
    Assert.True(Transport.TryParseBindAddress("203.0.113.1", out _));
    Assert.False(Transport.TryParseBindAddress(text, out _));
  }

  [Fact]
  public void TryParseBindAddress_RejectsHostNames()
  {
    Assert.False(Transport.TryParseBindAddress("localhost", out _));
  }

  [Fact]
  public void Exports_RouteAServerAndAClientThroughTheSelectedBackend()
  {
    delegate* unmanaged<void> serverStop = &Transport.serverStop;
    delegate* unmanaged<void> clientDisconnect = &Transport.clientDisconnect;

    var port = StartEditServer("secret");
    Assert.Equal(1, ConnectClient(port, 0, ""));

    WaitFor(() => ConnectionCount() == 1, "the client to be listed");
    WaitFor(() => TransportRecorder.ServerAuthorized.Count == 1, "the client to be authorized");
    var (connId, role) = TransportRecorder.ServerAuthorized.Single();
    Assert.Equal(0, role);

    var message = new byte[] { 1, 2, 3 };
    ClientSendMessage(5, message);

    WaitFor(() => TransportRecorder.ServerReceived.Count == 1, "the server to receive the client's message");
    var received = TransportRecorder.ServerReceived.Single();
    Assert.Equal(connId, received.ConnId);
    Assert.Equal(5, received.Type);
    Assert.Equal(message, received.Payload);

    var broadcast = new byte[] { 9, 8 };
    ServerBroadcastMessage(6, broadcast);

    WaitFor(() => TransportRecorder.ClientReceived.Count == 1, "the client to receive the broadcast");
    Assert.Equal(6, TransportRecorder.ClientReceived.Single().Type);
    Assert.Equal(broadcast, TransportRecorder.ClientReceived.Single().Payload);

    ServerSendToConnection(connId, 7, new byte[] { 4 });

    WaitFor(() => TransportRecorder.ClientReceived.Count == 2, "the client to receive the named send");
    Assert.Equal(7, TransportRecorder.ClientReceived.ToArray()[1].Type);

    clientDisconnect();
    WaitFor(() => TransportRecorder.ServerDisconnected.Contains(connId), "the server to see the client go");
    WaitFor(() => ConnectionCount() == 0, "the server to drop the connection");

    serverStop();
  }

  [Fact]
  public void Exports_AuthorizeAnEditorOnlyWithTheServersTokenAndReportTheEditorRole()
  {
    delegate* unmanaged<void> clientDisconnect = &Transport.clientDisconnect;

    var port = StartEditServer("secret");

    // The connect itself succeeds at the TCP level; the refusal arrives as the server dropping the socket.
    Assert.Equal(1, ConnectClient(port, 1, "wrong"));
    WaitFor(() => !TransportRecorder.ServerDisconnected.IsEmpty, "the wrong-token editor to be dropped");
    WaitFor(() => TransportRecorder.ClientDisconnects == 1, "the refused client to be told");
    Assert.Empty(TransportRecorder.ServerAuthorized);
    Assert.Equal(0, ConnectionCount());
    clientDisconnect();

    Assert.Equal(1, ConnectClient(port, 1, "secret"));
    WaitFor(() => TransportRecorder.ServerAuthorized.Count == 1, "the right-token editor to be authorized");
    WaitFor(() => ConnectionCount() == 1, "the editor to be listed");

    var (connId, role) = TransportRecorder.ServerAuthorized.Single();
    Assert.Equal(1, role);

    ClientSendMessage(5, new byte[] { 1 });
    WaitFor(() => TransportRecorder.ServerReceived.Count == 1, "the editor's message to arrive");
    Assert.Equal(connId, TransportRecorder.ServerReceived.Single().ConnId);
  }

  [Fact]
  public void SetPlayerLimits_HoldsAPlayerToTheCeilingItNames()
  {
    delegate* unmanaged<int, int, void> setPlayerLimits = &Transport.serverSetPlayerLimits;
    try
    {
      setPlayerLimits(1024, 0);
      var port = StartEditServer("secret");
      Assert.Equal(1, ConnectClient(port, 0, ""));
      WaitFor(() => ConnectionCount() == 1, "the client to be listed");

      ClientSendMessage(5, new byte[1023]);
      WaitFor(() => TransportRecorder.ServerReceived.Count == 1, "the message at the ceiling to arrive");
      ClientSendMessage(5, new byte[1024]);
      WaitFor(() => ConnectionCount() == 0, "the oversized message to drop the player");

      Assert.Single(TransportRecorder.ServerReceived);
    }
    finally
    {
      // The backend is process-wide, so later tests get the defaults back.
      setPlayerLimits(InboundLimits.DefaultPlayerMaxMessageBytes, InboundLimits.DefaultPlayerBytesPerSecond);
    }
  }

  [Fact]
  public void Delivery_WithoutRegisteredCallbacks_DoesNothing_AndReachesTheRecorderOnceRegistered()
  {
    TransportRecorder.Unregister();

    var empty = Array.Empty<byte>();
    Transport.DeliverServer(1, 2, new byte[] { 1 });
    Transport.DeliverServer(1, 2, empty);
    Transport.DeliverClient(3, new byte[] { 1 });
    Transport.DeliverClient(3, empty);
    Transport.DeliverServerDisconnect(1);
    Transport.DeliverServerAuthorized(1, 2);
    Transport.DeliverClientDisconnect();

    Assert.Empty(TransportRecorder.ServerReceived);
    Assert.Empty(TransportRecorder.ClientReceived);
    Assert.Empty(TransportRecorder.ServerDisconnected);
    Assert.Empty(TransportRecorder.ServerAuthorized);
    Assert.Equal(0, TransportRecorder.ClientDisconnects);

    TransportRecorder.Register();

    Transport.DeliverServer(1, 2, new byte[] { 7, 8 });
    Transport.DeliverServer(4, 5, empty);
    Transport.DeliverClient(3, new byte[] { 9 });
    Transport.DeliverClient(6, empty);
    Transport.DeliverServerDisconnect(11);
    Transport.DeliverServerAuthorized(12, 1);
    Transport.DeliverClientDisconnect();

    var server = TransportRecorder.ServerReceived.ToArray();
    Assert.Equal(2, server.Length);
    Assert.Equal(1, server[0].ConnId);
    Assert.Equal(2, server[0].Type);
    Assert.Equal(new byte[] { 7, 8 }, server[0].Payload);
    Assert.Equal(4, server[1].ConnId);
    Assert.Equal(5, server[1].Type);
    Assert.Equal(0, server[1].Length);

    var client = TransportRecorder.ClientReceived.ToArray();
    Assert.Equal(2, client.Length);
    Assert.Equal(3, client[0].Type);
    Assert.Equal(new byte[] { 9 }, client[0].Payload);
    Assert.Equal(6, client[1].Type);
    Assert.Equal(0, client[1].Length);

    Assert.Equal(new[] { 11 }, TransportRecorder.ServerDisconnected.ToArray());
    Assert.Equal(new[] { (12, (byte)1) }, TransportRecorder.ServerAuthorized.ToArray());
    Assert.Equal(1, TransportRecorder.ClientDisconnects);
  }

  [Fact]
  public void Log_FallsBackToTheConsoleUntilACallbackIsRegistered()
  {
    var originalOut = Console.Out;
    var originalError = Console.Error;
    var capturedOut = new StringWriter();
    var capturedError = new StringWriter();

    TransportRecorder.Unregister();
    try
    {
      Console.SetOut(capturedOut);
      Console.SetError(capturedError);

      Transport.Log(TransportLogLevel.Info, "a-info-line");
      Transport.Log(TransportLogLevel.Warn, "b-warn-line");
    }
    finally
    {
      Console.SetOut(originalOut);
      Console.SetError(originalError);
    }

    Assert.Contains("a-info-line", capturedOut.ToString());
    Assert.DoesNotContain("b-warn-line", capturedOut.ToString());
    Assert.Contains("b-warn-line", capturedError.ToString());
    Assert.DoesNotContain("a-info-line", capturedError.ToString());

    TransportRecorder.Register();
    try
    {
      capturedOut = new StringWriter();
      capturedError = new StringWriter();
      Console.SetOut(capturedOut);
      Console.SetError(capturedError);

      Transport.Log(TransportLogLevel.Info, "c-registered-line");
    }
    finally
    {
      Console.SetOut(originalOut);
      Console.SetError(originalError);
    }

    Assert.True(TransportRecorder.LogContains("c-registered-line"));
    Assert.DoesNotContain("c-registered-line", capturedOut.ToString());
    Assert.DoesNotContain("c-registered-line", capturedError.ToString());
  }
}
