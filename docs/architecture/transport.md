# Transport and CLR hosting

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

`Protocol.h` defines the format. `Message::write`/`MessageReader::read` take
integers, enums, `float` and `double` only, and carry `bool` as an explicit 0/1 byte; an aggregate goes
across whole only by specializing `net::wirePackable`, which is a claim - assert the layout - that it has
neither padding nor a pointer in it. `data`'s `WireTypes.h` holds those specializations, for `glm::vec3`
and `uuids::uuid`, and any translation unit that reasons about the trait rather than just calling `write`/`read` includes
it, since otherwise it evaluates the primary template and disagrees with the rest of the program. Widths and byte order are still the caller's problem: pack fixed-width types, and the wire
carries host endianness. `NetServer`/`NetClient` own the format in C++ and hand `ECS3DNetTransport` (C#)
opaque `(type byte, payload)` pairs through the `ServerTransport`/`ClientTransport` interfaces.
`ManagedServerTransport`/`ManagedClientTransport` implement them over the `ManagedHost` delegates and are the only
C++ that touches the CLR. That lets the headless tests drive `NetServer`/`NetClient` with a fake. If a transport call
throws, `start`/`connect` clear the active pointer and rethrow, and a destroyed `NetServer`/`NetClient` unregisters
itself. Both transports refuse an inbound message over
`TransportBackend.MaxMessageBytes` and drop the connection - TCP on the length the peer declares,
WebSocket on what has actually arrived, since a fragmented message declares none. That ceiling is for
outbound messages and an edit server's editor; see [Inbound limits](#inbound-limits) for players. Neither backend sizes
its read buffer to that declared length up front: TCP grows a buffer to roughly what has actually arrived
(`TcpBackend.ReadBody` starts at 64 KiB and doubles each time the buffer fills, up to the declared
length) and WebSocket
grows its assembly buffer as fragments arrive, so a peer that declares a large frame and then trickles it
in a byte at a time pins only a small multiple of what has actually landed, not the whole declared size.
TCP backs that with a per-read progress timeout (`BodyReadTimeoutMs`, reset on every read rather than
covering the whole frame) so a body that stalls outright still drops just that connection (applied only when the stream `CanTimeout`;
otherwise the deadline alone bounds it). The handshake, the one
message read before a peer is authorized, gets the much smaller `MaxHandshakeBytes`, and both backends bound the whole
pre-authorization stage with one `HandshakeTimeoutMs` deadline, so a silent or trickling peer is dropped. For
WebSocket that stage is the upgrade request and the first message; for TCP it is the handshake frame. Each blocking read
in either is capped to the time left, so a peer cannot hold the connection past the deadline. Oversize *outbound*
messages are refused at the sender, where there is something useful to say about them. Object nesting has
its own limit alongside the byte ones: `maxObjectDepth` (`data/objects/Object.h`) caps how deep
`Object::unpack`/`loadChildren` and `ObjectManager::reassignUUIDs` will recurse into a wire or JSON
payload, so a tree claiming more depth than any real hierarchy needs is refused rather than exhausting the
stack. A lost client connection is reported the same way: the transport calls
`Transport.DeliverClientDisconnect()` once its client receive loop exits, reaching `NetClient`
(`clientSetDisconnectCallback`) so the client and editor apps can surface it on screen. Before that call,
the loop also releases the connection's own resources (socket, or `WebSocketBackend`'s `ClientConnection`
bundle of socket, `HttpMessageInvoker` and `CancellationTokenSource`) instead of relying on a later
`ClientDisconnect` call, which the apps don't make on their own after a lost-connection notice. The loop
works from the instance it was started with: it clears the backing field with a compare-and-swap against
that instance before disposing it, so a connection a concurrent `ClientConnect` has already installed in
its place is left alone. The connection's sender and `ClientSend` drop it with a matching compare-and-swap for
the same reason, and the loop closes the send queue and joins the sender before it ends. The exiting loop sets
`_clientRunning` false as soon as it stops reading, ahead of that cleanup, so a fast reconnect can start
before the old loop finishes tearing down; the loop compares what the compare-and-swap reports the field
held against its own connection before delivering the notice, and skips delivery when that turns out to be
a different, live connection a concurrent `ClientConnect` already installed, so a reconnect racing the old
loop's exit is not reported as a loss.
The role a connection is actually granted at the handshake (`TransportBackend.TryAuthorizeHandshake`) is
reported to C++ separately from the messages it sends. That method checks the frame type and version, rejects an
unknown role, and compares the token in constant time. It reports a role it chose, never the byte the peer
sent. Once it succeeds, both backends call
`Transport.DeliverServerAuthorized(connId, role)`, which reaches `NetServer::authorize` and is remembered
in `NetServer::isEditor`. `ServerApp::handleClientMessage` enforces `net::isMutationMessage(type)` (via the tested `isMutationAuthorized` in `apps/server/ServerPolicy.h`, which also holds `planSceneControl`) against
that authorized role (in addition to edit-mode), never against a role a message merely claims - a
connection cannot mutate an edit-mode server's scene by sending a mutation type unless the transport
actually granted it `Role::editor`. `ManagedHost`
boots CoreCLR and resolves
managed statics as native function pointers; inbound frames are pushed from C# socket threads into a
thread-safe `MessageQueue` and drained by the app loop. The transport backend (TCP/WebSocket) is
selected by a single field in `Transport.cs`. The listener binds `TransportBackend.BindAddress`,
which `Transport.serverStart` sets from its address argument: null or empty means every IPv4 interface, else an IPv4 or
IPv6 literal (no host names, and IPv4 in full four-part form). Both backends create it through
`TransportBackend.CreateListener`, which makes it exclusive on Windows: otherwise a loopback listener could share a port
with a wildcard one and take its local connections. Linux refuses that pair by itself; macOS allows it.
`Transport.serverStart` never throws (an exception escaping an `[UnmanagedCallersOnly]` export terminates the process):
it returns the bound port (the OS-picked one for port 0) or a negative `ServerStartError` (-1 address in use or not
permitted, -2 port out of range, -3 anything else, logged on the transport side, -4 an address that is not a literal or
not one of this machine's), mirrored by `net::ServerStartError` in `ServerTransport.h`. A backend whose listener fails
to start is left not running, so a later start succeeds. `NetServer::start` turns a negative code into a
`std::runtime_error` and leaves the server stopped. The transport logs through a native `setLogCallback`
(`net::transportLog`, category `net`), falling back to the console before it is registered. A client
connect attempt, the server's answer included, is bounded to `ConnectTimeoutMs` in each backend so the apps' retry loops keep their
deadline instead of hanging on the OS connect timeout. Both backends
broadcast from a snapshot of the connection list taken under the lock and enqueue the one built message on
each connection's `SendQueue`; the tick thread never writes to a socket. Each authorized connection has its
own sender thread (`ecs3d-net-send`) that drains its queue. A peer is dropped when its own send fails or
times out, or when its queue already holds more than `MaxQueuedSendBytes` (one maximum-size message by
default; an empty queue always accepts one message). `SendTimeoutMs` bounds a whole WebSocket message, but
on TCP it bounds each underlying socket send, so it drops a peer that stops reading outright while one that
drips a few bytes at a time is caught by the queue cap instead. Either way a peer that stops reading
disconnects only itself and the tick never blocks on it. Messages still queued when a connection closes or
the server stops are discarded, not flushed.
`ServerTransport::disconnect` (`ServerDisconnect` in each backend) drops one connection the same way; its receive
loop still delivers the one disconnect callback.
A client queues the same way: `ClientSend` never writes to the socket, and each client connection has its own
`ecs3d-net-send` thread and `SendQueue`, so a server that stops reading does not freeze the thread that draws.
The handshake is written before that thread starts. `net::isDroppableWhenBehind` (`inputState` only) marks the
messages a queue may discard: past `SendQueue.MaxQueuedDroppable` waiting, the oldest one goes, and the newest
always survives. Everything else is kept in order, and a backlog of it past `MaxQueuedClientBytes` (256 MiB) closes
the connection, as does a failed send; either is reported as a lost connection. `ClientDisconnect` gives the queue
up to `ClientFlushTimeoutMs` to drain, half-closes (a close frame on WebSocket) and waits for the server to close
within the same bound, then closes the socket. Nothing arriving after the disconnect began is delivered. It logs one
warning when a message that is not droppable is still unsent at the bound or is discarded by a failed connection, or
when the server has not closed within the bound, as the last messages sent may then be lost.
Shutdown joins every socket thread it started before returning: `ServerStop` flips `_serverRunning` and
takes its snapshot of started threads in the same lock the accept loop checks that flag and registers a
new thread under, so a thread that starts is one this call goes on to join; it then closes the listener
and all connection sockets and joins the accept thread and each per-connection thread.
A connection thread closes its socket, delivers its disconnect, then closes its send queue and joins its
sender thread, and only then removes itself from that list, so a stop that returns has no disconnect
callback still to come. The disconnect goes first so a sender slow to leave a blocked send cannot hold it
past the stop's bounded join.
`ClientDisconnect` closes the connection then joins the receive and sender threads the same way. Each join is bounded
by `ShutdownJoinTimeoutMs`, logging a warning if a thread has not exited by then instead of waiting past
it, and skips a thread that is the caller (joining that thread would deadlock). `NetServer::stop`/
`NetClient::disconnect` rely on that join completing before they clear the `g_activeServer`/
`g_activeClient` pointer the native callbacks read, so by the time a `NetServer`/`NetClient`'s teardown
clears that pointer, no socket thread remains that could still call back into it; both pointers are
`std::atomic` because they are written on the app thread and read on the socket threads with no other
synchronization between them.

## Handshake

The type bytes from 0xFC up belong to the C# backends and are never delivered to C++. A connection opens with a
handshake, type 0xFF carrying `[protocol version, uint16 big-endian][role][token UTF-8]`. Raise
`TransportBackend.ProtocolVersion` whenever an incompatible wire change ships. The server answers each handshake
with one frame of type 0xFE, a single `ConnectResult` byte (mirrored by `net::ConnectResult` in
`ConnectResult.h`, which also holds the user-facing reasons). `accepted` is queued before the connection joins the
broadcast list, so it is the first frame that peer gets. A refusal is written, the send side is shut down and the
rest of the peer's bytes are read for up to a second before the close, since closing with unread bytes resets the
connection and can lose the answer. A peer whose handshake never arrives, or whose frame is over the ceiling, is
closed unanswered. `ClientConnect` waits for the answer inside `ConnectTimeoutMs` and returns the result;
`refused` and `timedOut` are its own findings. A failed connect does not also raise the lost-connection callback.

## Inbound limits

After the handshake a server holds each connection to limits chosen by the role it was granted
(`TransportBackend.LimitsFor`). Only an editor on an edit-mode server gets the editor limits: a play server admits an
editor without a token, so there it is held like a player.

| Limit | Player default | Edit server's editor | Server flag (KiB) |
|-------|----------------|----------------------|-------------------|
| One message | 64 KiB | 64 MiB | `--player-max-message` |
| Bytes per second | 2 MiB, burst 4 MiB | none | `--player-rate` (0 = none) |
| Waiting in the server's inbox | 4 MiB | 512 MiB | `--player-queue` |

The first two are enforced in C# (`InboundLimits`, `InboundBudget`): TCP checks the declared frame length before it
allocates the body, WebSocket the bytes as they arrive. The burst is two seconds of the rate and never less than one
maximum message. The rate charges each message its size plus 64 bytes (`InboundBudget.MessageOverheadBytes`, the queue's
`messageOverheadBytes`), once per message however it is fragmented. A server passes the player figures
down through `serverSetPlayerLimits` before `serverStart`.

The queue limit is enforced in C++. `MessageQueue` counts each sender's waiting payload bytes plus
`messageOverheadBytes` per message, `NetServer::enqueue` picks the limit, and the native receive callback returns 0
so the backend drops the connection. A refusal also discards everything that sender has waiting, so reconnecting
does not leave a full queue behind each time. A queue limit smaller than a message refuses that message. The client's
inbox has no limit. Every refusal logs one warning naming the connection and closes that connection only.

An `inputState` with all polled keys held and one tapped, while looking through a camera, is about 230 bytes, so a
client sending one every frame at 1000 frames per second stays near 290 KiB/s of the rate, the per-message charge
included. One carrying `maxKeyEvents` events is about 540 bytes, which still fits the rate at that pace.

## Connection caps

`ConnectionLimiter` caps the connections a server holds, in total and per address, from accept until the socket
closes, so one still in its handshake counts. A socket over a cap is answered `serverFull` or
`tooManyFromAddress` on a short-lived thread, which never blocks the accept thread and gives up on a slow peer
after a few seconds. Only eight such threads run at once; past that the socket is just closed, so a flood cannot
pile them up, and a peer turned away during one sees only a dropped connection. Rejection warnings are limited to
three a second; the first one after that second reports how many were left out. The caps reach the backend through
`Transport.serverSetConnectionCaps` (`NetServer::setConnectionCaps`, called before `start`).

## Traffic counters

`NetServer` and `NetClient` each own a `net::TrafficCounters` (`traffic()`), which keeps monotonic per-`MessageType`
message and byte totals for each direction plus a count of sends refused as too large. Outbound bytes are counted where
a message is handed to the transport (payload plus the type byte, times the recipients); inbound ones in `enqueue`, on
the socket threads. TCP adds 4 framing bytes per message that the counters do not include. A `broadcast` counts
`connectionCount()` recipients, which includes a connection still in its handshake, so it can overstate slightly. The
counters are relaxed atomics read as monotonic totals: a reader diffs two reads, as the server's stats line does, which
also reports sends refused as too large. The refusal path is tested through `TrafficCounters` only, because a real
oversize message is impractical in a unit test.

## Heartbeats and the silence timeout

The timeout reaches the backend through `Transport.serverSetClientTimeout`
(`NetServer::setClientTimeout`, called before `start`).

A connected client sends an empty heartbeat (0xFD) every `HeartbeatIntervalMs` (5 s) on its own
`ecs3d-net-heartbeat` thread, whether or not anything was received, so neither a slow download nor a busy receive
or app thread stops it. The beat goes through the connection's `SendQueue` as a droppable message, and is skipped
while anything is waiting there, since that serves as one. The thread ends with its connection. A client from before
the heartbeat would be dropped as silent, so protocol version 2 refuses it at the handshake.

The server only records when each admitted connection was last heard from: any bytes, part of a large body
included. Its `ecs3d-net-silence` thread checks about once a second and drops a connection silent for
`SilenceTimeoutMs` (20 s by default). The last beat can precede a failure by up to 5 s, so a client is dropped
about 15 to 21 seconds after it stops responding. The drop takes the ordinary disconnect path, so the player slot
is freed. When the check itself stalls, as after the machine slept, every connection gets a fresh start. The
client does not time the server out.
