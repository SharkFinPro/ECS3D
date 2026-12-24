# AGENTS.md - ECS3DNet

Agents load this file when they read a file in `source/libs/net/`. It holds what a change here must keep. The full
notes are in [docs/architecture/transport.md](../../../docs/architecture/transport.md) and, for the server log,
[docs/architecture/logging.md](../../../docs/architecture/logging.md).

- C++ owns the wire format (`Protocol.h`). `NetServer`/`NetClient` hand the C# `Transport/` assembly opaque
  `(type byte, payload)` pairs, and the C# side owns the sockets (TCP and WebSocket backends, one chosen in
  `Transport.cs`).
- `Message::write`/`MessageReader::read` take integers, enums, `float` and `double`, and carry `bool` as a 0/1 byte.
  An aggregate crosses whole only through a `net::wirePackable` specialization that asserts it has no padding or
  pointer (`data`'s `WireTypes.h`). Pack fixed-width types; the wire carries host byte order.
- A connection's role is the one `TransportBackend.TryAuthorizeHandshake` granted, reported through
  `NetServer::authorize`. Authorization decisions read that role, not one a message claims.
- Inbound limits follow the granted role and the server's edit mode (`TransportBackend.LimitsFor`,
  `NetServer::enqueue`); both must give the editor limits to the same connections.
- C# socket threads push inbound frames into the thread-safe `MessageQueue`, and the app loop drains it. Stop and
  disconnect join every socket thread before clearing the `g_activeServer`/`g_activeClient` pointers the callbacks
  read.
- `MessageQueue.cpp`, `CommandLineSplit.cpp`, `ClientConnectionState.cpp`, `EditorConnections.cpp`, `RemoteStats.cpp`,
  `ServerStats.cpp`, `StatsSubscriptions.cpp`, `NetServer.cpp`, `NetClient.cpp`, `PortFile.cpp`, `ServerConnector.cpp` and
  `ServerProcess.cpp` compile into the test suite, so
  they stay free of the CLR: every managed call belongs in `ManagedServerTransport`/`ManagedClientTransport`, behind
  `ServerTransport`/`ClientTransport`. `EditToken.h` (`net::generateEditToken`, 128 bits from `std::random_device`) is
  header-only so the suite can include it too, and so is `TrafficRates.h`.
- `ServerConnector` runs `NetClient::connect` on its own thread. The app holds sends until it has seen the result, so
  `send()` on the main thread never reads a transport another thread is changing. Its hooks reach the server process
  and the net client, so destroy it before them.
- Appending a `MessageType` also updates `messageTypeCount`, the `static_assert`'s last enumerator and
  `messageTypeName` in `Protocol.h`; nothing fails if one is missed.
- `ServerProcess` launches a child server from one flag string. `CommandLineSplit` splits it on Linux and macOS,
  honoring double quotes the way the Windows C runtime does.
- A secret goes in `ServerLaunchOptions::token`, written to the child's stdin, never in the flag string. The pipe's
  write end must reach no child (Windows passes an explicit handle list, POSIX marks both ends close-on-exec), since
  the child takes end of file as its order to stop.
- The `Transport/` project builds through CMake only. A direct `dotnet build` or `dotnet publish` breaks the next CMake
  build with error CS0579.
