# Library reference

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

## ECS3DLog

`ECS3DLog` — a central log sink: `LogLevel`/`LogCategory` (+ `toString`), `LogEntry`, the `LogSink` interface,
`ConsoleSink` (stdout/stderr, today's behavior), `RingBufferSink` (recent entries for the editor's console
panel), `RemoteLogSink` (a bounded queue a server drains to forward its log to editor connections over the wire
— see [logging.md](logging.md)), `FileSink` (UTC-timestamped lines to a file, truncated per run), `LogFilter`
(level/category toggles + a case-insensitive text search over a `LogEntry`, headless so it is testable without
ImGui) and `formatEntry` (the shared `[level][category] message` rendering, prefixed with the time of day, used
by the panel and its copy button), and the process-wide `Log` facade; `ConsoleWindow`'s `openConsoleWindow`
allocates and attaches a console for GUI (graphical user interface) subsystem apps; `UserDataDirectory`'s
`userDataDirectory`/`defaultLogFile` resolve the per-user, per-machine directory (settings and logs live there),
and an overload takes the environment lookup so tests need not touch the real environment; `LogSetup`'s
`addFileSinkFromArguments` registers an app's `FileSink` from its command line, in a per-instance log slot
(`LogSlot`'s `acquireLogSlot`) unless `--log-file` is given. Depends on nothing but the standard
library and, on Windows, the console API (for `openConsoleWindow`). Apps register a `ConsoleSink` and a `FileSink`
at startup.

## ECS3DSettings

`ECS3DSettings` — `SettingsStore`, per-user editor and client preferences on disk (in the directory `ECS3DLog`'s
`userDataDirectory` resolves). A write stages through a uniquely named `<file>.<hex>.tmp` (`uniqueTemporaryPath`, shared
with `RecentProjects`), and first re-reads the file and overlays only the keys this process set or cleared since it
last loaded or wrote, so two processes on one file keep each other's keys and the later writer wins a key both
changed. The merge is not atomic across processes (writes within a few ms can still lose a key), a key holding an
object or array is replaced whole, the merged disk state is adopted in memory even if the move then fails (changed
keys are kept for the retry), and a file unreadable at write time is moved aside to `.bad` as at load. The library also holds `Keybinds` (`KeyChord`/`parseChord`/`formatChord`, the `EditorAction`
catalogue, and the bijective `KeybindTable`) - the headless keybind model, the numeric key/mod values of GLFW
(the windowing library) spelled out as literals so this library still depends on nothing but json and ECS3DLog -
`EditorCameraSettings` (clamped get/set for the editor viewport's free-fly camera speed, applied to
`vke::Camera::setSpeed`), `EditorViewportSettings` (the viewport grid's show/hide preference, default shown),
`ClientDisplaySettings` (the client's fullscreen preference, kept in its own `client-settings.json`),
`FramePacingSettings` (vsync and the frame rate cap under separate client and editor keys, the cap clamped on read
and write, `0` unlimited; the `resolve*` helpers let a command-line flag override for one launch without
persisting; the client keys live in `client-settings.json`, the editor keys in `settings.json`),
`EditorLayoutSettings` (the ImGui ini text under `editor.layout.imgui`, plus `hasDockLayout`, which decides whether
a saved string holds a dock tree),
`EditorGizmoSettings` (clamped get/set for the viewport gizmo's snap toggle and translate/rotate/scale step
sizes; returns plain values rather than a `gizmo::Snap`, which keeps settings below the editor lib in the
dependency direction under Build System), `EditorTerrainSettings` (per-tool brush radius, strength and falloff under
`editor.terrain.<tool>.radius|strength|falloff`, plus the last tool under `editor.terrain.tool`; every value is
clamped on read and write, see [terrain.md](terrain.md#terrain-mode-and-the-brush)), and `RecentProjects`
(the recent-projects list the editor and the
launcher share; headless, schema in `source/libs/settings/RecentProjects.md`). **Not** project data: see
Development Principles.

## ECS3DData

`ECS3DData` — the foundation. Component **data** (Transform, RigidBody, ModelRenderer, LightRenderer (a `LightType` of point, spot or directional, plus a `range` where 0 is unbounded and unattenuated and a `shadowDistance` that only directional lights read; a file with the old `isSpotlight` flag and no `lightType` still loads), Colliders
(box, sphere, capsule and cylinder; their cached bounds, support geometry and box frame key on `Transform::getWorldUpdateID`,
which also moves when an ancestor does or the object is reparented, plus `Collider::getGeometryRevision` for the
collider's own fields; a convex mesh collider also holds sim-filled caches: face outlines, world face normals and faces, and its local mass distribution, which the sim carries to the world through the collider's world matrix), Script, PlayerController, Camera, HingeJoint, FixedJoint, ParticleEmitter) - whose float and
vec3 setters ignore non-finite input, since a non-finite float saves as json null and makes the file unreadable -
`Transform`'s world getters compose with the parent as `parentWorld * local` (position through the parent's
turn and scale, orientation by quaternion with the `RotationConvention.h` Euler mapping every system shares,
scale component-wise; a child box collider's rotation composes through the parent while its position offset
stays world-axis) - `Object`/`ObjectManager`, scenes (a `SceneAsset` also carries an ordered list of scene
scripts - `Script` data entries, at most one per class - that saves, packs and is restored on stop with the
object tree), `collisions/ConvexHull.h`/`QuickHull.h` (the headless 3D Quickhull behind `buildConvexHull`, which
rebuilds a hull over `maxConvexHullVertices` from the vertices furthest along that many Fibonacci-sphere
directions, and refuses any input `HullVerification.h` cannot verify as a closed convex hull; the face type and
plane math are `HullFace.h`, the starting tetrahedron search `InitialSimplex.h`, all in `namespace hull`),
`ProjectOrigin` (the headless template rules: `isTemplateProject`, `untitledTitle`, `defaultSaveFolder`,
`saveActsAsSaveAs`), `AssetRegistry` (incl. prefab and particle effect bodies), `ComponentRegistry`, `ProjectFingerprint`
(`fingerprintBytes`/`fingerprintProjectFile`, the 64-bit Fowler-Noll-Vo 1a content hash a snapshot carries to
name the server's project), `ProjectPaths` (headless `locateProject` - a `--project` folder or `.ecs3d` file to
its project file and root - and `resolveAssetPath`), `ProjectSerializer` (JSON file save/load - a load that
fails names the scene and the object it choked on) / `ProjectPacker` (binary wire snapshot), `Replication`,
`PlayerSlots` (`PlayerSlotTable`, the connection-to-slot bookkeeping, plus
`playerSlotsInScene`/`findPlayerCamera`), `edits/` (`EditCommand`/`EditHistory` — the undo/redo stack —
`HistoryScope` (which scene the history was recorded against), `PlaySessionHistory` (the authored/play-session
history swap), and `RecordEdits`, which derives the command for an edit the editor is about to send from its
pre-edit replicated view; see [undo-redo.md](undo-redo.md)), and `scenes/SceneScriptEdits` (the scene script
list's `sceneEdit` op builders and apply). `templates/TemplateManifest`
(`parseTemplateManifest`/`loadTemplateManifest`, the headless `template.json` parser). A `CapsuleCollider`
points along local +Y, and its `height` is the total height including both caps. Its radius scales with the
larger of the object's x and z scale, and its half-height with y. A `CylinderCollider` is a solid cylinder along
local +Y (`radius` default 0.5, full `height` default 1, scaled the same way) with a cached `CylinderSupport`.
`CollisionSystem` collides it with every other shape through GJK/EPA and scene queries hit it exactly (see
physics.md). The editor adds one through Add Component and edits its position, rotation, radius and height
in the inspector (the same handler shape as the capsule), and its outline gizmo is placed by `CylinderGizmo.h`.

A `HingeJoint` joins its owner's rigid body to the body of `connectedObject` (a uuid, nil for a fixed point in the world); it holds an `anchor` (owner-local, default zero), a normalized owner-local `axis` (default +X; a zero or non-finite axis is ignored by the setter and refused by `unpack`), `collideConnected` (default false), `bearingDamping` (per second, clamped to at least zero, default zero) and an angle limit: `limitsEnabled` (default false) with `lowerLimit` and `upperLimit` in degrees (defaults -45 and 45), each clamped to [-180, 180] by its setter, which does not reorder the pair, and refused by `unpack` when non-finite. It is data only: the solver lives in `ECS3DSim`, and it is not yet script-bound. `Object::getComponent` never inherits a joint from the parent. `ObjectManager::reassignUUIDs` (instantiate and duplicate) rewrites a joint whose `connectedObject` names an object inside the copied tree to that object's new uuid, matching uuids by their parsed value, and keeps a reference to an object outside it; a duplicate made while the scene runs applies the same mapping to the copy's live `connectedObject`. In `loadFromJSON`, a malformed `connectedObject` string throws `RefusedPayload` before anything is assigned, while a non-bool `collideConnected` or `limitsEnabled` throws a json type_error part way through, as in `RigidBody`; non-finite vectors and floats are dropped by their setters.

A `FixedJoint` welds its owner's rigid body to the body of `connectedObject` (nil for the world): it holds only `connectedObject` and `collideConnected` (default false), with no anchor or axis because every degree of freedom is locked. It is data only, not yet script-bound, and follows `HingeJoint`'s `connectedObject` parsing, refusal and `reassignUUIDs` remapping rules.

A `ParticleEmitter` puts a particle effect on its owner and is data only (the renderer plays it, see `ParticleBridge`). It holds the `effect` uuid (nil for none, saved as an empty string), `playOnStart` (default true), `playing` (default true), `restartSequence` (an unsigned counter that `restart()` increments and that wraps at its maximum), `speed` (default 1, clamped to 0..10, non-finite input ignored) and `destroyWhenFinished` (default false). `playing` is runtime state: the file format does not carry it (`serialize` omits it and `loadFromJSON` ignores a `playing` key from an older file), and while the component is stopped `setPlayOnStart` also sets the authored `playing`, so a scene, or an emitter added to or spawned into a running scene, starts playing as `playOnStart` says. The wire does carry `playing` (`pack` writes the live value), so a running object's snapshot keeps the server's live value across `Object::unpack`'s stop and restart. Like the joints it is not yet script-bound and has no inspector. `loadFromJSON` parses every key before assigning: a malformed `effect` or a wrongly typed `playOnStart`, `destroyWhenFinished` or `restartSequence` (or one out of the uint32 range) throws `RefusedPayload` and changes nothing, while a non-number or out-of-range `speed` is ignored or clamped, as for every float setter. `unpack` refuses a non-finite `speed`.

`particles/ParticleEffect` is the plain data of a particle effect (up to `ParticleEffect::maxLayers` `ParticleLayer`s: emission, shape, over-life curves, forces and look) with its JSON codec. `serialize` writes `{"version": 1, "layers": [...]}`; `loadFromJSON` clamps every value into the bounds named on `ParticleLayer`, replaces non-finite or wrong-typed input with the default, drops extra layers, bursts and keys, sorts keys by time, and reports each change as a warning string. It returns nullopt unless the body is an object with a non-empty `layers` array. `finiteDuration` is the time until a non-looping effect has finished.

`terrain/` holds the sparse signed-distance terrain volume and everything that moves it: the store, operations, files,
messages and streaming. It is described in [terrain.md](terrain.md).
**No Vulkan, no ImGui.**

## ECS3DRender

`ECS3DRender` — `RenderSystem` (draws models/lights, pick feedback, outlines of selected objects and collider
gizmos via `Renderer3D::renderOutline`, colored by the headless `OutlineColors.h`, the editor-only light gizmo -
a camera-facing, constant-screen-size billboard per `LightRenderer` drawn through `drawLightGizmos` and pickable
like a model, whose orientation/size math is the headless `Billboard.h` (with `LightGizmoVisibility.h` deciding
when it is drawn) - drives `vke::Camera` and the `vke::View` it is given from the scene's active `Camera` component, and
reports that same view back through `viewParams` - the view matrix + fov/near/far the editor's viewport
transform gizmo builds its `gizmo::View` from), `GridVisibility.h` (headless `shouldShowGrid`: the editor grid
shows only when the preference is on and the View is free-fly; `RenderSystem::setGridVisible` applies it each
frame, and the client hides the grid), `GpuAssetCache` (UUID → `vke` GPU objects, incl. the per-owner light
gizmo and the collider gizmo. The collider gizmo takes a part index, so a shape drawn from several meshes keeps
one render object per part, and `trimColliderGizmo` releases parts a shape no longer needs. A capsule is a
cylinder (`models/cylinder.glb`) plus two end spheres, placed by the headless `CapsuleGizmo.h`. A cylinder is the same
mesh alone, placed at its world center by `CylinderGizmo.h`. A convex mesh
collider's hull gets its own per-owner model that `createModel` builds from the hull's triangles through the
headless `HullGizmoMesh.h`, flat-shaded and outlined like the box gizmo, rebuilt and the old model released only
when the hull's content changes, and released when the object stops drawing a hull gizmo. All parts share one
outline color so the outline mask merges them; the collider gizmo's shared mesh and texture, and the model and
texture assets that `getModel`/`getTexture` resolve by uuid, and only a record of that type (keyed by asset
uuid, logged by path), load once through the headless `SharedAssetLoads.h`, which logs a throwing load once and
remembers it, since the engine's loaders throw rather than return null; `getModel` and `getTexture` then
return null, which every caller tolerates. `SharedAssetLoads::failures()` keeps each failed
load's key, label and reason (`drain` drops them), and `GpuAssetCache::failedAssets()` lists the project's failed
models and textures whose record is still registered, through the headless `FailedAssetList.h`; the editor's Project
Errors panel shows them. `getRenderObject` alone fills a slot it cannot resolve
with a placeholder from the headless `MissingAssetFallback.h`: the magenta and black `missing_texture.png`, and for a
missing model the `missing_model.glb` cube wearing that texture. Both are built-in files loaded once and kept across
project resets, and are never registered in a project. A missing asset is logged once per uuid, and an entry showing
a placeholder is rebuilt when the real asset resolves, so an undone delete draws on the next frame), `InputCapture`,
`ThumbnailImage` (headless letterbox resize and PNG encode for project thumbnails, via stb_image_write; nothing calls
it yet). `RenderSystem` gathers each object's render components in one pass over its component map through the
headless `RenderComponents.h`, and prunes its per-uuid caches only when the set of drawn uuids changes, which the
headless `LiveObjectTracker.h` detects with an order-independent signature. A model's render object gets its
position, scale and rotation pushed only when `Transform::getWorldUpdateID` differs from the last push, which the
headless `TransformPushGate.h` remembers per cached render object, so a rebuilt render object is always pushed.

`ParticlePlayback.h` is the headless per-emitter playback state machine: each frame it turns the emitter, the scene
status and the editor preview controls into create/restart/destroy/emit/advance/draw actions. `ParticlePlaybackTest`
enforces its rules.

`ParticleBridge` (owned by `RenderSystem`, run from `variableUpdate` before the frame is rendered) carries those actions
out. For each object with a Transform and a `ParticleEmitter` it keeps a `ParticlePlayback`, the effect body the
systems were built from and one `vke::ParticleSystem` per effect layer, drawn under the object's world matrix. The
systems are seeded from the object uuid and layer index, so an object's random sequence is repeatable (frame deltas are wall time, so runs still differ). A re-registered
effect body (a new `AssetRegistry::particleEffect` pointer) updates the systems in place with `setDescription` when the
layer count is unchanged, keeping live particles, and rebuilds them otherwise. An applied asset reset (`GpuAssetCache::getResetCount` changed) re-describes every system so each fetches its texture again. A layer's sprite comes from
`GpuAssetCache::getTexture`; a missing one draws the engine's soft sprite. Entries of objects that were not seen this
frame are dropped, which retires their buffers once no frame in flight uses them. A failed create or `setDescription`
is logged once per object and effect body and leaves that emitter without an instance. The wall time between updates
is clamped to 0.25 s so a hitch does not fast-forward effects. `RenderSystem::setParticleFrame` carries the scene
status and the editor flags; `RenderSystem::setSceneViewMask` sets the views every scene submission is drawn in (all by
default), and `drawIsolatedParticleEffect` plays one extra instance at the origin in the views of its own mask, which the
editor's Particle Preview panel uses with the headless `OrbitCamera.h`; the client tracks the server's status from its `sceneStatus` messages.

`ParticleDescription.h` maps a `ParticleLayer` to the renderer's `vke::ParticleEmitterDescription` without Vulkan: angles
and rotation go from degrees to radians, the layer's half box extents become the renderer's full box size, `gravity` is scaled by `worldUnitsPerMeter` so 1 falls like a rigid body, an empty
`colorOverLife` becomes a white gradient fading to transparent (the renderer's empty gradient is opaque white), a
negative speed becomes zero, and bursts that start at or after the duration, or have no particles, are dropped. The
result passes `vke::findParticleEmitterProblems` for every layer `ParticleEffect::loadFromJSON` can produce, so the
bridge does not see a validation throw for a loaded effect. `ParticleDescriptionTest` checks the mapping and that
guarantee; the bridge itself needs a device and is not unit tested.

A `Terrain` component is drawn through the engine's volume surface, fed by the headless surface feed and palette
binding. The bridge, its bounds rules, materials, picking and open sides are in [terrain.md](terrain.md#rendering).
Depends on `ECS3DData` +
`VulkanEngine`.
