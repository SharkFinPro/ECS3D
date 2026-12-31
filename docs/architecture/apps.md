# Applications and the client/server loop

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

## Client and server

`ServerApp` is authoritative and headless — it is the **only** application that links
`ECS3DSim` + `ECS3DScripting` (the test suite also links `ECS3DSim`, to reach the collision math). It runs a fixed-timestep loop (`scriptSystem.variableUpdate` →
`fixedUpdate` → `physicsSystem` → `collisionSystem` → script events → `particleLifetimeSystem`, see [particles.md](particles.md#server-side)) and streams state out. While no client is connected it
skips the ticks and drops the elapsed time (`shouldSimulate` in `ServerPolicy.h`), so an empty server sits near
idle and the scene resumes where it was on the next join. `--simulate-when-empty` keeps it ticking instead. `ClientApp` renders + sends
input, linking `ECS3DRender` but not sim/scripting. The client and the editor also link `ECS3DAudio` and play the
replicated scene's sounds ([audio.md](audio.md#in-the-apps)); the server does not link it. `EditorApp` is a client plus the ImGui tooling
(`ECS3DEditorLib`); the authoritative scene lives on a spawned `--edit` server, so edits become
*commands sent back*, not local mutations. Client/editor spawn a child `ECS3DServer` via `ServerProcess`
for singleplayer (it has no console window by default; `--server-console` gives it one). The editor spawns it before creating its window and renderer, and the server builds its script runtime (the
user-script compile) before it starts listening, so that cost overlaps the editor's own startup rather than delaying the first snapshot.
**A loaded scene starts stopped:** a scene switch, a project load, and an `--edit` server's first load all
leave it stopped regardless of what the sim was doing before, until the editor presses play (a play server still auto-starts,
since it has no editor to press play).
**Stopping a scene discards every runtime change**, not just component values:
`SceneAsset::start()` snapshots the current object tree before the run, and `stop()` rebuilds it from
that snapshot with uuids preserved, undoing any script spawn/destroy/reparent (and any editor edit made
while playing) the same way it already undoes an edited Transform.

## Bad client messages

A client can send bad messages as fast as the network carries them, so every refusal of one goes through
`ServerApp::reportBadMessage`, which asks `BadMessageLimiter` (`apps/server/BadMessageLimiter.h`) what to write. A
connection's first 5 are logged in full, then at most one summary line a minute with the count since the last line and
the latest reason; a dropped connection writes what it still owes. All connections together get 60 lines a minute and
one line for the rest, so reconnecting does not reset the allowance. Disconnect lines are counted apart, another 60 a
minute. The info lines for a player slot taken or a statistics subscription changed are limited to 5 a connection
(`ConnectionLineBudget`).

The library calls behind an `addAsset` and a script field edit log their own refusals on a client or a file load, so
the server passes them a `RefusalLog` (`libs/log/RefusalLog.h`) that collects the reasons instead, and reports them
as one refusal: the first, with a count. A component or scene edit returns a result, which the server reports. Client
text quoted in a line goes through `printableText` (`libs/log/PrintableText.h`), on both paths.

Some warnings an editor's message can cause are still written directly: a component's "not a finite number" warning
while loading a body (`ComponentFieldReader`), the skips of a `loadProject` body, a script that cannot be instantiated,
a stored script field refused when its instance attaches, and the first of a run of failed scene script previews.

Each report is a refusal or an offense. A refusal is one an honest editor can cause by racing another edit (unknown
object, rejected or partially applied edit, a held player slot). An offense is a malformed payload, a forbidden or
unknown message type, or a payload that ends before what is read from it (`net::MessageError`). Any other exception
while handling is a refusal, since the server may be at fault. More than 500 offenses from one connection in 60 seconds
disconnects it (`NetServer::disconnect`), and its queued messages are skipped unlogged.

The snapshot that repairs a view after a refused edit goes through `resyncRefusedEdit`, at most 10 per 10 seconds
(`ResyncThrottle`); one over the limit is sent when that window ends rather than dropped. It is not tied to the log
allowance, which a long-lived honest editor can use up. A palette answer for a refusal over the limit arrives before
its snapshot.

## Applications

- **ECS3DServer** (`apps/server`) — headless authoritative sim. `main.cpp` parses `--project` (a project folder, its `project.ecs3d`, or a legacy `.json` file; the server records the root), `--port`
  (a whole number 0-65535, parsed by `net::parsePortArgument`; 0 lets the OS pick and the log reports the real port;
  a missing or malformed value, a port another process holds, and an out-of-range port each log an error and exit 1),
  `--bind <address>` (the IPv4 or IPv6 literal to listen on, default every IPv4 interface; IPv4 takes all four parts;
  `::` is IPv6 only; a missing value, a host name or an address this machine does not have logs an error and exits 1),
  `--help` (print every flag from `ServerUsage.h` and exit 0 before anything boots),
  `--check-project` (check a project file and exit, also before anything boots,
  [project-layout.md](project-layout.md)),
  `--port-file <path>` (write the bound port there once listening, through a temporary file and a rename; a
  missing value logs an error and exits 1), `--edit` (allow editor connections), `--open-edit` (`--edit` with no token required, development only),
  `--ephemeral` (exit when the last connection drops — a spawned local server), `--token`,
  `--client-timeout` (seconds a client may send nothing before it is dropped, default 20, 0 never drops, else
  10-3600, parsed by `net::parseClientTimeoutArgument`; a missing or invalid value logs an error and exits 1; see
  [transport.md](transport.md#heartbeats-and-the-silence-timeout); the server an editor or a client spawns
  gets 0),
  `--control-stdin` (stdin is a control pipe from the parent process, see below; an error with `--token`),
  `--simulate-when-empty` (keep ticking with no one connected rather than pausing until a join),
  `--stats-interval` (seconds between stats log lines, a whole number 0-3600 parsed by
  `net::parseStatsIntervalArgument`, default 10, 0 disables; the line includes the
  [slowest script classes](profiling.md#script-class-times); a missing or invalid value logs an error and exits 1),
  `--player-max-message`, `--player-rate` and `--player-queue` (the [inbound limits](transport.md#inbound-limits) of a
  player connection in KiB, range-checked in `ServerArguments.h`; a missing or invalid value logs an error and exits 1),
  `--max-connections` (default 100) and `--max-connections-per-address` (default 32), both 1-10000 and parsed by
  `net::parseConnectionCountArgument` (see [transport.md](transport.md#connection-caps); a missing or invalid value
  of either logs an error and exits 1),
  `--debug-scripts` (compile scripts unoptimized, see [scripting.md](scripting.md#compilation-and-hot-reload)),
  `--log-file`/`--no-log-file`. Links Data+Sim+Scripting+Net+ClrHost+Profile+Log.
  Ctrl+C and Ctrl+Break (SIGINT and SIGTERM on POSIX) request an orderly stop through `ShutdownSignal`, which
  `run()` polls through `shouldKeepRunning`: the loop exits, live scripts are stopped and the shutdown is logged.
  `main` installs the handlers before boot and `run()` installs them again once the CLR is up, in case the
  runtime replaced them. A second signal ends the process at once.
  A `--project` server loads each terrain's files after the project (see [terrain.md](terrain.md#data-model-and-files)).
  Ships `defaultAssets/` (each file's source and license in `defaultAssets/LICENSES.md`) and generates a
  built-in `DefaultProject` when no `--project` is given. Its Terrain Showcase scene (the landscape centered on the
  origin at player scale, 1.5-unit voxels and a 480 x 480 unit (96 m) footprint, with a player on the ground south
  of the tunnel) names a terrain that `DefaultTerrain` generates in memory at startup (never written to files).
  Its Terrain Basin scene is nine 128-sample tiles in a 3 x 3 grid that `DefaultTerrainTiles` generates the same way:
  neighboring tiles share their edge column and sample one global height function, so the seams are exact, and all
  nine hold at most 600 chunks since every terrain streams to every join. `DefaultTerrainCaves` then rewrites the rock
  under three features a heightmap cannot hold, each inside one tile's interior so the seams stay exact: a tunnel and
  chamber in the north rim, a rock arch on the arena floor, and an east cavern with a tunnel from the arena and a
  shaft from the plateau down onto a ramp. A tower of mixed bodies over the arena, a smaller stack over each outer
  tile, and a stack on top of and inside each feature (`basin::caves::stacks()`) are sized by the constants in `basin`
  and placed at random per launch. The noise and the heightmap fill and slope painting the terrains share live in
  `DefaultTerrainNoise.h` and `DefaultTerrainPaint`.
  `DefaultParticleEffects` and `DefaultParticleLayers` (the textured layers) build the 19 sample effects the project ships in its `particleEffects` assets, nine of
  them textured with the particle textures (three as flipbooks). A scene outside the Particles scene places an effect
  only at the object that motivates it, as an emitter object (a Transform and a ParticleEmitter, plus an AudioSource where it is heard): stardust on the
  Welcome Earth, a swirl on its middle spinner ring, twinkles on the Lights and Players point lights, torches with
  warm point lights at the Terrain Showcase tunnel mouth, fireflies in its tunnel, stardust over its island and a
  campfire at the Terrain Basin's north cave. `DefaultParticlesTest` lists each one with its motivation, so a new
  emitter fails it until its reason is written down. The Particles scene (`DefaultParticles`) is a gallery of all
  the effects, with a blast pad whose Explosion script spawns Debris every 3 seconds.
  The Welcome scene also has looping sounds from `defaultAssets/audio/`: non-spatial music on its Music object, and
  spatial effects on the Earth, the Moon, the three spinner rings, the ring's portal swirl and the Watcher. Each ring's
  pitch is its spin rate over the 60 degrees per second the hum is one turn long at, so sound and spin keep the same rate.
  Starter scripts drive the rest: `MotionSound` on the Lift, the Ferry, the cart's chassis and Buddy, `ImpactSound` on
  the Bounce Pad (on D and A, to suit the music) and every Tower Block, and `DayNightSound` on two birdsong
  and two cricket objects that follow the Sun.
  `DefaultShapes` builds the hulls of its Cylinder
  and Ramp prefabs from formula vertices through `buildConvexHull`. It also builds the nine shape library
  hulls (D4, D6, D8, D12, D20, Hex Prism, Drum, Gem, Boulder), whose formulas and seeded Boulder generator
  mirror `tools/shapes/library.py`, and a test pins coordinates from both. Also
  registers a `RemoteLogSink` with `Log` and forwards it to editor connections every `run()` iteration,
  only when `--edit` is set — see [logging.md](logging.md).
  Each `run()` iteration also pumps the terrain join streams (see [terrain.md](terrain.md#join-streaming)).
- **ECS3DClient** (`apps/client`) — the lightweight view. `--host`/`--port`/`--project` (folder or file; `--project` is also passed to the spawned server, and `--port` only when given)/`--console`/`--server-console`
  (opens a console window; Windows builds are GUI-subsystem and have none by
  default)/`--log-file`/`--no-log-file`/`--windowed`/`--stats`
  (starts with the stats overlay in its compact mode; F3 cycles off, compact and detailed, and is fixed in the
  client). The overlay shows the interpolation delay, `client.network.interpolationDelayMs` in
  `client-settings.json`, which is read at launch. F11 toggles fullscreen at the monitor's current video mode and is fixed in the client; the choice is remembered under
  `client.display.fullscreen` in `client-settings.json` in the per-user data directory, and the window opens in the
  remembered mode unless `--windowed` is given, which starts windowed for that launch without changing the
  remembered choice. `--vsync`/`--no-vsync`/`--fps-limit <n>` (0 = unlimited, else clamped to 10-1000; a bad value
  is logged and stops the client) override, for that launch only, the preferences remembered under
  `client.display.vsync` and `client.display.maxFps` in `client-settings.json` (default vsync on, no cap); vsync on
  is FIFO and off is immediate with the engine's fallback, and the effective mode is logged at startup (a warning
  when vsync off ended on any other mode). The post effects
  (`client.display.taa` and the rest, see `PostProcessingSettings`) and `client.display.renderingType` are read
  from the same file at startup. Model and texture detail (the `display.*` keys of `renderQualitySettings`) is not:
  the client reads it at startup from the editor's `settings.json` and never sets a value there. F2, fixed
  in the client, shows the volume sliders ([audio.md](audio.md#volumes)); while the pointer is on them, the game
  gets no clicks or scrolling. Links Data+Render+Audio+Settings+Net+ClrHost+Profile+Log. Spawns a local server
  for singleplayer; `--host` connects to an existing server instead. After joining, on a new project load and on a
  scene change, an opaque loading screen with a progress bar and the count of models loaded covers the scene and no
  input is sent, until the scene's assets and the ground around the player show or 15 seconds pass without progress
  (see [terrain.md](terrain.md#loading-a-view)). Behind that screen the client submits the scene less often and uploads
  more per frame ([library-reference.md](library-reference.md)).
- **ECS3DEditor** (`apps/editor`) — client + ImGui tooling (object tree, inspector, asset browser, scene
  controls, the viewport transform gizmo, save/load). `--host`/`--port`/`--project` (folder or file; `--project` is also passed to the spawned server, and `--port` only when given)/`--token` (edit token when attaching to an existing
  edit server)/`--console`/`--server-console` (`--console` opens a console window; Windows builds are GUI-subsystem and have none by
  default)/`--log-file`/`--no-log-file`. By default spawns its own `--edit` server with a generated
  token. Its `settings.json` also holds the model and texture detail that the client follows. Links
  Data+Render+Audio+EditorLib+Net+ClrHost+Profile+Log. It also registers a `RingBufferSink` for its Console panel,
  since it is the only app with a panel to show one.
- **A spawned local server is local only.** The editor and client pass it `--bind 127.0.0.1`
  (`net::spawnedServerBindArgument`), with or without an explicit `--port`, so other machines cannot reach it and
  the firewall does not prompt. A server started by hand or hosted by the launcher listens on every interface.
  On Windows and Linux, giving an app the `--port` such a server holds makes its spawned server fail to start.
- **A spawned local server's port.** Unless `--port` was given, the editor and client spawn the server with
  `--port 0 --port-file <unique temp file>` (`net::serverPortFileArguments`), wait for the file within the 15 second
  connect deadline (`net::waitForPortFile`), delete it and connect to the port it names, so an app never connects to
  another instance's server that holds a fixed port. The wait and the connect retries stop at once when the child
  has exited (`ServerProcess::hasExited`), and the app reports that the server exited before it started listening,
  with the server's log path. An explicit `--port` is passed through as is.
- **Connecting.** The editor and client connect on a `net::ServerConnector` thread, so the window draws and closes
  meanwhile. It shows what it is waiting for, the elapsed seconds and Cancel; a failure replaces that with the reason
  and Close. The app polls the connector each frame and joins on the main thread once it has connected. Until then it
  holds the client's sends (`NetClient::holdSends`), reads no messages, and the editor is read-only and refuses to
  save. Cancel, a failure or closing the window stops the spawned server and removes its port file, after the
  connector's thread has ended (an attempt inside the transport is bounded by its connect timeout). Canceling leaves
  the editor not connected; the client shows "Canceling..." until that thread has ended, then a notice.
- The connector retries a failed connect for 15 seconds, but stops at once when the server answers with a reason that
  trying again cannot change, such as a wrong token, a different version, a full server or too many connections from
  one address (`net::endsConnectRetries`). The failure
  shown gives the last result, plus `net::versionHint` for a server that never answered.
- **Debug scripts.** The editor adds `--debug-scripts` to the server it spawns when the `editor.scripts.debug`
  preference is on (`net::debugScriptsArgument`), read once at startup. The client's server is always optimized.
- Each app's `main` registers a `ConsoleSink` with `Log` before anything else runs, then a `FileSink`
  writing to `<user data dir>/logs/<app>.log` (`editor`, `client` or `server`); `--log-file <path>`
  writes elsewhere and `--no-log-file` registers none. Opening a log renames the one already there to
  `<name>.<UTC start time>.log` and keeps the five newest (`LogFileArchive`), copying the file and emptying it
  where it cannot be renamed. Only the process holding `<file>.lock` does this or rotates; one that shares a log
  another holds only appends to it. A worker thread writes the lines, except that an error, and everything
  before it, is in the file when the log call returns; `addFileSinkFromArguments` finishes the sink at exit, since
  `Log` never destroys its sinks. A run past 5 MiB continues in a new file and keeps one `.part.log` behind it
  (`FileSinkOptions`). An app writing its default log takes a log slot
  (`LogSlot`), so concurrent instances write separate files: slot 1 is `editor.log`, slot k is `editor-k.log`,
  each held by an exclusive OS lock on a `.log.lock` file for the process lifetime, so a crash frees it and a
  leftover log file does not. If every slot is held, the app shares slot 1's file. An app run with
  `--log-file` or `--no-log-file` takes no slot, and its spawned server uses the slot 1 name. A server the
  editor or client spawns is told to log to `editor-server.log` / `client-server.log` (`editor-server-k.log`
  when the parent holds slot k) instead, so two local servers do not share one file; the parent's
  `--log-file`/`--no-log-file` are not forwarded to it. All app, server and net (`ECS3DNet`) output goes
  through `Log`.
- An `--edit` server given no token generates a random 128-bit one (`net::generateEditToken`, in
  `libs/net/EditToken.h`) and prints it to stdout, so an editor can still attach with `--host`/`--token`. It never
  goes through `Log`, so no log file holds it; with no console to read it from, pass `--token`. The editor uses the
  same generator for the server it spawns.
- `--open-edit` (development only) implies `--edit` and skips that generation, so any editor that reaches the
  port may edit. It logs a warning, and an explicit `--token` still applies.
- **Control pipe.** `net::ServerProcess::launch` gives the child a pipe as stdin, adds `--control-stdin` and writes
  one line, the edit token (empty for a client's server), so the token is not on a command line other processes can
  read. The server (`ParentChannel`) reads that line before it boots, at most 4096 bytes, and then waits for end of
  file, which requests the same orderly stop as Ctrl+C. The parent closing the pipe or dying both end it, so a
  spawned server does not outlive a parent that crashed before connecting. A pipe that ends before the newline
  makes the server log that and exit at once with success.
- `ServerProcess::stop()`, which its destructor calls, closes the pipe and waits up to 5 seconds for the child to
  exit. A child still running is then ended: `TerminateProcess` on Windows; SIGTERM, a further 3 seconds and SIGKILL
  on POSIX (`net::terminateChildProcess`), so a child stuck in its shutdown cannot hang its parent's exit. The editor
  and client disconnect their `NetClient` before stopping the server.
- `net::ServerProcess::launch` takes the child's flags as one string; an argument holding spaces may be
  double quoted (there is no escape for a quote inside one). POSIX (Linux and macOS) splits the string itself, honoring
  those quotes; Windows hands it to the child's CRT (C runtime), which parses them the same way.
- **ECS3DLauncher** (`apps/launcher`) — a standalone C# Avalonia project-management GUI. Independent of
  the C++ toolchain and the CLR-hosting path; built via `dotnet publish`. **See its own `AGENTS.md`.**

## App icons

The editor and client icons are the multi-size `.ico` files in `source/apps/icons/`. On Windows,
`ecs3d_add_app_icon()` (`source/apps/AppIcon.cmake`) generates a short resource script (UTF-8, declared with a
`code_page` pragma so non-ASCII checkout paths work) that embeds the file as `GLFW_ICON`. GLFW's Win32 backend loads that name for its window class, and Explorer shows the first icon resource,
so one resource covers the executable file, the title bar and the taskbar, with no runtime code. The server is
headless and has no icon.

The cache variables `ECS3D_EDITOR_ICON` and `ECS3D_CLIENT_ICON` default to the shipped files. An application built on
the engine sets them to its own `.ico` files; a relative path resolves against the top-level source directory. The resource script names the icon as an object dependency, so editing
the file rebuilds the resource on generators that do not scan it. `AppIconTest` checks that both shipped files are
well-formed icons with the standard sizes.

The helper does nothing off Windows. Linux and macOS window icons are not done yet: X11 needs `glfwSetWindowIcon`
with decoded pixels, Wayland ignores window icons, and macOS takes its icon from an app bundle.
