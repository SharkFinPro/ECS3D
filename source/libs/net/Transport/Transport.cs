using System;
using System.Net;
using System.Net.Sockets;
using System.Runtime.InteropServices;

namespace ECS3DNetTransport;

// Matches net::ServerStartError (NetServer.cpp); serverStart returns the negative of these on failure.
internal enum ServerStartError
{
  AddressInUse = -1,
  InvalidPort = -2,
  Failed = -3,
  InvalidAddress = -4,
}

// Matches net::LogLevel's trace..error == 0..4 (asserted on the native side); passed as the int in
// Transport.Log/setLogCallback.
internal enum TransportLogLevel
{
  Trace = 0,
  Debug = 1,
  Info = 2,
  Warn = 3,
  Error = 4,
}

// The C# socket half of ECS3DNet. The C++ side (NetServer/NetClient) owns the protocol - it only ever
// hands us an opaque (type byte + payload bytes) pair and gets the same back.
//
// This class is just the native boundary: it holds the inbound callbacks C++ registers, exposes the
// [UnmanagedCallersOnly] exports C++ calls, and forwards every call to the selected TransportBackend.
// The actual socket work (TCP vs. WebSocket) lives in the backends, which are fully separate code
// paths. The wire transport is chosen by the hardcoded Protocol field below.
public static unsafe class Transport
{
  // Hardcoded transport selection. Flip this to switch the wire protocol for the whole process.
//   private static readonly TransportProtocol Protocol = TransportProtocol.WebSocket;
  private static readonly TransportProtocol Protocol = TransportProtocol.Tcp;

  // The server callback carries the origin connection id (the C++ side routes per-client input by it);
  // the client callback has a single peer and needs none.
  private static delegate* unmanaged<int, byte, byte*, int, byte> _serverReceive;
  private static delegate* unmanaged<byte, byte*, int, void> _clientReceive;

  // Fired when a server-side connection drops, carrying its connection id, so the C++ side can release
  // the player slot bound to it. Optional - the C++ side may never register one.
  private static delegate* unmanaged<int, void> _serverDisconnect;

  // Fired when the client's connection to the server drops, so the C++ side can stop treating the
  // scene as live. Optional, like _serverDisconnect.
  private static delegate* unmanaged<void> _clientDisconnect;

  // Fired once per connection, right after a backend's TryAuthorizeHandshake() grants it a role at the handshake, so
  // the C++ side can enforce that role on every later message (a connection cannot mutate an edit-mode
  // server's scene unless it was actually authorized as Role.editor there). Optional, like the others.
  private static delegate* unmanaged<int, byte, void> _serverAuthorized;

  // Registered by NetServer/NetClient (whichever loads the assembly first) so Transport.Log reaches
  // ECS3DLog under category net instead of the console. delegate* unmanaged<int, IntPtr, void> matches
  // net::transportLog(int level, const char* message).
  private static delegate* unmanaged<int, IntPtr, void> _log;

  private static readonly TransportBackend _backend = CreateBackend();

  private static TransportBackend CreateBackend()
  {
    return Protocol switch
    {
      TransportProtocol.Tcp => new TcpBackend(),
      TransportProtocol.WebSocket => new WebSocketBackend(),
      _ => throw new NotSupportedException($"Transport protocol {Protocol} is not implemented yet."),
    };
  }

  [UnmanagedCallersOnly]
  public static void setLogCallback(IntPtr fn)
  {
    _log = (delegate* unmanaged<int, IntPtr, void>)fn;
  }

  // Falls back to the console while no callback is registered yet (e.g. before NetServer/NetClient's
  // first getDelegate call). Never throws - this runs on the socket threads that carry the actual work.
  internal static void Log(TransportLogLevel level, string message)
  {
    try
    {
      var callback = _log;
      if (callback == null)
      {
        (level >= TransportLogLevel.Warn ? Console.Error : Console.Out).WriteLine(message);
        return;
      }

      var messagePtr = Marshal.StringToCoTaskMemUTF8(message);
      try
      {
        callback((int)level, messagePtr);
      }
      finally
      {
        Marshal.FreeCoTaskMem(messagePtr);
      }
    }
    catch
    {
      // Logging must never be the reason a socket thread dies.
    }
  }

