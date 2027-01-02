# Scripting runtime

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

## Runtime model, input and fields

`ScriptSystem` drives `ScriptBridge` (C# gameplay scripts) through the `ScriptRuntime` seam.
`ScriptEngine` implements it over `ManagedHost`. `ScriptSystem` is handed a factory for the runtime and does
not include the CLR host, so the suite links it and tests it against a fake. Native
`bindings/` expose Transform/RigidBody/InputUtils/World/Collider to C# via fn-ptr structs; each fn-ptr struct is
mirrored by a C# `[StructLayout(Sequential)]` struct and registered through `Bridge` (add new fields at
the **end** of both to keep the layout matched). `BindingContext` is the bridge from the static, C-ABI (application binary interface)
bindings back to the server's live scene: `ScriptSystem` points it at the current `ObjectManager` each
tick. The headless server has no GLFW window, so input is networked: clients send `inputState` (built by
`replication::buildInputState`, parsed by `replication::parseInputState` in `data/Replication.{h,cpp}`,
like every other wire payload), the server writes it into `InputState`, and `InputUtilsBindings` reads it
back for scripts. Input is
**per-player**: the transport tags each inbound message with a stable connection id (`NetServer::poll`'s
`senderId`, from a monotonic id the C# backends assign); `ServerApp` binds each connection to a **player
slot** on join (freed on disconnect via a transport disconnect callback + `NetServer::takeDisconnected`),
and `InputState` is keyed by that slot. A script reads *its own* player through `ScriptBase.input`
(`PlayerInput`), which resolves `object → PlayerController.playerSlot → InputState[slot]`; the global
`InputUtils` stays a player-agnostic aggregate. `PlayerController` is an ordinary replicated data
component (slot is editable + serialized), so possession is visible to the editor and to clients — the
hook the camera uses to pick "whose view" (see [camera-and-input.md](camera-and-input.md)). Mouse delta and scroll
accumulate between fixed ticks and are reset by `InputState::clearMouseDeltas()`. Key and mouse button presses and
releases (`wasPressedThisTick`, `mouseButtonPressed`) are counted as messages arrive, so a tap between two ticks reads
as pressed and released on that tick. `commitInputEdges()` consumes one of each per tick, and further ones wait for
later ticks. A tick that runs no scripts discards them (`discardInputEdges()`). Forces
requested from a script are buffered on the `RigidBody` data (pending-force queue) and drained by
`PhysicsSystem`, keeping `scripting` independent of `sim`. Each carries a `ForceMode` (`RigidBody.h`,
mirrored by ScriptBridge's `ForceMode`) that says its units: a force is newtons and an acceleration meters per
second squared, each acting for the tick's `dt` the way gravity does (scaled by
`PhysicsSystem::unitsPerMeter * dt * dt`, so an acceleration of minus the body's gravity holds it up at any tick
length); an impulse is newton-seconds and a velocity change is meters per second, scaled by `unitsPerMeter * dt`; a
force and an impulse are divided by the mass. A script's linear velocity is meters per second everywhere:
`getVelocity` and `setVelocity` convert at the binding with the fixed step `ScriptSystem::fixedUpdate` hands
`BindingContext::setStepSeconds` each tick (the server's 1/50 s before the first tick), while the body stores world
units per tick. Angular velocity stays in degrees per second. `PlayerScript` steers with velocity changes, so its
movement does not depend on its mass. A script written for the older per-tick velocity API, including a project-local
copy of `PlayerScript.cs`, must drop its manual `dt` and give velocities in meters per second; field values tuned in
world units per second divide by 5. Five conventions worth inheriting: (1) reaching
another object's component is a **`tryGet`** (`World.tryGetTransform(uuid, out t)` → false when
absent/destroyed; it does not throw in the tick loop) — future component wrappers follow this; (2) a binding
that mutates scene structure can't touch the net layer, so it **buffers the change on `BindingContext`**
and the app drains + replicates it after the tick (see the spawn/destroy path in [replication.md](replication.md)).
Spawning is also deferred a level lower, in `ObjectManager` itself: `ScriptSystem`'s update, start,
stop and attach loops range over `getAllObjects()` and run script code inside the loop, so `addObject` cannot
append straight to that live vector without risking a reallocation mid-iteration. `ScriptSystem` holds an
`ObjectManager::ScriptPassGuard` around each of those loops; while one is alive, `addObject` queues the new
object instead (still immediately parented/started/`getObjectByUUID`-able) and `flushPendingAdditions`
splices it into `m_allObjects`/`m_objects` once the pass ends - called from `ServerApp::
broadcastStructuralChanges` at the same point `deleteObjectsMarkedForDeletion` drains a removal, so a
script-spawned object joins the scene the same way a script-destroyed one leaves it: after the pass, not
mid-iteration. The spawn bindings refuse while the `ObjectManager` is not started (a stopped scene; a paused
one stays started), so a constructor or `stop()` on a stopped scene cannot add to the authored tree;
(3) **sim→script events cross at the app, as plain data.** `CollisionSystem` records each tick's colliding
pairs and diffs them into enter/stay/exit uuid-pair lists; after the collision pass `ServerApp` walks them with
`gatherCollisionEvents` (`CollisionEventFeed.h`), which keeps the pairs with scripts and measures `contactOf` only for
a solid enter or stay that a script on either object reads (`ScriptSystem::needsContact`, see
[Per-tick calls](#per-tick-calls)), all before any handler runs, and hands each to
`ScriptSystem::dispatchCollisionEvent` with its `CollisionContact` (`ECS3DData`, seen from the first object; the other
gets the normal and impulse negated), which only the instances that read it get. A solid
pair calls `onCollisionEnter/Stay(Collision)`, whose default calls the `string` form, and `onCollisionExit(string)`;
a trigger pair calls `onTriggerEnter/Stay/Exit(string)`, whose defaults call the `onCollision*(string)` forms. This is
the same "buffer plain data, let the app carry it" shape as pending forces, so `sim` does not link `scripting`.
Dispatch returns before any object lookup for an object with no attached script, so contacts
between unscripted bodies cost nothing. A finished animation crosses the same way: after the collision events
`ServerApp` hands each of `AnimationSystem::finished()` to `ScriptSystem::dispatchAnimationFinished`, which calls
`onAnimationFinished`; (4) **sim→script *queries* cross by function-pointer injection.** Query behavior stays in a
`sim` system (`SceneQueries`: rays, shape casts and overlaps; the ignored object's same-body colliders are skipped too, but a
descendant with a rigid body of its own is not, and trigger colliders are skipped unless the script passes
`includeTriggers`), and `ServerApp` injects its statics into
`BindingContext` (`setRaycast`/`setOverlapSphere`/`setShapeQueries`) at startup; the `World` bindings call through them. The
injected signatures use only shared types (`ObjectManager`/`glm`/`uuid`), so no library learns the other —
the pattern to reuse for any future sim query exposed to scripts; (5) **a read-only script binding for
data the object doesn't own outright** follows the same `Transform`/`RigidBody` shape even when nothing
mutates it: `CameraBindings` (`getDirection`/`has`) lets `PlayerScript` read its own `Camera` component so
movement can be relative to wherever the camera actually faces, degrading to the forward default
`(0,0,-1)` when the object has none — the same "safe missing-component" convention as `tryGet`, just
without the `tryGet` ceremony since `ScriptBase` constructs one for the script's own object (like
`transform`/`rigidBody`/`input`). `bindings/BindingCoverage.h` holds a table of every `ComponentType`
against bound/notYetBound/nativeOnly; a new enumerator with no row fails the build, so adding a component
without deciding its scripting story can't go unnoticed. A script's exposed fields are those its class and its
base classes declare, up to the engine's own base types. The most derived exposed field of a name hides the
others, even when its type is unsupported. A Script field entry may carry a `displayName`, the
`[ExposeToEditor]` label the Inspector shows; a bare attribute shows the field name.
It may also carry `"asset"` set to prefab, model, texture, particleEffect, audio, physicsMaterial or animationClip,
from `[PrefabReference]`, `[ModelReference]`, `[TextureReference]`, `[ParticleEffectReference]`, `[AudioReference]`,
`[PhysicsMaterialReference]` or `[AnimationClipReference]` (subclasses of `AssetReferenceAttribute`) on a string field. The Inspector and the Scene
Scripts panel draw that as that type's `AssetSlot`, and the value stays the uuid string. A `vector3` field marked `[Color]` carries `"color": true` the same way, and both draw it as a color picker;
its value stays the three floats. A string field marked `[ObjectReference]`, with no asset attribute, carries
`"object": true`: its value is the uuid of an object of the scene, `""` for none. Duplicating and instantiating an
object tree move a marked value that names an object of the tree to its copy (`data/ScriptObjectReferences.h`, which
walks list elements and struct members too, as the project checks do). Uuid text in an unmarked field is left as it is,
as is a value naming an object outside the tree, unless one edit duplicates both
([replication.md](replication.md#structural-sceneedit-ops)). The project check holds a marked value to the objects of its scene. Script field edits are
validated (`ScriptFieldEdit.h`) against the instance's exposed fields before any setter runs; a mismatched field is
refused with a warning (handed to the server's `RefusalLog` for an editor's edit, see
[apps.md](apps.md#bad-client-messages)) and does not fault the script. Exposed fields may be float, int, bool, string,
vector2, vector3, enum, struct or list. float, int, bool, string and vector3 have a `getField*`/`setField*` export each, and a string
crosses as 8-bit Unicode text that the native side frees with `freeString`. Every other type crosses as
JSON text through `getFieldJson`/`setFieldJson`, converted by `ScriptFieldJson.cs`, which a new type should use too.
A vector2 is `[x, y]`. An enum is its member's name, with the names in declared order under `options`, so a saved
value survives reordering. Of two names for one value only the one it reads back as is listed, though a saved value
may use either; a value with no member reads as its number in text. `[Flags]` enums are not supported. An
unknown name is refused by the bridge with a warning and the field keeps its value. `TryConvertFieldValue` takes a string only for a string field and refuses one for
every other type, and the Inspector draws a string field as a text box.

A `T[]` or `List<T>` of a single-value type or a struct is a `list` (`ScriptFieldComposite.cs`), described by
`element`; a `[Serializable]` struct or class with at least one public single-value field is a `struct`, described by
`fields`. Each description has the keys a field entry has, so the same code reads it. Lists do not nest, and a struct
holds no list or struct. The value is a JSON array or object. A write builds the whole new value before assigning it:
one refused element refuses the field, a member the JSON leaves out keeps the live value, and a list holds at most
1024 elements (`maxScriptListElements`). An edit assigns a new list or object, and only when the value differs, so a
script should read it from the field rather than keep it. `ScriptFieldEdit.h` checks the value against the
instance's description, never the edit's. Floats in these values are widened to double, because undo compares values
exactly. A member's `[FormerName]` is applied by the bridge.

An edit is refused whole. A saved value restored on attach or reload (`setSavedFieldJson`) falls back part by part: a
member or element that no longer fits keeps its default, with a warning that names it.

A NaN or infinite number is written as null. The Inspector does not edit a float, vector or color that holds one: it
shows the finite parts as text and "not finite" for the others, with a Reset button that writes 0, or the nearest
bound of a range, over those and keeps the rest. A multi-selection that differs there has no button, and its edits
never copy a null part to another object. Read back, each null number
keeps what the instance holds there (the C# default on attach) and the rest is written, with no refusal: a top-level
float, a part of a vector, a member or an element alike. So an edit that puts null back, such as an undo, does not make
the instance's number non-finite again. A scene script's stored field takes the value read back at once; an object
script's shows the null until the next snapshot reads the instance. Undo and redo therefore let a recorded null match
any number.

A written list takes the live elements over (`ScriptListMatch.cs`), so that what the Inspector does not show stays with
its element: each takes an element of equal content, at the same index first, else the one still left at its index.

A field entry may also carry `min` and `max` (`[Range]` on a float or int field), `tooltip`, `header` and `hidden`.
A saved entry starts from the bridge's description of the field, so a new descriptive key needs no native change to
be stored, only the attribute, `ProjectChecker::checkScriptField`'s list and whatever reads it. The range only limits
the Inspector. `[FormerName]` is the one thing not stored: `ScriptSystem` uses it to write a saved or edited value
under an old name to the renamed field (`renameFormerFields`), unless the new name has a value too.

## Script asset records

The server derives Script asset records for compiled classes, and `serialize` skips them. Before each snapshot and
after each non-terrain asset edit, `ServerApp::syncScriptAssets` syncs the records with
`ScriptRuntime::scriptClassNames` (`syncScriptClassAssets`). Every record of a compiled class takes its
`scriptKind`, "scene" or "object", so each picker skips the other's classes; a class with no record gets a pathless
one, with a uuid derived from the name. A record also takes `hasPreview`: a `SceneScript` that overrides `preview`,
itself or by inheritance. Like `scriptKind` it crosses snapshots and the drift checksum and is not saved, so a view
knows which classes it can ask to preview (see [replication.md](replication.md#scene-script-previews)). Once a
compile has succeeded, a pathless record of a class that stopped compiling is removed. A record whose class compiles
cannot be deleted in the Assets inspector, since the next sync would restore it. A later Script record naming the
same class, such as the new-script action's, merges into the existing one and fills in the path.

## Compilation and hot reload

A call to an obsolete member is logged as a warning with its file and line, at most ten per compile; other
compiler warnings are logged at info.

Scripts compile optimized by default. The server's `--debug-scripts` flag compiles them unoptimized instead, for
stepping through them in a debugger. The mode goes to the bridge's `init` and holds for every later reload, and the
compile log line names it ("(optimized)" or "(debug)"). Both modes emit a portable PDB that is loaded with the
assembly, so a faulting script's logged stack trace names its source file and line. Optimized code can be inlined, and
an inlined helper has no frame of its own. The editor passes the flag to the
server it spawns when its "Debug scripts" preference is on; the client never passes it.

Measured on a headless server with a scene script that compares 300 points with each other every tick (Windows,
best of 300 ticks, two runs per mode): 0.30 and 0.37 ms optimized, 2.5 and 2.8 ms debug.

A hot reload compiles before swapping (`reloadScripts` reports whether it did), so a compile error leaves the previous scripts running and `ScriptSystem` keeps its attachments; a missing or empty script directory still unloads them.
A project's own scripts, `<project root>/scripts/**/*.cs`, compile together with the built-in
`scripts/UserScripts` into one script assembly, at startup, on every hot reload and when a project load rebuilds the
script system.
`scripting::scriptDirectories` (`ScriptDirectories.h`) builds the list, built-in first, and `ServerApp` creates
its `ScriptSystem` after locating the project so it can pass the root.
The bridge's `init` takes the list as one string joined with newlines, and `ScriptSystem` polls every listed
directory for changes. A project without a `scripts` folder is normal and silent.
Files under `bin`, `obj` and dot-folders are skipped, so an IDE project there cannot inject generated sources.
A class declared in both a project script and a built-in script is a compile error naming both files.
An editor that spawned its server sends the opened project's root after the packed project in `loadProject`
(`appendProjectScriptRoot`), and the server rebuilds its `ScriptSystem` with the new directories when the root
changed. Only a server spawned with `--ephemeral` accepts the root, and only an absolute one; a server reached with
`--host` keeps its own root, since it cannot read the editor's folder. The rebuild compiles before the load's snapshot,
so the tick blocks for the compile. Save As to a new folder (and the first Save of a template) sends a `projectRoot`
message (`buildProjectRoot`) instead, under the same acceptance rules. The server applies it at once when its scene is
stopped; otherwise it keeps it pending (`m_pendingScriptRoot`) and applies it when the scene next stops, since a rebuild
drops the live script instances. Either way the rebuild is followed by a `scriptReload` snapshot. A `loadProject`
supersedes a pending root.
`ScriptSystem::pollScriptChanges(scene, dt)` makes the same throttled check for a scene that is not ticking:
`ServerApp` calls it every `run()` iteration on an edit-mode server whose scene is stopped (a paused scene is
left alone). After a successful reload it attaches the scene's scripts without starting them and reads their
fields back, then the server re-snapshots, so a new or edited script's exposed fields reach the Inspector before Play.
Two script classes that share a simple name fail the compile, with a message naming their files. The runtime finds
scripts by that name, so this holds across namespaces too; the parts of one `partial` class count as one class.

## Instance lifetime

A Script whose class cannot be instantiated (missing, failed compile, throwing constructor) is warned about
once and left unattached until the next hot reload or until its Script component is replaced (a stop
rebuild or scene switch), which retries it and warns again if it still fails. Field read-back skips a
missing or faulted instance, and discards a read that faulted it, so the saved values are kept in place
of defaults. `LogBindings` gives scripts `Log.trace/debug/
info/warn/error` through `ECS3DLog` under `LogCategory::script`, registered first in `registerBindings` so
everything the bridge itself logs afterwards - init, hot-reload, compilation - already has a binding to
write through. Scripts get `after`/`every` timers on `ScriptBase` (`Scheduler.cs`), ticked by the bridge's fixed update
inside the script's fault gate, so a throwing callback faults the script (see [Exceptions](#exceptions)). Time
advances only on fixed ticks (a paused or stopped scene freezes them). Timers belong to the script instance, so a
detach or hot reload drops them, and `every` skips missed intervals instead of catching up.
Instance lifetime tracks the live component set in both directions: a Script added to a
running scene is attached and started by the next tick, and the mirror image holds too - a script removed
mid-run (or whose object is destroyed) is stopped and detached by an orphan sweep, checked on every tick and after
every scene edit. The sweep matches by component identity, not by (uuid, class) key, so a re-added script of the
same class gets a fresh instance rather than inheriting the stale one.

The object sweep does nothing while `ObjectManager::structureRevision` and the manager are those it last swept. A
new way to remove or replace a script, or to change a class name or uuid, has to move that revision
(`ObjectManager::noteStructureChange`), or its instance is never detached.

`World.spawnPrefab` creates the instances of the spawned subtree before it returns, and writes their saved fields.
The spawning script can reach them with `World.tryGetScript`, set fields and call methods. Their `start()` runs on
their next pass, before their first `variableUpdate` or `fixedUpdate`. Every script pass of `ScriptSystem` installs
a `BindingContext::SpawnAttachScope` for this, except the `onSceneUnloading` dispatch and `stop()`, whose spawns get
no instances. The hot-reload check runs outside it, since the runtime is iterating its instances while it stops
them. A spawned object is still in `getPendingAdditions()`, so the orphan sweep, the field sync and `stop()` cover
that list too. Constructors that spawn are attached at most 8 spawns deep; deeper ones attach on their next pass.

## Per-tick calls

An instance gets `fixedUpdate` and `variableUpdate` calls only when it needs them, so a script that overrides neither
and has no timer costs no managed transition per tick. It needs `variableUpdate` when its class, or a base class below
`ScriptBase` or `SceneScript`, overrides it. It needs `fixedUpdate` when that is overridden in the same sense, or while
it has a timer, since the fixed update drives the timers. `start`, `stop` and events are unaffected.

The same report says which contact data an instance reads. It reads an enter's or a stay's when it overrides the
`Collision` form of that callback; any other instance gets the event without it, and a pair no script reads it for is
not measured.

Attaching an instance gives it an integer handle (`ScriptInstanceHandle`), which the two per-tick calls take instead
of the uuid and class name. A handle is never reused, so one that outlives its instance does nothing. The bridge
(`TickHandles.cs`) reports each handle's needs through `ScriptTickBindings` as they change: on attach, when the first
timer is added or the last one goes, and on a fault or detach, which leave it needing nothing. The report is
immediate, so a timer scheduled on an instance the pass has not reached yet ticks in that same pass. `ScriptSystem`
asks `ScriptRuntime::needsTick` as it visits each instance.

`ScriptTickBenchmarkTest.cpp` (disabled) times `ScriptSystem` over idle scripts against the fake runtime.

## Exceptions

A throw from script code ends in `Bridge.HandleThrow`, which adds the instance to the faulted set: it is skipped
until a detach or reload, apart from `stop()`. A class with `[ContinueAfterException]` (inherited) is not added.
`ExceptionContinuation` logs those throws, the first per instance and method at once and then at most one per 5
seconds with the number dropped in between. All event handlers count as one method. The count is only written by a
later throw. It holds types and instances weakly, so nothing needs clearing on a detach or reload. Such a script
stays healthy, so its fields are still read back. A throw while reading them is always a fault, or defaults would
replace the stored values.

A constructor has no instance yet, so a throwing one is always a fault. Timer callbacks are handled one at a time
inside `Scheduler.tick`: for an opted-in script the remaining timers and `fixedUpdate` still run, and for any other
the exception leaves `fixedUpdate` and faults the script. `ScriptSystem` marks a script started before it calls
`start()`, so a `start()` that threw is not retried.

## Stopped scripts

A throw that stops an instance (see [Exceptions](#exceptions)) is logged by the bridge and reported through
`ScriptFaultBindings` (`ScriptFaults.cs`), and `ScriptSystem::currentFaults` holds one entry per (owner, class).
An entry drops when its instance detaches, when the script is tried again, when its Script component leaves the
scene, and all of them when the scripts stop or a reload replaces them. Both also forget the failed attaches, so a
script that could not be instantiated is tried again and listed again. A constructor that throws on a stopped
scene is reported there too, since an edit-mode server attaches scripts without starting them. A throwing preview
reports nothing: it runs on a temporary instance. The views are told as described in
[replication.md](replication.md).

## Scene scripts

A scene can carry scripts of its own (`SceneAsset::getScripts`), written as a `SceneScript`: a managed sibling of
`ScriptBase` under a shared `ScriptInstance` base that holds the lifecycle virtuals, the `after`/`every` timers and
the `subscribe`/`publish` events. It has no object, so no per-object components and no collision callbacks.
Its managed instance is keyed by the scene's uuid and class name and created through `attachSceneScript`, which
instantiates only a `SceneScript` type, the mirror of `attachScript`, which instantiates only a `ScriptBase`.
Object lookups return object scripts only. The `SceneAsset` overloads of `ScriptSystem` drive both kinds in a fixed order: scene scripts start before
object scripts, run `variableUpdate` and `fixedUpdate` before them each tick in list order, and stop after them.
Scene scripts keep their own attached, started and unresolved bookkeeping and their own orphan sweep, matched by
component identity. The object sweep leaves scene scripts alone, and a rebuilt entry from `SceneAsset::stop()` gets a
fresh instance. `ServerApp` calls only the scene overloads. A scene script that cannot be instantiated, including a
class that is not a `SceneScript`, is warned about once and keeps its saved field values.
`ScriptSystem` calls the managed `stop()` of an object or scene script only if it was started. One that was
attached and never started is just detached. A hot reload stops every instance.
A `SceneScript` also gets scene-wide virtuals (`onSceneLoaded`, `onSceneUnloading`, `onObjectSpawned`,
`onObjectDestroyed`, `onPlayerJoined`, `onPlayerLeft`) through `ScriptSystem::dispatchSceneEvent`, which reaches
only started scene scripts. `start(scene)` delivers loaded, and `stop(scene)` delivers unloading before any
`stop()`. `ServerApp` adds one `onPlayerJoined` per bound slot after loaded. While the scene is not stopped,
`ServerApp` reports spawns and destroys from the script buffers and from a before/after uuid diff
(`SceneObjectDiff.h`) around each editor `sceneEdit`. It reports player joins, leaves and possession switches as
they happen. A scene script started mid-run misses `onSceneLoaded` and the start-time joins. It reads the players
already in from `World.getPlayerSlots()`, which `ServerApp` answers from its slot table through the query it injects
into `BindingContext`. The table changes before each join or leave event, so the list matches the event. Joins are
not replayed, since a script such as `PlayerSpawnManager` acts on each one. A failed project load
that restarts the scene delivers unloading then loaded again. Handler spawns stay pending until `ServerApp` flushes
them right after each out-of-tick dispatch, and a stop discards what unloading handlers buffered. A
`setSceneScriptFields` edit is pushed to the live instance before it is sent back, since the server reads instance
values back.

`ScriptSystem::previewSceneScript` (`ScenePreview.h`) runs one scene script's `preview(time)` on a stopped scene and
returns the components it changed. It copies the scene with `makeScratchCopy` and, inside a
`BindingContext::PreviewScope`, points the bindings at the copy with empty buffers, so nothing the script does is
drained, replicated or left on the authored scene. The managed side runs it on a fresh, unregistered instance with the
attached one's exposed values (a struct or class is copied one level deep, so a reference-type field the Inspector
does not show, such as a list inside it, is shared with the attached script), so it has no timers or subscriptions, and a throw does not fault the script: it is
logged once until a preview succeeds or the script is replaced. The changes are the recorded component edits plus
every `Transform` whose update id moved. A started scene has no preview.

World refuses spawns and sounds on the copy, which is never started, and its terrain has no volume, so queries miss
it. Static fields and published events are not undone. Each preview is a new instance, so a message a script reports
once per instance repeats.

## Changing scenes

`World.loadScene(name, carriedObjects...)` asks for another scene of the project while the game runs. The binding
only records the request on `BindingContext` (the last one in a tick wins) and finds the scene through the query
`ServerApp` injects, so an unknown name is refused there and then. `ServerApp::run` skips the frame's remaining fixed
steps after a step that left a request, replicates that step's structural changes, and then switches
(`ServerAppScenes.cpp`). A request made while the scene is paused waits for the resume.

The switch stops the old scene's scripts (`onSceneUnloading` first), takes the carried objects out
(`scenes/SceneCarry.h`), resets the old scene to its authored state, starts the target and places the carried
objects in it, then snapshots and starts the target's scripts. Asking for the current scene restarts it. A carried
object travels with its subtree to the root of the new scene, where it was in the world, and replaces whatever there
holds one of its uuids, with that object's children, carried or not. It is the same `Object`, so its components keep
their live values, and `ScriptSystem::stop(scene, carriedRoots)` leaves its script instances attached and started:
fields, timers, subscriptions and cursor-lock wishes stay, and neither `stop()` nor a second `start()` runs.
Preloaded sounds are dropped with the old scene, carried scripts' included.

What travels is settled after `onSceneUnloading`, so what that handler moves under a carried object goes along and
what it moves out or destroys is stopped and left. An object destroyed by a `stop()` does not travel either.

Physics starts over in the new scene. Contact history is dropped, so a carried script gets no collision exit for
what it was touching and a new enter for what it touches there, and a carried hinge joint takes its angle at the
change as its new zero. Terrain dug during the run is put back on an edit server. A play server keeps it, so
restarting a scene there does not refill it.

A scene started this way is a runtime one. Stop discards the carried objects with everything else the run made and,
on an edit server, returns to the scene Play was pressed in. Views get a stopped scene status ahead of the snapshot,
so they drop the old scene's sounds, and an editor its play history.

## Structural operations from scripts

`World.setObjectName(uuid, name)` renames a live object at once, refusing an unknown or marked-for-deletion object
or an empty name. It replicates through the same deduped `objectComponentsChanged` resync as the component ops
below, since `Object::pack`/`unpack` carry the name.
`World.destroy(uuid)` marks the object's whole subtree, children before their parent, and records one destroy for
each object it newly marks. The order matters because the deletion pass moves the children of whatever it removes up
a level. `World.destroy(uuid, keepChildren: true)` marks the object alone, so its children move up and stay. The
editor's Delete also keeps children.
`World.getParent`, `getChildren` (sibling order) and `findChild` read the tree. `findChild` checks an object's direct
children before any of their descendants, then each child's subtree in turn.
`World.setParent(uuid, parentUuid[, keepWorldTransform])` moves an object with its subtree to the end of the new
parent's children, `""` being the scene root, through `ObjectManager::moveObject`, which the editor's
`reparentObject` op uses too. It keeps the world transform unless told otherwise (a rotated child under a
non-uniform scale is only approximated, as in the editor). It refuses, with a warning, a stopped scene, an unknown or
marked-for-deletion object or parent, a loop and a tree past `maxObjectDepth`; the parent the object already has is
accepted and changes nothing. The move applies at once, which is safe mid-pass because script loops range over the
flat object list and a move changes only the root list and child lists, never that one. It is runtime state: stopping
the scene restores the authored tree.
A moved object is treated as an authored child is. A `RigidBody` of its own stays its own, simulates on under the
parent (gravity still moves it) and is carried by the parent's movement. A collider with no body of its own joins the
body above it. To hold a dynamic object still, a script has to turn its gravity off and zero its velocity.
`World.spawnEffect(effectUuid, position[, rotation])` spawns an object named after the effect with a `ParticleEmitter`
that has `destroyWhenFinished` on, through the same `objectSpawned` path as `spawnPrefab` and with the same refusals
(scene stopped, uuid not a `ParticleEffect` whose body loads). `ParticleLifetimeSystem` (sim, ticked by `ServerApp`
after the script events) marks it for deletion once the effect's finite duration plus a short grace has elapsed from
its play start, and records the destroy so it replicates like a script destroy. A looping effect never finishes.
`World.playSound(clipUuid, position, volume = 1, group = Effects)` plays an audio asset once on every joined client,
and `World.playSoundFor(playerSlot, ...)` only for the player holding that slot. Overloads of both also take
`minDistance`, `maxDistance` and `pitch`. Neither spawns anything, so neither
is a structural operation or can be stopped; see [replication.md](replication.md).
`World.preloadSound(clipUuid)` has every client load a clip before it is first played
([audio.md](audio.md#preloading)).
`ComponentOpsBindings` (`World.hasComponent`/`addComponent`/`removeComponent`/`getComponentTypes`) gives
scripts generic access to an object's component set, keyed by the same `ComponentRegistry` type-name
strings unpack/loadFromJSON use ("RigidBody", "Box", "Sphere", ...) rather than `ComponentType`'s packed
enum value: that value is the wire discriminator, assigned by enumerator order, so a name the managed side
looked up independently could drift from what the native side actually packs. Transform is refused by
add/remove (structural - every other system assumes an object has exactly one) but still queryable; Script
is excluded everywhere (adding one needs a class name this API does not take). An object already marked
for deletion this tick (`ObjectManager::isMarkedForDeletion`) refuses both too, since it is due to leave the
scene in the same tick's `deleteObjectsMarkedForDeletion` pass, after the structural broadcast that would
otherwise carry the change - a client would only see the deletion, not the change made just ahead of it.
add/remove apply to the object immediately - unlike `World.spawnObject`,
`Object::addComponent`/`removeComponent` for a non-Script type only ever touch the object's component map and the
manager's per-type lists. `ScriptSystem`'s `fixedUpdate`/`variableUpdate` loops (which range over the
`ObjectManager`'s object list and each object's `m_scripts` vector) read neither, so mutating one object's
components mid-pass leaves both loops' iterators alone, even for the running script's own object - so
`hasComponent` called later in the same tick already reflects it. Replication is still deferred and batched: the
changed object's uuid is
recorded on `BindingContext` (deduped, so several add/remove calls against the same object in a tick still
cost one resync), and `ServerApp::broadcastStructuralChanges` sends each changed object's current packed
subtree (`Object::pack` recurses through children) as `objectComponentsChanged` after the tick - a
client/editor finds the root by uuid and unpacks it in place, which reconciles the component set and the
children at every level against what was packed. A resync
only touches the changed object's own subtree, the same granularity `objectSpawned`/`objectDestroyed`
already use for other script-driven structural changes. Scripts can `publish`/`subscribe` named events through a
bridge-owned channel (`EventChannel`): delivery is synchronous, each handler runs under its own script's fault
gate, publishes nested deeper than 16 are refused, and only a live instance can subscribe (from `start()` on),
its subscriptions ending with it.

## Starter scripts

Example gameplay scripts live in `UserScripts/Starters/`, one public class per file.
`StarterUtils` holds their shared helpers (throttled lookup by name, `findPlayerBody`, `parseKey`, the Euler
rotation mirror of `RotationConvention.h`) and `StarterEvents` the event names and payload classes. Objects are
referenced by name, assets and prefabs by uuid string. `PlayerScript` exposes its keys as string fields
(W, A, S and D to move, Left Shift to sprint and the space bar to jump by default) that `parseKey` reads,
re-parsing when a value changes. Holding the sprint key (or Right Shift, as the arrow keys are for movement)
steers toward `m_sprintSpeed` instead of `m_topSpeed`, on the ground and in the air alike, and `m_jumpForce` is the
vertical speed a jump leaves at. `InputCapture` polls every key in the managed `Key` enum so it reaches the
server (see [camera-and-input.md](camera-and-input.md)).
