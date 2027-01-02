# Library reference

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

## ECS3DLog

`ECS3DLog` — a central log sink: `LogLevel`/`LogCategory` (+ `toString`), `LogEntry`, the `LogSink` interface,
`ConsoleSink` (stdout/stderr, today's behavior), `RingBufferSink` (recent entries for the editor's console
panel), `RemoteLogSink` (a bounded queue a server drains to forward its log to editor connections over the wire
— see [logging.md](logging.md)), `FileSink` (UTC-timestamped lines to a file from a worker thread; `LogFileArchive`
renames and prunes earlier runs' logs), `LogFilter`
(level/category toggles + a case-insensitive text search over a `LogEntry`, headless so it is testable without
ImGui) and `formatEntry` (the shared `[level][category] message` rendering, prefixed with the time of day, used
by the panel and its copy button), the process-wide `Log` facade, `printableText` (client text made safe to quote in a line) and `RefusalLog` (refusal
reasons a caller collects instead of having them logged); `ConsoleWindow`'s `openConsoleWindow`
allocates and attaches a console for GUI (graphical user interface) subsystem apps, and its
`attachMissingOutputToConsole` points a standard output stream with no handle at the process's console (a server
spawned with only its stdin redirected); `UserDataDirectory`'s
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
`vke::Camera::setSpeed`, and its view distance, the far plane passed to `RenderSystem::setFreeFlyFarPlane`),
`EditorViewportSettings` (the viewport grid's show/hide preference, default shown),
`ClientDisplaySettings` (the client's fullscreen preference, kept in its own `client-settings.json`),
`FramePacingSettings` (vsync and the frame rate cap under separate client and editor keys, the cap clamped on read
and write, `0` unlimited; the `resolve*` helpers let a command-line flag override for one launch without
persisting; the client keys live in `client-settings.json`, the editor keys in `settings.json`),
`interpolationSettings` (how far behind the server a view draws replicated transforms, under separate client and
editor keys, 0 to 250 ms, default 60),
`PostProcessingSettings` (TAA, tone mapping, exposure and bloom under separate client and editor keys, clamped on
read; by default only TAA is on. Its `ToneMap` and ranges are `ECS3DData`'s `PostProcessingRanges.h`, shared with the
`PostProcessing` component. The apps turn it into `vke::PostProcessSettings` with `render/PostProcessingConversion.h`),
`renderQualitySettings` (level of detail, its pixel error and finest model level, the largest texture and texture
compression, under `display.*` keys in the editor's `settings.json` that both apps read; numbers are clamped on read
and a texture size other than 4096, 2048 or 1024 means no limit. Level of detail and compression are on by default.
`render/RenderQualityConversion.h` turns it into `vke::LevelOfDetail`, the texture and model limits and the
compression choice. The renderer keeps the mip levels and levels of detail it makes in a cache per executable, on
Windows `%LOCALAPPDATA%\VulkanEngine\DerivedData\<executable>`, up to 4 GiB each),
`graphicsQualitySettings` (caps on what a scene asks the renderer for, under `display.*` keys in the same file:
resolution, multisampling, shadows, specular, fog, bloom, temporal anti-aliasing and particles. Choices are saved by
name; a number is clamped into its range, and an unsupported choice or an unreadable value takes the default. The
defaults are the High preset and cap nothing. A preset (Minimal, Low, Medium or High) covers these and
`renderQualitySettings` together (`Quality`); `presetOf` derives it from the values, else custom, and it is never
stored. It ignores the resolution field the mode does not read, and texture compression where the device cannot
compress. `limitPostProcessing` turns bloom and temporal anti-aliasing off where they are not allowed, after the
scene's `PostProcessing` is blended in. Both apps turn the values into renderer settings with
`render/GraphicsQualityConversion.h`),
`renderingSettings` (the rendering type, deferred, forward or ray traced, under separate client and editor keys,
deferred by default; `render/RenderingTypeConversion.h` turns it into `vke::ViewShading` and the ray tracing switch),
`audioSettings` (master, music, effects, voice and ambience volumes under separate client and editor keys, see
[audio.md](audio.md#volumes)),
`EditorLayoutSettings` (the ImGui ini text under `editor.layout.imgui`, plus `hasDockLayout`, which decides whether
a saved string holds a dock tree),
`EditorScriptSettings` (whether the editor's spawned server compiles scripts unoptimized, default off),
`EditorGizmoSettings` (clamped get/set for the viewport gizmo's snap toggle and translate/rotate/scale step
sizes; returns plain values rather than a `gizmo::Snap`, which keeps settings below the editor lib in the
dependency direction under Build System), `EditorTerrainSettings` (per-tool brush radius, strength and falloff under
`editor.terrain.<tool>.radius|strength|falloff`, plus the last tool under `editor.terrain.tool`; every value is
clamped on read and write, see [terrain.md](terrain.md#terrain-mode-and-the-brush)), and `RecentProjects`
(the recent-projects list the editor and the
launcher share; headless, schema in `source/libs/settings/RecentProjects.md`). **Not** project data: see
Development Principles.

## ECS3DData

Every new random uuid in the C++ engine and apps comes from `newUuid()` (`NewUuid.h`): one engine for the process,
seeded to its full state and locked, so any thread may call it. Script class assets are the exception: their ids
are derived from the class name.

`ECS3DData` — the foundation. Component **data** (Transform, RigidBody, ModelRenderer (with `reflectivity`, `refractivity` and `indexOfRefraction`, the last two showing only while ray tracing, plus `twoSided`, `alphaCutoff`, `textureOffset`, `textureScale` and `textureScrollSpeed`), LightRenderer (ambient, diffuse and specular linear factors, a `LightType` of point, spot or directional, plus a `range` where 0 is unbounded and unattenuated, a `shadowDistance` that only directional lights read, `castsShadows` and a `shadowSoftness` filter radius in shadow map texels; a file with the old `isSpotlight` flag and no `lightType` still loads), Colliders
(box, sphere, capsule and cylinder; their cached bounds, support geometry and box frame key on `Transform::getWorldUpdateID`,
which also moves when an ancestor does or the object is reparented, plus `Collider::getGeometryRevision` for the
collider's own fields; a convex mesh collider also holds sim-filled caches: face outlines, world face normals and faces, and its local mass distribution, which the sim carries to the world through the collider's world matrix), Script, PlayerController, Camera, HingeJoint, FixedJoint, ParticleEmitter, AudioSource, AudioListener, Animator, ConstantMotion ([replication.md](replication.md#constant-motion))) - whose float and
vec3 setters ignore non-finite input, since a non-finite float saves as json null and makes the file unreadable -
`Transform`'s world getters compose with the parent as `parentWorld * local` (position through the parent's
turn and scale, orientation by quaternion with the `RotationConvention.h` Euler mapping every system shares,
scale component-wise; a child box collider's rotation composes through the parent. A collider's position offset is
local: its world center is `position + orientation * (scale * offset)` of the object's `Transform`, the rule a hinge
anchor uses, held in `collisions/ColliderPlacement.h`) - `Object`/`ObjectManager`, scenes (a `SceneAsset` also
carries an ordered list of scene
scripts - `Script` data entries, at most one per class - that saves, packs and is restored on stop with the
object tree), `collisions/ConvexHull.h`/`QuickHull.h` (the headless 3D Quickhull behind `buildConvexHull`, which
rebuilds a hull over `maxConvexHullVertices` from the vertices furthest along that many Fibonacci-sphere
directions, and refuses any input `HullVerification.h` cannot verify as a closed convex hull; the face type and
plane math are `HullFace.h`, the starting tetrahedron search `InitialSimplex.h`, all in `namespace hull`),
`ProjectChecker` (lists what is wrong with a project document, see
[project-layout.md](project-layout.md)),
`ProjectOrigin` (the headless template rules: `isTemplateProject`, `untitledTitle`, `defaultSaveFolder`,
`saveActsAsSaveAs`), `AssetRegistry` (incl. prefab and particle effect bodies and the file-backed model, texture and audio records), `ComponentRegistry`, `ProjectFingerprint`
(`fingerprintBytes`/`fingerprintProjectFile`, the 64-bit Fowler-Noll-Vo 1a content hash a snapshot carries to
name the server's project), `ProjectPaths` (headless `locateProject` - a `--project` folder or `.ecs3d` file to
its project file and root - and `resolveAssetPath`), `FileReplacement` (`replaceFile`, which writes a
temporary file and renames it onto the target),
`ModelFileReferences` (the headless parser that lists the other files a
glTF or OBJ model names, refusing a name that leaves the model's folder), `ProjectSerializer` (JSON file save/load - a load that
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
A `StaticMeshCollider` holds a `std::shared_ptr<const TriangleMesh>`: positions and indices, a bounding volume
hierarchy over the triangles with area and per-triangle outer and convex edge flags (`TriangleEdges.h`), all in
local space and immutable, with the convex faces its triangles make up (`MeshFaces.h`). `TriangleMesh::create` returns
the live mesh of equal content if there is one. Its box is the box around the tree's root box under the collider's world
matrix. It collides as static geometry ([physics.md](physics.md#static-mesh-collider)) and scene queries find it.

`objects/LiveComponentFields.h` reads and writes single fields of a live component by their `serialize()` keys. On a
started component runtime state is left alone, and so is the authored value of a field that has a separate live value
(a field with only one value is simply overwritten). A `Transform` write goes through its setters; Scripts are refused.

`ObjectManager::getObjectByUUID` and `findObjectByName` take constant time through `objects/ObjectIndex.h`,
which covers pending additions and follows uuid and name changes. Where a uuid or name repeats, both return the
first object in `getAllObjects()` order, then in the pending additions.

`Object::findComponent<T>` is `getComponent<T>(type).get()` without the reference count, the inherited rigid body
included. The pointer holds while the object that owns the component still holds it, so a caller does not store it.
`ObjectManager::getObjectsWith` lists the objects in `getAllObjects()` that own a component under a type (not
scripts), in no particular order; adding or removing an object or component can reorder or reallocate the list, so
do neither while iterating it. `objects/ObjectOrder.h` gives that list in `getAllObjects()` order
(`objectsInListOrder`), or the first match of a depth-first walk of the tree, pending additions under listed
parents included (`firstInTreeOrder`). `ObjectManager::componentRevision` advances whenever any object gains or
loses a component other than a script, so a cache of component pointers knows to gather them again.

No component stores a non-finite float that arrives from outside. `unpack` reads the whole body and throws
`RefusedPayload` before it assigns anything. `loadFromJSON` reads floats through `ComponentFieldReader.h`. A
JSON null, or a number outside float's range, leaves the held value and logs one warning naming the object,
component and field. A vec3 is kept or replaced as a whole. Other wrongly typed values behave per component:
some throw and some are skipped. Script fields are free-form JSON and are not checked.

A `HingeJoint` joins its owner's rigid body to the body of `connectedObject` (a uuid, nil for a fixed point in the world); it holds an `anchor` (owner-local, default zero), a normalized owner-local `axis` (default +X; a zero or non-finite axis is ignored by the setter and refused by `unpack`), `collideConnected` (default false), `bearingDamping` (per second, clamped to at least zero, default zero) and an angle limit: `limitsEnabled` (default false) with `lowerLimit` and `upperLimit` in degrees (defaults -45 and 45), each clamped to [-180, 180] by its setter, which does not reorder the pair, and refused by `unpack` when non-finite. It is data only: the solver lives in `ECS3DSim`, and it is not yet script-bound. `Object::getComponent` never inherits a joint from the parent. `ObjectManager::reassignUUIDs` (instantiate and duplicate) rewrites a joint whose `connectedObject` names an object inside the copied tree to that object's new uuid, matching uuids by their parsed value, and keeps a reference to an object outside it unless one edit duplicates both ([replication.md](replication.md#structural-sceneedit-ops)); a duplicate made while the scene runs applies the same mapping to the copy's live `connectedObject`. In `loadFromJSON`, a malformed `connectedObject` string throws `RefusedPayload` before anything is assigned, while a non-bool `collideConnected` or `limitsEnabled` throws a json type_error part way through, as in `RigidBody`.

A `FixedJoint` welds its owner's rigid body to the body of `connectedObject` (nil for the world): it holds only `connectedObject` and `collideConnected` (default false), with no anchor or axis because every degree of freedom is locked. It is data only, not yet script-bound, and follows `HingeJoint`'s `connectedObject` parsing, refusal and `reassignUUIDs` remapping rules.

A `ParticleEmitter` puts a particle effect on its owner and is data only (clients play it; the design is in [particles.md](particles.md)). It holds the `effect` uuid (nil for none, saved as an empty string), `playOnStart` (default true), `playing` (default true), `restartSequence` (an unsigned counter that `restart()` increments and that wraps at its maximum), `speed` (default 1, clamped to 0..10, non-finite input ignored) and `destroyWhenFinished` (default false). `playing` is runtime state: the file format does not carry it (`serialize` omits it and `loadFromJSON` ignores a `playing` key from an older file), and while the component is stopped `setPlayOnStart` also sets the authored `playing`, so a scene, or an emitter added to or spawned into a running scene, starts playing as `playOnStart` says. The wire does carry `playing` (`pack` writes the live value), so a running object's snapshot keeps the server's live value across `Object::unpack`'s stop and restart. `loadFromJSON` parses every key before assigning: a malformed `effect` or a wrongly typed `playOnStart`, `destroyWhenFinished` or `restartSequence` (or one out of the uint32 range) throws `RefusedPayload` and changes nothing, while a non-number `speed` is ignored and an out-of-range one is clamped.

An `AudioSource` puts a sound on its owner and an `AudioListener` marks where the scene is heard from. Both are data only (the client and the editor play them, see [audio.md](audio.md)): the editor authors them (see [editor.md](editor.md)), and scripts reach their fields through `World.tryGetAudioSource` and `World.tryGetAudioListener`. A source holds the `clip` uuid (nil for none, saved as an empty string), `group` (an `AudioGroup` of `music`, `effects` (default), `voice` or `ambience`; packed as a byte and saved by name, so the list is append only), `loop` (false), `volume` (default 1, clamped to 0..1), `pitch` (default 1, clamped to 0.1..4), `spatial` (true), `minDistance` and `maxDistance` in world units (defaults 1 m and 50 m, clamped to 1 cm..10 km), and `playOnStart`, `playing`, `restartSequence` and `restart()` with `ParticleEmitter`'s rules. Each distance is stored as set and the max reads and saves as at least the min, so set order does not matter; the wire carries the max as stored, so a raised min does not overwrite it on a peer. A listener holds only `active` (true). Both validate like `ParticleEmitter`: a malformed field or unknown group is refused with `RefusedPayload` before anything is assigned, as is a non-finite float on the wire, while `loadFromJSON` keeps the held value for a float that is not a number.

An `Animator` says which animation clip its owner plays and is data only. Its fields and runtime state are in [animation.md](animation.md#animator).

An `Environment` holds the scene's sky as one `SkySettings` struct: `zenithColor`, `horizonColor` and `groundColor` with
`horizonFalloff`, one disc for a sun or a moon (`discDirection` from the eye toward it, `discColor`, `discRadius` in
degrees, `discGlow` and `discGlowFalloff`; a radius of 0 is no disc) and stars (`starIntensity`, 0 for none, and
`starDensity`). The defaults are the renderer's own sky. `setSky` clamps each field to the renderer's range and keeps the
held value for a non-finite one or a zero direction. The sky only draws: lights are set separately, and the
`DayNightCycle` starter keeps the two together. A change made while the scene runs replicates but is not saved.

It also holds the fog as one `FogSettings` struct: `color` (the share of light the fog scatters, per channel), `density`
(extinction per world unit; 0, the default, is off and costs nothing), `heightFalloff` and `baseHeight` (the density
thins above the base height), `anisotropy` (positive values glow toward the sun), `maxDistance` in world units, which
the camera's far plane also cuts, and `ambientIntensity` (the sky's light in the fog; at 1, the default, distant fog is
about as bright as the sky). `setFog` follows `setSky`'s rules. The fog is lit by the scene's lights and their shadows
and by the sky's own colors, so it darkens and tints with them, and it draws in every rendering type. A file saved
without the fog keys loads with no fog.

A `PostProcessing` holds one `PostEffects` struct: tone map, manual or automatic exposure with its EV, and bloom
(on, intensity, threshold), in the ranges of the player's settings, which it is applied over. It applies everywhere, or
with `isVolume` in a box of `volumeSize` around its object, turned with it and multiplied per axis by the absolute value
of its world scale, plus a soft border of `blendDistance` world units outside. `priority` orders overlapping ones. `setEffects` clamps each number and keeps the held value
for a non-finite one or an unknown tone map; a payload or file naming an unknown tone map is refused.

`particles/ParticleEffect` is the plain data of a particle effect (up to `ParticleEffect::maxLayers` `ParticleLayer`s: emission, shape, over-life curves, forces and look) with its JSON codec. `serialize` writes `{"version": 1, "layers": [...]}`; `loadFromJSON` clamps every value into the bounds named on `ParticleLayer`, replaces non-finite or wrong-typed input with the default, drops extra layers, bursts and keys, sorts keys by time, and reports each change as a warning string. It returns nullopt unless the body is an object with a non-empty `layers` array. `finiteDuration` is the time until a non-looping effect has finished.

`animation/` holds skeletons, animation clips and the pose math over them, described in [animation.md](animation.md).

`assets/PhysicsMaterial` is a friction and a bounciness with a strict JSON codec (a value out of range is refused, not
clamped), and `PhysicsMaterialTable` the parsed materials of a registry ([physics.md](physics.md#physics-materials)).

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
transform gizmo builds its `gizmo::View` from), `ImGuiContextAdoption.h` (`adoptImGuiContext`, which an app calls in place
of `ImGui::SetCurrentContext`: each executable links its own copy of ImGui, whose word-wrap tables only that call fills),
`GridVisibility.h` (headless `shouldShowGrid`: the editor grid
shows only when the preference is on and the View is free-fly; `RenderSystem::setGridVisible` applies it each
frame, and the client hides the grid), `GpuAssetCache` (UUID → `vke` GPU objects, incl. the per-owner light
gizmo and the collider gizmo. The collider gizmo takes a part index, so a shape drawn from several meshes keeps
one render object per part, and `trimColliderGizmo` releases parts a shape no longer needs. A capsule is a
cylinder (`models/cylinder.glb`) plus two end spheres, placed by the headless `CapsuleGizmo.h`. A cylinder is the same
mesh alone, placed at its world center by `CylinderGizmo.h`. A convex mesh
collider's hull gets its own per-owner model that `createModel` builds from the hull's triangles through the
headless `HullGizmoMesh.h`, flat-shaded and outlined like the box gizmo, rebuilt and the old model released only
when the hull's content changes, and released when the object stops drawing a hull gizmo. A static mesh collider is
outlined from its own triangles while its toggle is on or its object is highlighted: one model per `TriangleMesh`,
shared by the objects that draw it and kept while the mesh is alive, through the headless `MeshGizmoCache.h`. All
parts share one
outline color so the outline mask merges them; the collider gizmo's shared mesh and texture, and the model and
texture assets that `getModel`/`getTexture` resolve by uuid, and only a record of that type (keyed by asset
uuid, logged by path), load once through the headless `SharedAssetLoads.h`, which logs a throwing load once and
remembers it, since the engine's loaders throw rather than return null; `getModel` and `getTexture` then
return null, which every caller tolerates. `SharedAssetLoads::failures()` keeps each failed
load's key, label and reason (`drain` drops them), and `GpuAssetCache::failedAssets()` lists the project's failed
models and textures whose record is still registered, through the headless `FailedAssetList.h`; the editor's Project
Errors panel shows them. `getDrawnObject` alone fills a slot it cannot resolve
with a placeholder from the headless `MissingAssetFallback.h`: the magenta and black `missing_texture.png`, and for a
missing model the `missing_model.glb` cube wearing that texture. Both are built-in files loaded once and kept across
project resets, and are never registered in a project. A missing asset is logged once per uuid, and an entry showing
a placeholder is rebuilt when the real asset resolves, so an undone delete draws on the next frame), `InputCapture`,
`ThumbnailImage` (headless letterbox resize and PNG encode for project thumbnails, via stb_image_write; nothing calls
it yet). `TextureThumbnail.h` decodes an image file with stb_image and shrinks it to fit 128x128, keeping aspect and
alpha and never enlarging. It refuses a header over 16384 a side or 512 MB decoded. `ModelThumbnail.h` draws a
mesh in software, and `ThumbnailDecoder.h` chooses between the two by file extension and limits a model's size.
`ThumbnailStore` keeps those
thumbnails on disk under a folder the caller passes in. Each is keyed by a 128-bit hash of the source file's
bytes. A per-path index entry (size and modification time) saves reading an unchanged source again. Damaged files
are rebuilt, writes are renamed into place, the folder is held to about 256 MB by dropping the least recently
used, and an unwritable folder only means nothing is cached. `ThumbnailAtlas` gives each asset a stable 128x128
cell, with a 2 texel gutter, in 1024x1024 pages (49 cells each). `AtlasPageWriter` composes pages and writes each
change to a new TGA file on its own thread, at most four times a second per page, and removes its files when
released or destroyed. `ThumbnailWorker` makes thumbnails on 2 to 4 threads with a caller-supplied function,
newest request first, and does not retry a failure until the file changes. `TextureThumbnails` drives these for
the editor's panels (see [editor.md](editor.md#asset-thumbnails)); its only engine work, loading, releasing and
drawing a page texture, is `ThumbnailPageLoader`. `TexturePreview` holds the Inspector's one full-size copy and
uses the same loader for it.
`RenderSystem` reads each object's render components from `RenderSceneCache`, which gathers them through the
headless `RenderComponents.h` and again only when `ObjectManager::structureRevision` or `componentRevision` moves.
`ParticleBridge` reads the same cache.

`RenderSystem::variableUpdate` keeps each entry's `PreparedEntry` and submission between frames and redoes, in two
passes, only the entries that may draw differently. `EntryChanges` names those `objectJournal` noted: a moved object
with its descendants, and an object with a written `ModelRenderer` or collider render flag. `EntryRedoList` adds those
that never settle: the ones with work for the second pass, and models hidden from their owner's camera while there is a
viewer. Every entry is redone when the cache was rebuilt, a journal overflowed or names too much of the scene, a uuid
repeats, or the asset cache's reset count, the scene preview, the viewer, the scene view mask or the highlighted objects
changed. The first pass, on the renderer's job pool (`vke::parallelRanges`), works out an entry's views and gives a
render object that needs no resolving its transform and surface. The second, on the calling thread, brings the array of
model submissions, in entry order (`SubmissionBatch.h`), up to date. The second pass does more than submit only for an entry that
repeats a uuid, has a model to resolve, a light or a terrain, a collider gizmo to draw or release, or is selected.
Entries that repeat another's uuid, and so share its render object, are prepared after the workers and take the render
object only in the second pass, as an entry before them may rebuild it.

`RetainedSubmissions.h` splits those submissions between a `vke::ObjectBatch` and a tail given to
`Renderer3D::renderObjects` on each frame. The renderer keeps the batch, so objects holding still there cost it next to
nothing (choosing levels of detail still walks them), but an edit of it has the renderer build its kept lists again. A
submission with a new object or view mask joins the tail. Those that have been in the tail for 300 frames move into the
batch in one `add`, at most once every 300 frames. A removal is an edit as well: a frame in which a batched entry leaves
adds 8 to a pressure count, any other frame takes 1 off, and past 64 the batch is cleared and everything stays in the
tail for 300 frames. Until that first happens, a tail that holds more than 256 plus a quarter of the batch also moves
whole, at once; afterwards only what held still goes back, so that what keeps changing stays out. That lasts until a
gather keeps none of the objects submitted before (a scene switch or a project load, not a play or stop, which keeps the
render objects) or the scene repeats a uuid. Moving or restyling an object is no edit, as `RenderObject`'s setters tell
the renderer. While the scene repeats a uuid the batch is empty and every submission goes to `renderObjects`.

A scene's models and textures load over several frames. Before resolving, `GpuAssetCache::advanceLoads` has the job
pool read the files of new models (`ModelPreload.h` picks them, `BackgroundReads.h` holds them; a job never touches
the cache or the renderer) and uploads those already read. Half the pool's workers at most read at once, at priority
0: ahead of a terrain's first build, behind the frame's own parallel loops. Uploads, texture loads, render object
creation and terrain palettes charge `FrameBudget.h`, whose time per frame is what the last one left of 30 ms (more
under a lower frame limit) without its loading (4 to 25 ms, at least 15 while a loading screen covers the scene); once a frame has spent it, or while a model is still being read, `getDrawnObject`
returns the owner's previous object or nothing and a terrain keeps its palette. `loadStatus` reports this
(`AssetLoadStatus.h`) to the client's loading screen. `getModel` and `getTexture` still load at once for their other
callers, particle textures included.

While the client's loading screen covers the scene and model reads are pending, only every 8th frame runs
`RenderSystem::variableUpdate` (`HiddenSceneWalks.h`), so the other frames' time goes to the uploads; those only
advance the cache's loads, ask for nothing new and never report it settled. Terrain surfaces advance on the frames that
walk.

`RenderSystem::setLimits` takes `RenderLimits.h`, a plain struct of what it caps in a scene without changing it: which
lights cast shadows (a light that may not has its shadows turned off, ray traced ones included), the directional shadow
distance, fog (`viewFog` gives the renderer's default, which is off) and particles
([particles.md](particles.md#quality-limits)). The defaults cap nothing.

`RenderSystem` prunes its per-uuid caches only when the set of uuids with a transform
changes, which the headless `LiveObjectTracker.h` detects with an order-independent signature; the set is gathered
only when `RenderSceneCache` rebuilds. A model's render
object gets its position, scale and rotation pushed only when `Transform::getWorldUpdateID` differs from the last
push, which the headless `TransformPushGate.h` remembers per cached render object, so a rebuilt render object is
always pushed. Writing a transform the value it already holds (a setter, `loadFromJSON` or `unpack`) does not
change that id.

Each frame `RenderSystem` gives its view the sky of the first object with an `Environment`, converted by the headless
`SkyConversion.h`, or the renderer's default sky when the scene has none. The same object's fog goes into the view's
post-processing settings through `FogConversion.h`, or no fog when the scene has none.

The rest of those settings are the user's, with the scene's `PostProcessing` components applied over them by the headless
`PostProcessingBlend.h`. The client and the editor's Scene View call it each frame after the camera update, for the
position of the camera they draw with; the Particle Preview keeps the user's own. Components apply in rising `priority`
(ties in the object tree's order, depth first), each by its weight at the camera: 1 when global or inside its box, falling along a
smoothstep to 0 across `blendDistance`. Numbers blend linearly, a disabled bloom counts as intensity 0, and the tone map
and exposure mode switch at weight 0.5. A side that does not bloom leaves the threshold to the other. Temporal anti-aliasing is always the user's.

`ParticlePlayback.h` (the headless per-emitter playback rules), `ParticleBridge` (owned by `RenderSystem`, one
`vke::ParticleSystem` per effect layer) and `ParticleDescription.h` (the layer-to-renderer mapping, also headless)
play every `ParticleEmitter`. Their rules, the bridge's lifetime and the view mask are in
[particles.md](particles.md#client-side). The apps drive them through `RenderSystem::setParticleFrame`,
`setSceneViewMask` and `drawIsolatedParticleEffect`; `OrbitCamera.h` is the headless camera of the editor's preview views
and `ModelFraming.h` places a previewed model ([editor.md](editor.md)). The bridge needs a device and is not unit tested; `ParticlePlaybackTest` and `ParticleDescriptionTest` cover the
headless parts.

`ScenePreviewOverlay.h` holds the components a scene script preview changed, by object uuid. `applyPreview` (in
`RenderComponents.h`), which drawing reaches through `RenderSceneCache::previewed` or, for the post-processing
blend, through `gatherRenderComponents`, puts them in place of the object's own Transform, ModelRenderer,
LightRenderer, ParticleEmitter, Environment and PostProcessing (never adding one), and sets their owner to the
object being drawn. They never enter the replicated scene, which Save and the drift checksum read. Children of a
moved parent, colliders and their outlines, terrain collision and the terrain brush, the transform gizmo and a
scene camera's view stay as authored; a terrain itself is drawn at its previewed Transform. A previewed child
composes with its parent's authored Transform, so a script that changes both draws the child at neither pose.
`transformPushID` marks a previewed transform so `TransformPushGate` pushes on the way into and out of a preview.

`PlayerViews.h` decides which views a model or emitter is drawn in
([camera-and-input.md](camera-and-input.md)).

`ModelSurface.h` hands a `ModelRenderer`'s two-sided, alpha cutoff and texture settings to its render object each
frame. Of the scroll, only the speed is replicated: the engine accumulates the distance per render object from its own
frame clock, so the phase is per view, and a scrolling object sends nothing per tick.

A `Terrain` component is drawn through the engine's volume surface, fed by the headless surface feed and palette
binding. The bridge, its bounds rules, materials, picking and open sides are in [terrain.md](terrain.md#rendering).
Depends on `ECS3DData` +
`VulkanEngine`.