  [UnmanagedCallersOnly]
  public static void serverSetReceiveCallback(IntPtr fn)
  {
    _serverReceive = (delegate* unmanaged<int, byte, byte*, int, byte>)fn;
  }

  [UnmanagedCallersOnly]
  public static void serverSetDisconnectCallback(IntPtr fn)
  {
    _serverDisconnect = (delegate* unmanaged<int, void>)fn;
  }

  [UnmanagedCallersOnly]
  public static void serverSetAuthorizedCallback(IntPtr fn)
  {
    _serverAuthorized = (delegate* unmanaged<int, byte, void>)fn;
  }

  // Applies to connections admitted afterwards, so the server calls it before serverStart.
  [UnmanagedCallersOnly]
  public static void serverSetPlayerLimits(int maxMessageBytes, int bytesPerSecond)
  {
    _backend.SetPlayerLimits(maxMessageBytes, bytesPerSecond);
  }

  // Null or empty means every interface. Takes IPv4 or IPv6 literals, not host names.
  internal static bool TryParseBindAddress(string? text, out IPAddress address)
  {
    if (string.IsNullOrEmpty(text))
    {
      address = IPAddress.Any;
      return true;
    }

    // IPv4 must be written in full: the parser reads "192.168.1" as 192.168.0.1 and "0" as every interface.
    if (!IPAddress.TryParse(text, out var parsed) ||
        (parsed.AddressFamily == AddressFamily.InterNetwork && parsed.ToString() != text))
    {
      address = IPAddress.None;
      return false;
    }

    address = parsed;
    return true;
  }

  // An exclusive listener elsewhere on the port makes Windows report AccessDenied rather than
  // AddressAlreadyInUse. A reserved or privileged port reports it too.
  internal static ServerStartError StartErrorFor(SocketError error)
  {
    return error switch
    {
      SocketError.AddressAlreadyInUse or SocketError.AccessDenied => ServerStartError.AddressInUse,
      SocketError.AddressNotAvailable => ServerStartError.InvalidAddress,
      _ => ServerStartError.Failed,
    };
  }

  [UnmanagedCallersOnly]
  public static int serverStart(int port, byte editMode, IntPtr expectedTokenUtf8, IntPtr bindAddressUtf8)
  {
    // Returns the bound port, or a ServerStartError. An exception escaping an UnmanagedCallersOnly
    // method terminates the process, so nothing may propagate from here.
    try
    {
      var bindText = Marshal.PtrToStringUTF8(bindAddressUtf8);
      if (!TryParseBindAddress(bindText, out var bindAddress))
      {
        Log(TransportLogLevel.Error, $"Server start failed: '{bindText}' is not an IP address.");
        return (int)ServerStartError.InvalidAddress;
      }

      _backend.BindAddress = bindAddress;
      return _backend.ServerStart(port, editMode != 0, Marshal.PtrToStringUTF8(expectedTokenUtf8) ?? "");
    }
    catch (SocketException e)
    {
      var error = StartErrorFor(e.SocketErrorCode);
      if (error == ServerStartError.Failed)
      {
        Log(TransportLogLevel.Error, $"Server start failed: {e.Message}");
      }

      return (int)error;
    }
    catch (ArgumentOutOfRangeException)
    {
      return (int)ServerStartError.InvalidPort;
    }
    catch (Exception e)
    {
      Log(TransportLogLevel.Error, $"Server start failed: {e.Message}");
      return (int)ServerStartError.Failed;
    }
  }

  // Called before serverStart; see TransportBackend.SetClientTimeout.
  [UnmanagedCallersOnly]
  public static void serverSetClientTimeout(int clientTimeoutSeconds)
  {
    _backend.SetClientTimeout(clientTimeoutSeconds);
  }

