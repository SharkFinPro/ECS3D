# AGENTS.md - ECS3DServer

Agents load this file when they read a file in `source/apps/server/`. It holds what a change here must keep. The
full notes are in [docs/architecture/apps.md](../../../docs/architecture/apps.md) and
[docs/architecture/replication.md](../../../docs/architecture/replication.md).

- The server is headless and the only app that links `ECS3DSim` and `ECS3DScripting`. It does not link render or
  editor.
- `ServerApp` accepts a mutation message only on an `--edit` server and only from a connection the transport
  authorized as `Role::editor`, through `isMutationAuthorized` in `ServerPolicy.h`. The test suite includes that
  header, so policy decisions belong there. It also includes `StructuralChanges.h`, which holds the order
  `broadcastStructuralChanges` replicates a tick's spawns, destroys and component changes in.
- The server lane's sample-close rule lives in `ServerPolicy.h` and the stats line text in `StatsSummary.h`; the suite
  includes both, and `ServerStatsFeed.h` (the serverStats feed). `mayReceiveServerStats` and `serverStatsPeriod`
  are policy in `ServerPolicy.h`. See [profiling.md](../../../docs/architecture/profiling.md).
- With `--control-stdin`, `ParentChannel` owns the pipe on stdin and leaves the null device there. Nothing else may
  read it, and it is read with the OS calls, never the CRT `FILE` layer, since a blocked CRT read can hang exit.
- A generated edit token is printed to stdout and never passed to `Log`.
- A loaded scene starts stopped until the editor presses play; a play server starts its scene itself.
- A scene script preview is only ever of the current, stopped scene. A new path that starts the scene, switches it or
  loads a project calls `endScenePreviews`. A snapshot send marks the previews of who got it due; a change a view hears
  of another way goes through `noteProjectEdit`, which does the same.
- Structural changes from a tick replicate after it: `broadcastStructuralChanges` flushes queued script spawns and
  deletions, then sends the incremental messages.
- The log reaches editor connections through a `RemoteLogSink` only on an `--edit` server, since a play server admits
  an editor without a token. `forwardDrainedLog` in `ServerPolicy.h` sets each batch's caps.
- Which refused edits answer with a resync snapshot is decided in `ServerPolicy.h`.
- A refusal on the client-message path is never logged directly: it goes through `ServerApp::reportBadMessage`, and its
  snapshot through `resyncRefusedEdit`. A library call that would log one takes a `RefusalLog` (`reportRefusals`). Only
  a `net::MessageError` thrown while handling counts toward disconnect. The suite includes `BadMessageLimiter.h` and
  `ResyncThrottle.h`. See [apps.md](../../../docs/architecture/apps.md#bad-client-messages).
- The `Default*`, `ParentChannel`, `RestPose` and `ShutdownSignal` sources are `ECS3DServerCore`, which the test suite
  links; it depends only on data, sim and log. The shape formulas mirror `tools/shapes/library.py`, and a test pins coordinates from both.
- Outside the Particles gallery, a built-in scene places an effect only at the object that motivates it (a light, a landmark, a terrain feature). Add the row to `DefaultParticlesTest`'s motivation table with it. An effect a `ContactEffect` script plays where bodies land and slide is stated in its host table instead.
- Each file in `defaultAssets/` has its source and license in `defaultAssets/LICENSES.md`.
