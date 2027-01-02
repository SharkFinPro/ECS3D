# Replication

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

## Snapshots, deltas and edit commands

Two paths. Structural state (project/scene/assets) goes as a full **snapshot** — a
packed binary blob built by `ProjectPacker` (the wire counterpart of `ProjectSerializer`, which remains
the JSON path for file save/load) — sent to the joining connection alone on join and rebroadcast to
everyone after a structural change that is not [replayed](#replayed-edits); every view rebuilds from it,
atomically (a malformed packet leaves the current project intact). Per-tick motion goes as a compact binary **stateDelta**
(the server's tick, then a [short id](#short-object-ids) and the changed parts of the local transform per changed
object, as [transform entries](#transform-entries); `data/Replication.{h,cpp}`).
A snapshot ends with the terrain descriptions of every terrain in the sender's `TerrainStore`. Chunk data never
rides it: it travels in `terrainChunks` messages, which stream to joiners, upload from an editor and echo after edits.
The terrain messages, revisions, streaming, upload, palette answers and the play restore are in
[terrain.md](terrain.md#replication).

The server's `StateDeltaStream` (`data/StateDeltaStream.{h,cpp}`) puts in a delta only the objects whose own
transform was written since the previous one, judged by `Transform::getLocalUpdateID`, and sends nothing when there
are none or the scene is stopped. [Constant motion](#constant-motion) adds no entries, and while some runs, or
something [animates](animation.md#server), a running scene's delta is sent even when empty. A delta goes to the
joined connections only. So a value that changed and changed back is still sent, and a child is not sent when
only its parent moves. A paused scene still sends, since script event handlers can move things. What changes
while stopped goes out with the first delta after it; until then views see it only if a snapshot or a rebroadcast
edit carries it.

Late and slow views stay right without repeats. A joiner's snapshot carries every live transform, and later deltas
carry every later change, each part of a transform on its own. The transports queue each connection's messages in
order and drop a connection that falls too far behind or fails a send, so a live connection misses none; a view
that joins again starts from a snapshot.

A view draws what the deltas carry [a little in the past](#drawing-the-deltas).

### Short object ids

A delta entry names its object by a `uint32`, not by uuid (`data/ObjectIds.{h,cpp}`), written in 1 byte below 128
and 2 below 16384. A moving, turning object costs at most 15 bytes a tick with such an id, plus 3 to 12 for the
first entry of each [cell](#transform-entries), so 1000 of them that share cells take under 1 MB/s of payload for
each view at 60 ticks a second. Learning an id costs 20 bytes once.

The server's `ServerObjectIds` gives an object an id the first time a delta has to name it. Ids start at 1, only
grow and are never used again while the server runs. Once all are used, the server logs an error and leaves objects
without one out of the deltas.

An `objectIds` message is a `uint32` count and that many pairs of id and 16 byte uuid. The server sends it to the
joined connections ahead of the delta that first uses the ids. A joined connection that is sent a snapshot of its
own (a join or a [resync](#drift-checksums)) is sent the whole table after it. It is not droppable. A nil uuid retires an id. Before each delta of a changed scene structure, the server retires
the ids of uuids the current scene no longer holds, so destroyed objects and a scene left behind do not grow the
tables. An object that comes back under its uuid first (an undo, or a stop rebuilding the tree) keeps its id, and
one that comes back later gets a new one.

A view's `ViewObjectIds` changes only through these messages, so it cannot drop an id the server still uses. It
looks the uuid up in the scene it shows, ignores an entry with an unknown id or uuid, and forgets the table with the
connection. A malformed message (a count that does not match the payload, or id 0) is refused whole.

### Transform entries

`data/TransformWire.{h,cpp}` encodes an entry as a flags byte (1 position, 2 rotation, 4 scale, 8 new cell, 16
exact), the id as a LEB128 varint of at most 5 bytes, and then what the flags name. An exact entry is the three
parts as raw floats, with no other flag. Any other holds, in this order, those present of:

- the new cell: three zigzag varints, each within 2^22 of zero;
- the position: three `int16` offsets in steps of 1/256 unit from the center of the cell, which is 256 units wide.
  The error stays under 0.005 units (1 mm) at any distance, up to the 2^30 units a cell reaches;
- the rotation: three 16 bit fractions of a turn, decoded into (-180, 180], so multiples of 45 degrees are exact;
- the scale: a raw `vec3`.

The cell is zero at the start of each message, and a new cell holds for that entry and the later ones. The sender
sorts entries by cell, after those that use none, so that few have to name one. A view refuses an unknown flag, no
flag, a new cell without a position, an overlong number or a cell out of range, after applying the entries before it.

A part is present when it was written since the previous delta (`Transform::getPositionUpdateID` and its
siblings), and a view keeps what it holds of the others. While a [constant motion](#constant-motion) moves an
object, its position and rotation are always present, since the view did not get the poses left out of earlier
deltas. The entry is exact when the whole transform was marked since the previous delta
(`getMarkedUpdateID`: made, started, stopped, reparented or unpacked from an edit), when the delta carries
everything, and when the position is beyond the cells.

Rotations go as Euler angles because `Transform` stores them: a quaternion would come back as other angles. An entry
refers to nothing sent before the message it is in (no differences from earlier values), so a view that just joined
reads it the same as one that has followed all along.

While a scene runs, a view therefore holds rounded values, with angles in (-180, 180]. An editor's `Transform` edit
made then sends the whole component, so the parts the user did not touch reach the server as the view holds them.
Stop discards that with the rest of the run.

Edits flow the other way as typed commands (`editComponent`, `sceneEdit`, `sceneControl`, `loadProject`, `addAsset`,
`renameAsset`, `removeAsset`, `setModelSkeleton`, `projectRoot`, `terrainEdit`, and the editor's `terrainChunks`
upload) that only a connection authorized as `Role::editor` on an `--edit` server may send. An undo or redo wraps its
commands in
`historyStep`, and a refused one is answered with `historyRefused` to the sender alone (see
[undo-redo.md](undo-redo.md#refusals-by-the-server)). The terrain messages (`terrainEdit`, the
`terrainChunks` upload and chunk request, and the `terrainPaletteAnswer` that comes back) are in
[terrain.md](terrain.md#replication). A third direction exists for `serverLog` alone: server → editor
connections only, unicast via `NetServer::sendToEditors` rather than broadcast to every connection — see
[logging.md](logging.md).

A script's one-shot sound (`World.playSound`) is a `playSound` message and changes no state on either side: clip uuid,
position, volume, group, min and max distance and pitch (`data/OneShotSound.{h,cpp}`). The server sends a tick's sounds in order, after that
iteration's snapshots and structural changes, to the connections that have joined, so a later joiner hears none of
them. A `World.playSoundFor` sound names a player slot and goes only to the joined connection holding it; the slot
stays on the server, so the message is the same. A tick takes at most `BindingContext::maxSoundsPerTick` (32), with
one warning per scene run, and a stopped or switched scene drops what is still queued. A view refuses a malformed one
like any other bad message. Playback is in [audio.md](audio.md#one-shot-sounds).

A script's cursor lock wish is a `cursorLock` message (`data/CursorLockReplication.{h,cpp}`): one byte, sent to the
player's connection alone when that connection's state changes. A view starts unlocked. What the view does with it is
in [camera-and-input.md](camera-and-input.md).

The clips scripts preload (`World.preloadSound`) travel as `preloadSounds` messages: a `uint32` count from 1 to
`maxPreloadedSounds` and that many clip uuids (`data/SoundPreload.{h,cpp}`). The server sends new ones to the
joined connections ahead of that iteration's sounds, and the whole list to a connection after its join reply. It
forgets the list when it stops the scripts: a stop, a scene switch or a project load. The message raised
`TransportBackend.ProtocolVersion`. See [audio.md](audio.md#preloading).

A script stopped by an exception is told to views with `scriptFaults` (`data/ScriptFaultWire.{h,cpp}`), which
carries the whole current list, not a change: how many are stopped, then up to 64 entries of owner uuid (an object,
or the scene for a scene script), class name, method and the first line of the message, each string bounded. The
server sends it to the joined connections when the list changes, an empty one included, at most four times a second,
and a joiner is sent the same list after its snapshot when it is not empty (`ScriptFaultFeed.h`). It is not
droppable: a later one follows only if the list changes again. Exception text is held to the server log's rule: only an
authorized editor of an edit-mode server gets the method and message (`mayReadScriptFaultText`), everyone else
gets them empty. A view replaces its list with each one (`ScriptFaultView`), whatever scene it shows, and forgets
it with the connection. How a fault is raised and dropped is in
[scripting.md](scripting.md#stopped-scripts).

Every snapshot is sent for a `net::SnapshotReason` that `broadcastSnapshot` requires of its caller, and `ServerApp`
records its payload size (without the type byte the traffic counters add), build time and recipients in a 32-entry
`net::SnapshotLog`; the stats line reports the largest since the previous line.

The join reply (edit status, snapshot, scene status) and the `playerSlot` answer are likewise unicast to
the joiner via `NetServer::sendTo`. A connection is answered on its first join only; a repeat join is ignored
and logged once per connection (`planJoin` in `ServerPolicy.h`). An `editComponent` a replicated view could
not apply is reported through `replication::logMissedComponentEdit` — debug for an absent object/component
(routine, since the server rebroadcasts to views that may be a round trip behind), error for a malformed or
partially applied payload (a real divergence). Some payloads are refused before anything is assigned: any
component's non-finite float, or the convex mesh collider's over-limit count or invalid hull. That refusal
throws a `RefusedPayload` from `Component.h`. The edit then reports `malformedPayload` instead of `partiallyApplied`.
(`sceneEdit` carries the prefab-instantiation op too — see [prefabs.md](prefabs.md).)

## Drawing the deltas

A delta starts with the server's fixed-step counter and the step length in seconds, so `tick * step` is its server
time. The counter advances on every planned step, stopped, paused and dropped ones included. A view refuses a step outside
(0, 1] seconds or a tick above 2^48 before applying any entry.

The client and the editor feed each delta to a `TransformInterpolator` (`data/TransformInterpolator.{h,cpp}`), which
keeps a short sample buffer per moving object and each frame writes the local transforms as of a delay behind its
estimate of server time (`interpolationSettings`, default 60 ms). Every object of a view is drawn at that one time,
the player's own included, since there is no prediction. The estimate is the smoothed difference between local time
and server time, dropped on a snapshot or a status change. The render time follows it by running up to 10% fast or
25% slow. When three updates in a row that brought a delta find the render time already past it, the server has lost
time: the render time moves back to the delay behind that delta. It runs backwards only then and when the server's
time restarts.

- Position and scale blend linearly, rotation along the shorter arc. A value that did not change, and the newest
  value once reached, is written exactly as received.
- Samples of one object up to 200 ms apart blend straight across. After a longer gap the object was at rest: it is
  held until one tick before the new sample.
- A move of more than 5 units that implies more than 500 units per second is a teleport and jumps.
- With no newer sample the last one is held. Nothing is extrapolated.
- While the scene is stopped, and with a delay of 0, deltas apply on arrival.

Anything else that changes state wins at once. Before applying any other message a view calls `beforeApply`, which
writes the newest received values, so that a reparent or a removal computes world placements as the server did.
The next frame writes the delayed ones back, and further messages before it cost nothing. A snapshot, a status change and a transform `editComponent` also drop
the samples. So does any other write to a `Transform` (a reparent, an inspector or gizmo edit), found by
`getLocalUpdateID`. The editor also writes the newest values (`settle`) before its input handling and panels, and
before the terrain brush and a drop while the left button is down, so no edit starts from a delayed value. Short of
a release, it writes a `ConstantMotion` there only for the selected objects, the ones edits act on. The gizmo
hits and draws its handles where the object is drawn, and settles when a drag starts, taking its start values then, and on each frame of the drag.

## Constant motion

A `ConstantMotion` component moves its owner by time alone. It holds authored values only: `spin`, `velocity`,
`period` and `repeat`. On the server, `ConstantMotionRunner` writes each owner's pose ahead of the scripts, and
views compute the same pose, so `packStateDelta` leaves those writes out.

`constantMotionPose` (`data/objects/ConstantMotionPose.{h,cpp}`) is the one function both use. It takes a segment
(start tick, base pose, `spin`, `velocity`, `period`, `repeat`) and the elapsed seconds, in closed form and in
double precision. The server owns the segments and compares each transform with what it last wrote:

- A position something else wrote restarts the travel from there.
- A rotation turns the base and keeps the travel's phase, so `period` and `repeat` still apply.
- A scale restarts nothing.
- A changed component value starts a segment from the current pose.

Pause holds the pose and resume moves every start tick by the paused time. Ticks count dropped steps, so after a
server stall the motion is where the clock says. An object that owns a `RigidBody` is not moved. A child of one
is, so a wheel can spin on a physics car.

### Segments on views

`motionSegments` (`data/MotionSegments.{h,cpp}`) is a batch of segments, each naming its object by its short id.
It goes to joined views when a segment is new or changes, ahead of that tick's delta, and every current one goes
to a connection after its snapshot and id table. It is self-contained, so a view never applies new values to an
old base.

- A view keeps each object's current segment and those yet to start (`ViewMotion`, beside the interpolator, at
  most 64), and switches when the render time reaches the next one's start tick. Before the first start the deltas
  draw the object. A snapshot or a stopped scene drops every segment.
- The batch that follows a snapshot carries the server's tick. Its segments are not drawn for an earlier one, so a
  view holds the snapshot's pose until its delayed render time catches up.
- A view drops the segments of an object it no longer has, and those received before a reparent, whose poses are in
  the old parent's space. A new parent makes the server send a new segment.
- `settle()` writes each motion at the newest server time, as it does for delta-drawn objects.
- The editor holds an object's motion for a gizmo drag or an Inspector `Transform` gesture, and after its own
  `Transform` edit until the server's echo and the delta after it are on screen. A `ConstantMotion` value being
  dragged is not held, so it previews live.
- Motion is drawn at most 100 ms (`maxMotionLead`) past the newest delta, so a stalled server stops the movers. A
  lost connection drops every segment (`stopMotion`).
- An ending no newer than a delta already applied to its object is not drawn over it.
- A segment with no spin and no velocity ends the motion: the component was removed or zeroed, the object gained
  a `RigidBody`, or something keeps writing over it. The transform is in a delta, which draws it from there.
- While something writes a position or rotation, no segment is sent and ordinary deltas carry the object. A
  segment follows once it has been left alone for 200 ms (`quietSeconds`), so a writer that skips ticks costs no
  segment a write.
- A write that leaves the segment as it is (a scale) goes out in a delta. The view keeps blending it under the
  motion's pose.
- A paused view computes nothing. It holds the pose the resume or pause snapshot gave it.

## Scene script previews

A `previewSceneScript` message (`data/ScenePreviewWire.{h,cpp}`) asks the server to keep one scene script's preview
up to date for that connection, or to stop. It names the scene, the class and optionally a time from 0 to 1; with no
time the script's `previewStart` is followed. A connection holds at most one, the latest request winning. The server
honors it only on an `--edit` server, from a joined editor (`mayPreviewSceneScript`). It is not a mutation message:
a preview changes no project data, arms no checksum and reaches no other connection.

The answer is a `scenePreview` to that connection alone: `shown` with the time and the components the script changed,
`failed`, or `ended`. A preview runs when its request is new or changed, after any edit (`noteProjectEdit`) and after
every snapshot the connection is sent, since that rebuilds its view; at most once per fixed step of wall time per
connection (`ScenePreviewRequests`), and after that loop iteration's own broadcasts. Only the current scene is
previewed, only while it is stopped and only for a class it carries. A Play, a scene switch and a project load end
every preview with `ended`, as does a run that finds one of those conditions gone. A `failed` preview is kept and
retried at the next run; a disconnect drops one silently.

## Replayed edits

The server applies a `sceneEdit` first. When every op in it is one of `renameObject`, `addObject`, `removeObject`,
`removeSubtree`, `restoreObject`, `reparentObject`, `reorderObject`, `addComponent`, `removeComponent`, or a `batch`
of only these, it then broadcasts the edit to every connection, the sender included, instead of a snapshot
(`data/EditBroadcast.{h,cpp}`). Each view applies it with the same `applySceneEdit`. The message sits in the same
ordered stream as every other, so all views apply edits in the server's order and two editors converge.

`planSceneEdit` decides this before the edit is applied. It also gives an `addObject` that names no `"uuid"` one,
so every view creates the object under the server's uuid. A replayable op must produce the same result on a view as
on the server. Transforms rewritten while the scene runs are computed from a view's last `stateDelta`, and the next
one corrects them.

A script's field values come from the server's live instance, so the server follows the edit with one
`editComponent` for each script the edit added, the whole of a restored subtree included. It attaches added scripts
and stops removed ones itself, as a snapshot would. A view that cannot replay an edit logs an error: it has diverged,
and the [drift check](#drift-checksums) repairs it.

A view cannot replay `duplicateObject` or `instantiatePrefab`: a descendant's derived uuid that is already taken is
replaced by a random one. The server broadcasts the result instead: a `restoreObject` of each new subtree at its
parent and sibling index, the script field values already in the body. While the scene runs, an
`objectComponentsChanged` follows for each, because a serialized body holds authored values and views show live ones.
A batch of only these two ops goes out as one batch of restores.

The four scene script ops are replayed too, applied to the view's scene. The server syncs its scripts first. An
added script is followed by a `setSceneScriptFields` holding its instance's fields. An accepted
`setSceneScriptFields` is sent back with the values the instance took, which may differ from the ones requested.

Every other object edit is answered with a snapshot: a batch that mixes creating ops with other ops, a created name
that is not valid UTF-8, and created objects over 32 MiB as JSON. The editor sends no mixed batch.

An accepted `addAsset`, `renameAsset`, `setModelSkeleton` or `removeAsset` for any asset but a terrain goes back to
every connection too
(`data/AssetBroadcast.{h,cpp}`). An add carries the record the registry kept, which can have an older uuid than
the request (a saved-over prefab) or another name (a scene), and an added scene carries its whole content. A view
replaces whatever it holds under that uuid or name, so the editor that applied the edit first converges too. The
server takes a snapshot instead for a terrain (which the snapshot reconciles with its volume), a refusal, and an
edit after which the compiled script classes change other `Script` records (`syncScriptClassAssets`). A
`loadScene` naming a removed scene is answered with a snapshot, because its sender had already switched.

## Drift checksums

Views apply a stream of incremental messages, so an edit server checks that they still agree with it. After an
applied `editComponent`, `sceneEdit` or asset change, `ChecksumSchedule` waits for 2 seconds without another edit (at
most 10 seconds from the first unchecked one), broadcasts a `projectChecksum` and sends a second one 2 seconds later.
A quiet project, and so a play server, sends nothing.

`projectChecksum` (`data/ProjectChecksum.h`) is a 64-bit FNV-1a over the asset records as `AssetRegistry::pack` sends
them, every scene sorted by uuid (scene scripts, object tree in order, components by packed type, object scripts)
and the current scene. The message carries its scope. `structure`, used while the scene is running or paused, holds
no component or script field values. `values`, used while it is stopped, adds each component's `pack` bytes and the
script fields. Every scene is hashed in the message's scope. Terrain chunks and palettes are not covered.

A component must pack the same bytes after `unpack`, or every view of it reads as drifted
(`ProjectChecksumTest` checks each registered one). Script fields are compared by value instead of by text: sorted by
name, numbers at float precision, `-0` as `0`. An object name is read up to its first NUL, as `Object::pack` sends
it; other names are read whole.

A view computes its own checksum when the message is handled. `DriftDetector` asks for a `snapshotRequest` after two
mismatches in a row, since an editor applies its own edits before the server has them; an edit the editor sent since
the last mismatch, or a particle effect preview it has not sent yet, starts the count over. When the requested
snapshot does not cure the mismatch, the view stops asking until a checksum matches or a snapshot arrives for another
reason. An edit server answers a joined connection alone, with the snapshot (`SnapshotReason::viewResync`) and the
scene status, at most once per 5 seconds (`SnapshotRequestLimiter`); extra requests are dropped and logged once per
connection. A play server ignores them.

## Structural sceneEdit ops

`sceneEdit` also carries two ops for undo and for cut and paste: `removeSubtree` deletes an object and its whole
subtree immediately, promoting nothing, unlike `removeObject` (which promotes the removed object's
children to its own parent in the same call - `applyStructuralEdit`'s `removeObject` branch calls
`ObjectManager::deleteObjectsMarkedForDeletion` itself rather than waiting for the next tick, the way a
script-driven destroy does); `restoreObject` rebuilds a subtree from an inline serialized body under a
parent at a sibling index, and is the one structural op that **preserves the body's uuids** rather than
reassigning them, because the undo history (`data/edits/EditCommand.h`) already names the removed
subtree's objects by those uuids. `restoreObject` also takes an optional `"adopt"` list, each entry naming
a still-live uuid, the sibling index it should hold under the restored object, and its own recorded local
Transform blob — undo of a `removeObject`, which needs to reclaim the still-live children
`deleteObjectsMarkedForDeletion` promoted to the removed object's own parent back under it in the same
atomic op (the body alone cannot carry them back: their uuids are already live, which the body-walk
collision check would refuse; the same check refuses a nil uuid anywhere in the body). The op validates the adopt entries before it changes the scene: it resolves
each uuid to a live object and checks its current parent against `restoreObject`'s own target parent,
checks for a repeated uuid or one the body itself already names, and computes the combined depth (the
body's own height, or one more than the tallest adopted subtree when any are given) - a mismatch, a
duplicate, or a combined depth that would exceed `maxObjectDepth` is refused rather than applied. On apply,
each named child is detached from that parent's list before the restored object is inserted (so its own index reads
against the list with the adoptees already removed, exactly the pre-removal list), then reattached under
it at its recorded index with its recorded Transform reloaded; a `restoreSubtree` failure after that point
puts the detached children back where they were before returning `failed`. The
three `sceneEdit` ops that create an object (`addObject`, `duplicateObject`, `instantiatePrefab`) may carry
a client-chosen `"uuid"` for what they create; the server honors it and picks its own when the field is
absent. A named uuid also fixes the uuids of the new object's descendants
(see [undo-redo.md](undo-redo.md)). A uuid that does not parse is a `malformedEdit`; the nil uuid, or one
already in use, is
`rejected` with the scene untouched (a `restoreObject` body is held to the same rule for every uuid it
carries, root or descendant). It exists so the sender knows which object its own edit produced -
the undo history records the reverse edit against that uuid.
A `duplicateObject` made while the scene runs seeds the copy's live values from the source's live values
(`ObjectManager.cpp`'s `copyLiveValues`, through each component's `pack`/`unpack`; scripts excluded; components with no live/authored split are simply copied) and leaves the
copy's authored values equal to the source's, since stop discards runtime objects and authored values are what saves.
`reparentObject` rewrites the moved object's local transform after reattaching so its world placement is
unchanged (inverting that composition: the world offset is taken into the parent's frame and divided by its scale), and `ObjectManager::deleteObjectsMarkedForDeletion` applies the same `objects/WorldPlacement.h`
helper to the children of a deleted object as they move up a level (and promotes them into the deleted
object's own slot, preserving their relative order, rather than appending them after whatever already
followed it there).
`reorderObject` is `reparentObject`'s drop-BETWEEN-siblings counterpart: it carries a sibling index
alongside the (optional) parent, so an object can land at a specific position rather than at the end of
the list, and covers both a same-parent reorder and a move-to-a-different-parent-at-an-index in the one op.
The index is read against the target list **after** the object is removed from wherever it sits now; an
index past that list's end is `rejected` rather than clamped, and so is one that would cycle or leave the
object exactly where it already was. `Object::addChild`/`ObjectManager::addObjectToRoot` each have an
index-taking overload (clamping to the list's size) that both `reorderObject` and `restoreObject` build on.
`sceneEdit` also carries a `batch` op: `{ "op": "batch", "ops": [...] }`, a list of other ops (a nested
`batch` is refused as malformed) applied atomically - `applySceneEdit` dry-runs every op in order against a scratch copy
of the scene (`ObjectManager::makeScratchCopy`, an independent copy sharing uuids and tree shape, wired to
no `SceneManager`/replication/scripts) and only applies them for real, in order, if every one of them
would have; one message, one `applySceneEdit` call, one broadcast or snapshot. It is how the editor's multi-object
delete/duplicate ([undo-redo.md](undo-redo.md)) becomes one atomic edit instead of N separate round trips.
After a batch's last op, the joints and `[ObjectReference]` script fields (struct members and list elements
included) of its duplicates that name an object duplicated by another op are moved to that object's copy (`data/objects/DuplicateReferences.h`). It needs nothing
on the wire: only the authority replays `duplicateObject`, and views receive the finished bodies. Undo removes the
copies, and redo sends the same batch, so it makes the same references.
`sceneEdit` also carries four scene script ops (`addSceneScript`, `removeSceneScript`, `reorderSceneScript`,
`setSceneScriptFields`), keyed by class name. `ServerApp::handleSceneEdit` routes them to
`replication::applySceneScriptEdit` (`data/scenes/SceneScriptEdits`), which changes the current scene's script
list. `applySceneEdit` refuses them, so a batch holding one is malformed.

## Asset mutations

The asset mutations (`addAsset`/`renameAsset`/`setModelSkeleton`/`removeAsset`, built/packed in
`data/Replication.{h,cpp}`, applied by `AssetRegistry`) all follow the **local-apply-then-send** shape: the editor
mutates its own registry for instant feedback, then sends the op and the server answers it
([Replayed edits](#replayed-edits)). **Rename is display-only for the file assets and prefabs** — a `renameAsset` sets an optional `AssetRecord::displayName` override (threaded
through `serialize`/`loadFromJSON`/`pack`/`unpack` like every other field); the file on disk and `path` (the
registry key, and the name-key for prefabs/scenes) are untouched by it. **A scene rename changes the scene's
real name** — the op's `displayName` is the new name, `applyRenameAsset` sets it on the `SceneAsset` and re-keys
the scene's registry record. It is refused (the function returns false,
nothing changes, the server reports it and still re-snapshots, both
[rate limited](apps.md#bad-client-messages)) for an unknown uuid, a scene record with no
`SceneAsset`, or a name `replication::isSceneNameAvailable` rejects: blank, or the registry path key of any other
record (another scene, a prefab, a model, texture or sound path) or another scene's name. The editor's name field asks
that same function, so the UI and the server agree. Renaming to the current name is a successful no-op.
**`setModelSkeleton`** sets the skeleton a model names
([animation.md](animation.md#asset-records)). It is refused for an unknown uuid, a record that is no model, or a
skeleton that is neither nil nor a skeleton record. **Delete succeeds and references
dangle** — `removeAsset` drops the record; `GpuAssetCache`/`AssetRegistry` lookups already null-tolerate a
missing uuid so referencing slots just show "None" in the inspector and the viewport draws the missing-asset
placeholder (a magenta and black checker; see `GpuAssetCache::getDrawnObject`). The editor warns before
deleting by scanning its replicated scenes + prefab bodies for the uuid ("referenced by N objects", `editor/AssetReferences.{h,cpp}`, headless); no server-side refusal or
cascade exists (a known gap, not yet scheduled). The skeletons, clips, ragdolls and blend spaces that go with a model
or skeleton are one
`removeAsset` each from the editor ([animation.md](animation.md#asset-records)). A Scene record is regenerated from the `SceneManager` on every
snapshot, so a display override on it would not survive; that is why a scene rename changes the name itself and a
scene delete removes the scene from the `SceneManager`. Undoing a delete re-adds the whole
record, rename override included — the `addAsset` payload carries an optional `displayName`.
**Deleting a scene** removes it from the `SceneManager` first (`SceneManager::removeScene`) and drops the
registry record only if that succeeded, because the record would otherwise come back with the next
snapshot. `removeScene` refuses (false, nothing changed) the loaded scene, the only scene of the project,
and any scene while the run status is not stopped, because Stop discards the play-session history that
holds the undo. The server logs a refused removal; the editor checks its own status and active scene first
and sends nothing. The objects and scene scripts of the scene go with it. Undo re-adds it: the recorded
`removeAsset` carries `SceneAsset::serialize()` as its body, and the undo `addAsset` hands that body back
so `applyAddAsset` rebuilds the scene under its own uuid with its objects (uuids preserved) and scripts. A
body that does not parse or load adds nothing, and so does a scene add for a uuid the `SceneManager`
already holds. A scene add whose name another scene or any registry path key (a prefab, say) already holds is
renamed with a " (N)" suffix, and so is a scene loaded from a snapshot or file. Any other add (prefab, model,
texture, audio, script) whose key belongs to a record of a different type is refused instead, with a warning
(`applyAddAsset` returns false and the server logs the refusal); a same-type prefab, particle effect, physics material, skeleton, clip, ragdoll
or blend space updates its body.
A reason is logged by `applyAddAsset` itself, or handed to the caller's `RefusalLog` when it passes one, as the server
does ([apps.md](apps.md#bad-client-messages)). `applyAddAsset` also refuses, with a reason, a record `refuseAddedAssetReason` rejects: a nil uuid; a
`name` or `displayName` over `maxAssetNameLength` (256) bytes; a model, texture, audio, script or terrain whose path
is empty, absolute (a leading slash or backslash, a drive letter) or climbs out with `..` (a script with a
`className` may have no path); a prefab whose body is not a JSON object with a `name` string and `components` and
`scripts` arrays; a `particleEffect` whose body `ParticleEffect::loadFromJSON` rejects (clamping is not a rejection); a
`physicsMaterial` whose body `PhysicsMaterial::loadFromJSON` rejects.
Loading a project from disk keeps its own rules and does not run this check, so a record loaded
under the looser rules (an absolute or legacy path, an over-long name) cannot be restored by undoing its deletion,
which the server would refuse. `commandForAddAsset` records nothing for a refused record, so a refused add never
reaches the undo stack.
The history is cleared when the
active scene changes, and a new scene becomes active, so the `targetActive` refusal on undoing a scene add is a
defensive guard, not a common path.
The Assets panel also creates scenes, scripts and empty prefabs.
It offers them from a "+" button and an empty-space context menu, not only the menu bar.
Each prefills a unique default name (`AssetNaming.h`).
The panel refuses a taken script name, and a taken scene or prefab name.
Scenes, prefabs, particle effects, physics materials, skeletons, clips, ragdolls and blend spaces share one name
space, because the registry keys them by path.
A sound is a file-backed record like a texture: a uuid and a project-relative path, with the wire type `audio` and an
`audio` array in the project file, which an older project may lack. Nothing decodes it.
A particle effect is a name-keyed record like a prefab, with its JSON body inline and the wire type `particleEffect`; `AssetRegistry::particleEffect(uuid)` returns the parsed effect, cached against the body string. Projects save effects in a `particleEffects` array beside `prefabs`, and the snapshot carries them with the other flat assets. A project record whose effect body no longer loads is refused on load and so dropped on the next save, the same as a prefab.
A physics material is carried the same way, with the wire type `physicsMaterial` and a `physicsMaterials` array, and
its body is refused rather than clamped when a value is out of range.
Skeletons, animation clips, ragdolls and blend spaces are carried the same way (wire types `skeleton`,
`animationClip`, `ragdoll` and `blendSpace`), a snapshot writing every skeleton before any clip or ragdoll; their ids
and refusals are in [animation.md](animation.md#asset-records).

## Project identity

A snapshot ends with a project load id: the server mints one at startup and takes the editor's on each
`loadProject`. An editor that sees another editor's load (`ProjectLoadTracker.h`) drops its save file and
project folder, so the next Save asks for one. The tracker resets on every connect.
The snapshot then carries a project fingerprint: a 64-bit hash of the project file the server loaded from
disk and the index of each terrain under its root (`fingerprintProject` in `ProjectFingerprint.h`, so different terrain
is a different project), zero for the built-in project or one an editor sent.
On the first snapshot of a connection, `ProjectIdentityCheck.h` compares it with the fingerprint of the
editor's own `--project` file and drops the save target on a mismatch, with a warning.
This catches `--host` against a server started on another project.
After any editor's `loadProject` the server reports zero, and line endings that differ across machines read as a
mismatch; both only drop the save target.
A server the editor spawned is trusted, and an editor with no `--project` has nothing to drop.

## Script-driven structural changes

Runtime structural changes from a *script* (spawn/destroy) take a third path: lightweight
`objectSpawned` (one packed `Object`) / `objectDestroyed` (a uuid) messages the client splices into/out of
its scene incrementally — kept off the full-snapshot path so frequent spawning stays cheap. A destroyed subtree
is one `objectDestroyed` per object, children first, since applying one moves that object's children up a level.
Build/apply live in `data/Replication.{h,cpp}`; a late joiner still gets the objects via the normal join snapshot.

A script's `World.setParent` is sent as the editor's replayed `reparentObject` `sceneEdit`, one per move, in the order
made (`replication::applyReplayedEdit` on the view). A spawn not yet sent is packed before each move, so a view holds
the tree the move was made on. After the tick's spawns, each moved object's `Transform` follows as an `editComponent`,
since a view's replay keeps the world transform of its own, possibly older, values. All of this goes ahead of the
`stateDelta`, whose local transforms are relative to the new parent. A spawn packed ahead of a move is also resent
whole as `objectComponentsChanged`. No object is packed whole while a move is unsent, since a view reconciles
children only among an object's current ones. So when a scene event handler moves something, the same call sends
another round (moves, spawns, transforms, destroys, events) before the changed objects. Handlers run in at most
`maxStructuralHandlerRounds` (4) rounds. Moves made by the last one are sent without running handlers, and the
spawn and destroy events still owed wait for the next call.
The join, playerSlot, sceneStatus and editStatus payloads are built and parsed there too
(`replication::buildJoin`/`parseJoinNonce`, `buildPlayerSlot`/`parsePlayerSlot`,
`buildSceneStatus`/`parseSceneStatus`, `buildEditStatus`/`parseEditStatus`); each parser returns nullopt on a
truncated payload, and `parseSceneStatus` also on a status byte that is not a `SceneStatus`.