  // Called before serverStart; see TransportBackend.SetConnectionCaps.
  [UnmanagedCallersOnly]
  public static void serverSetConnectionCaps(int maxConnections, int maxConnectionsPerAddress)
  {
    _backend.SetConnectionCaps(maxConnections, maxConnectionsPerAddress);
  }

  [UnmanagedCallersOnly]
  public static void serverStop()
  {
    _backend.ServerStop();
  }

  [UnmanagedCallersOnly]
  public static int serverConnectionCount()
  {
    return _backend.ServerConnectionCount();
  }

  [UnmanagedCallersOnly]
  public static void serverDisconnect(int connId)
  {
    _backend.ServerDisconnect(connId);
  }

  [UnmanagedCallersOnly]
  public static void serverBroadcast(byte type, IntPtr data, int len)
  {
    _backend.ServerBroadcast(type, data, len);
  }

  // connIds points to connIdCount native int32s - the specific connections to send to (never every
  // connection like serverBroadcast). One call for the whole fan-out; the backend
  // queues the message per connection, so the call never blocks on a slow peer.
  [UnmanagedCallersOnly]
  public static void serverSendToMany(IntPtr connIds, int connIdCount, byte type, IntPtr data, int len)
  {
    _backend.ServerSendToMany(connIds, connIdCount, type, data, len);
  }

  [UnmanagedCallersOnly]
  public static void clientSetReceiveCallback(IntPtr fn)
  {
    _clientReceive = (delegate* unmanaged<byte, byte*, int, void>)fn;
  }

  [UnmanagedCallersOnly]
  public static void clientSetDisconnectCallback(IntPtr fn)
  {
    _clientDisconnect = (delegate* unmanaged<void>)fn;
  }

  [UnmanagedCallersOnly]
  public static byte clientConnect(IntPtr hostUtf8, int port, byte role, IntPtr tokenUtf8)
  {
    var host = Marshal.PtrToStringUTF8(hostUtf8) ?? "127.0.0.1";
    var token = Marshal.PtrToStringUTF8(tokenUtf8) ?? "";
    return _backend.ClientConnect(host, port, role, token);
  }

  [UnmanagedCallersOnly]
  public static void clientDisconnect()
  {
    _backend.ClientDisconnect();
  }

  [UnmanagedCallersOnly]
  public static void clientSend(byte type, IntPtr data, int len, byte droppable)
  {
    _backend.ClientSend(type, data, len, droppable != 0);
  }

  // -- Delivery into C++ (shared by every backend) --
  // Backends call these from their socket threads to push an inbound (type, payload) up to C++. The C++
  // MessageQueue behind the callback is thread-safe.

  // False when C++ will not queue the message, and the backend then drops the connection.
  internal static bool DeliverServer(int connId, byte type, byte[] payload)
  {
    var callback = _serverReceive;
    if (callback == null)
    {
      return true;
    }

    if (payload.Length == 0)
    {
      return callback(connId, type, null, 0) != 0;
    }

    fixed (byte* p = payload)
    {
      return callback(connId, type, p, payload.Length) != 0;
    }
  }

  internal static void DeliverServerDisconnect(int connId)
  {
    var callback = _serverDisconnect;
    if (callback != null)
    {
      callback(connId);
    }
  }

  internal static void DeliverServerAuthorized(int connId, byte role)
  {
    var callback = _serverAuthorized;
    if (callback != null)
    {
      callback(connId, role);
    }
  }

  internal static void DeliverClient(byte type, byte[] payload)
  {
    Deliver(_clientReceive, type, payload);
  }

  internal static void DeliverClientDisconnect()
  {
    var callback = _clientDisconnect;
    if (callback != null)
    {
      callback();
    }
  }

  private static void Deliver(delegate* unmanaged<byte, byte*, int, void> callback, byte type, byte[] payload)
  {
    if (callback == null)
    {
      return;
    }

    if (payload.Length == 0)
    {
      callback(type, null, 0);
      return;
    }

    fixed (byte* p = payload)
    {
      callback(type, p, payload.Length);
    }
  }
}
