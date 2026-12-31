# Particles

The root `AGENTS.md` links here. Read this note before changing an effect body, the emitter component, playback, the
render bridge or effect lifetime, and update it in the same change when that behavior moves. This note is the
cross-folder overview; `library-reference.md`, `replication.md` and `scripting.md` keep the detail of their own area.

## Shape of the system

An effect is **data every peer holds, and pixels only a client makes**. The server and every client keep the effect
asset and the emitter component; only a client simulates and draws, through VulkanRenderer's `vke::ParticleSystem`.
The server never simulates a particle and links no renderer, so particles are visual only: they do not collide and
change nothing in gameplay. Each client runs its own particles: two screens show the same effect at the same place, but
each clocks it from when it first draws it and advances it by its own frame deltas, so not at the same moment and not
with the same particles.

| Piece | Home | Why it lives there |
|-------|------|--------------------|
| `ParticleEffect`, `ParticleLayer`, the codec | `source/libs/data/particles/` | the body is project data, so it must load on a headless server |
| Effect asset record, cache, validation | `AssetRegistry`, `AssetRecordValidation` | one place decides what a loadable body is |
| `ParticleEmitter` component | `source/libs/data/objects/components/` | scenes, prefabs and replication carry it like any component |
| Effect lifetime (`destroyWhenFinished`) | `ParticleLifetimeSystem` in `source/libs/sim/` | only the server may destroy objects |
| Playback rules, description mapping | `ParticlePlayback.h`, `ParticleDescription.h` in `source/libs/render/` | headless, so the suite can test them without a device |
| The renderer calls | `ParticleBridge` in `source/libs/render/` | the only code that touches `vke::ParticleSystem` |
| Authoring | `source/libs/editor/` and `source/apps/editor/` | see [editor.md](editor.md) |
| Script surface | `source/libs/scripting/` | see [scripting.md](scripting.md) and [script-bindings.md](script-bindings.md) |

## The effect asset

An effect is an `AssetRecord` of type `ParticleEffect` whose **body travels inline** in `AssetRecord::body`, like a
prefab (see [prefabs.md](prefabs.md)): a server that shares no filesystem with the editor still needs it. The project
file keeps effects in the `particleEffects` array beside `prefabs`, and a snapshot carries them with the other flat
assets. The wire type is `particleEffect`; the rules for `addAsset` are in [replication.md](replication.md).

- **Name-keyed.** The record's `path` is its name, in one name space with scenes and prefabs. Registering an existing
  name updates the body in place and keeps the uuid, so a script or an emitter holding that uuid keeps working.
- **Validated up front.** `registerAsset` refuses a body that does not load, and a refused update never overwrites a
  good body. `refuseAddedAssetReason` applies the same test to an `addAsset`, so a bad body never reaches the registry.
  A project record whose body no longer loads is dropped on load.
- **Parsed once.** `AssetRegistry::particleEffect(uuid)` returns the parsed `ParticleEffect`, cached against the body
  string it came from. A new body gives a new pointer, which is how the bridge notices a change.
- **Clamped, not rejected.** `ParticleEffect::loadFromJSON` returns nullopt only when the body is not an object with a
  `layers` array, or when no layer entry survives (an entry that is not an object is dropped). Everything else is
  repaired: values clamp into the bounds on `ParticleLayer`, a non-finite or wrongly typed value takes the default, a
  range with min above max is swapped, keys sort by time, and each repair is a warning string for callers that pass a
  list. The registry's own loads pass none.
- **Limits.** `ParticleEffect::maxLayers`, `maxParticlesPerLayer`, `maxBursts` and `maxCurveKeys` cap what a body
  holds, and the clamp bounds on `ParticleLayer` are the same constants the editor's sliders use, so a slider cannot
  produce a value the codec would change.
- **Duration.** `ParticleEffect::finiteDuration` is the latest emission end of any layer (its duration if `rate` is
  above zero, else its last burst time) plus the longest particle lifetime, or nullopt when any layer loops. The
  server (effect lifetime) and the client (preview rules) both use it.

## The emitter component

`ParticleEmitter` holds `effect` (nil for none), `playOnStart`, `playing`, `restartSequence`, `speed` (clamped to
`ParticleEmitter::minSpeed` .. `maxSpeed`) and `destroyWhenFinished`. Its field rules are in
[library-reference.md](library-reference.md).

**`playing` is runtime state.** `serialize` omits it and the authored value follows `playOnStart`, so a saved scene
never stores a paused emitter, but `pack` carries the live value so a joiner sees what the server sees.

**Control replicates as component edits.** A script or the editor changes the emitter, and the server broadcasts it as
an `editComponent`, which packs the whole component. `restart()` bumps `restartSequence`, and a peer restarts the
effect whenever it sees the value change. The first time a peer sees an emitter, its sequence is taken as the baseline,
so a client that joins late never replays an effect from a restart it did not witness.

No message type exists for particles. Effects ride `snapshot` and `addAsset`, emitter control rides `editComponent`,
and a spawned effect rides `objectSpawned`.

## Client side

`ParticleBridge` is owned by `RenderSystem` and runs from `variableUpdate` before the frame is rendered (particle
systems submitted after the compute pass is recorded are ignored). Each frame, for every object with a `Transform` and a
`ParticleEmitter`, it builds a `ParticlePlaybackFrame`, asks that emitter's `ParticlePlayback` what to do, and carries
the actions out in order: destroy, create, restart, setEmitting, advance, draw.

**Playback rules** (`ParticlePlayback.h`, pinned by `ParticlePlaybackTest`):

- A running scene draws every emitter that has a loaded effect. It emits while `playing`, and a paused scene draws
  without advancing.
- A stopped scene draws nothing on a client. In the editor it draws the selected emitter and, with the "Preview
  effects" preference on, any looping effect, and it emits regardless of `playing`. A finished
  one-shot in the stopped editor replays after a second.
- Crossing between stopped and running restarts the instance. A changed effect uuid rebuilds it, and a changed
  `restartSequence` restarts it once.
- The advance is the frame delta times the emitter's `speed`, times the preview override's speed for the selected
  emitter. The override (pause, speed, restart) is local editor state and is never sent.

**Mapping** (`ParticleDescription.h`): `describeParticleLayer` turns a `ParticleLayer` into
`vke::ParticleEmitterDescription` without Vulkan. Degrees become radians, the layer's half box extents are doubled to
the renderer's full size, `gravity` is multiplied by `worldUnitsPerMeter` so 1 falls like a rigid body, an empty color
gradient becomes white fading to transparent (the renderer's empty gradient is opaque white), a negative speed becomes
zero, and bursts at or after the duration or with no particles are dropped. The result passes
`vke::findParticleEmitterProblems` for anything `loadFromJSON` produces.

**Lifetime** (`ParticleBridge::Instance`):

- One entry per object and one `vke::ParticleSystem` per effect layer, seeded by `particleSeed` (object uuid and layer
  index) and drawn under the object's world matrix. An entry not seen in a frame is pruned, which retires its buffers
  once no frame in flight uses them.
- A new effect pointer for an existing instance calls `setDescription` on each system when the layer count is the same,
  keeping the live particles, and rebuilds otherwise.
- A `GpuAssetCache` reset releases the textures the systems were described with, and an asset edit can add or remove
  one, so after either the bridge forgets the effect and re-describes every system. A layer's sprite comes from `GpuAssetCache::getTexture`, and a missing one draws the
  engine's soft sprite.
- A failed create or `setDescription` is logged once per object and body and leaves that emitter without an instance.
- The bridge measures the frame delta itself and clamps it to 0.25 s (`clampParticleFrameDelta`), so a hitch does not
  fast-forward an effect.
- Whether a one-shot has finished is `particleLayerFinished` (not looping, past its duration, nothing alive). The
  bridge cannot use `vke::ParticleSystem::isFinished`, which stays false while a system is submitted every frame.

### Quality limits

`RenderSystem::setLimits` caps particles per client through `RenderLimits`, which the apps fill from
`graphicsQualitySettings`; the server, the effect asset and the emitter are unchanged. `updateIsolated` (the Particle Preview panel) is never capped.

- **Amount** (0 to 1). `scaleParticleAmount` scales each layer's spawn rate, burst counts and capacity in the
  description; a burst and the capacity keep at least one. A change re-describes the live systems, and a new capacity
  drops their live particles. At 0 the bridge holds no scene instance, and raising it again starts each as if just
  loaded, so a one-shot plays again.
- **Distance** from the camera, 0 for no limit. Beyond it a looping effect is neither advanced nor submitted, so it
  stands still. A finite one is still advanced and is submitted in no view, so it finishes on time.

**Views.** `RenderSystem::setParticleFrame` carries the scene status and the editor flags; `ClientApp` and `EditorApp`
feed it the status they track from the server's `sceneStatus` messages. `setSceneViewMask` limits which views a scene
submission draws in: all of them by default, and the editor masks its preview views out while they are
open ([editor.md](editor.md)). `drawIsolatedParticleEffect` plays one extra instance at the origin
under `isolatedParticlePlaybackFrame`, drawn only in its own view mask, which is how the Particle Preview panel shows an
effect alone.

## Server side

`ParticleLifetimeSystem::fixedUpdate` runs last in the server tick, after the script events, and only while a scene
runs. It keeps one clock per emitter:

- The clock is running from the emitter's first sighting if `playing` is true. It restarts from zero on a changed
  `restartSequence`, a changed effect, or `playing` turning true, and is running afterward only if `playing` is true.
  Once running it keeps running while `playing` is false, so stopping an effect does not postpone its end. An emitter
  that has never played has no running clock and is never destroyed.
- It advances by `dt` times the emitter's `speed`, so zero speed freezes it.
- An emitter with `destroyWhenFinished` and a finite effect is marked for deletion once the clock reaches the effect's
  `finiteDuration` plus `ParticleLifetimeSystem::finishGraceSeconds` (0.25 s, for the particles still alive after the
  last emission). A looping effect, an unknown effect and an effect whose body fails to load never finish.
- Each destroy goes through `BindingContext::recordDestroy`, so it replicates like a script's destroy, and a scene
  start, stop, switch or project load calls `reset()`.

`World.spawnEffect(effectUuid, position[, rotation])` creates an object named after the effect with an emitter whose
`destroyWhenFinished` is on, through the same `objectSpawned` path as `spawnPrefab`. It is refused while the scene is
stopped or when the uuid is not an effect whose body loads.

## Scripting and the editor

Scripts reach an emitter through `World.tryGetParticleEmitter` (every field, `restart`, the read-only restart
sequence), `World.spawnEffect`, and the `[ParticleEffectReference]` attribute for an effect slot. The bindings, their
validation and replication are in [script-bindings.md](script-bindings.md) and [scripting.md](scripting.md).

The editor creates and edits effects in the Inspector (layers, curves, gradients), edits the emitter in its component
section, previews with the viewport controls and the Particle Preview panel, and undoes effect edits through the
`addAsset` record edits. See the particle sections of [editor.md](editor.md) and [undo-redo.md](undo-redo.md).

## Tests

| Test file | Pins |
|-----------|------|
| `ParticleEffectTest.cpp` | the codec: clamping, warnings, limits, `finiteDuration` |
| `ParticleEffectAssetTest.cpp` | the registry record, validation, cache, `addAsset`, snapshot round trip, undo |
| `ParticleEmitterTest.cpp` | the component's fields, `playing`, `restart`, JSON and wire refusals |
| `ParticlePlaybackTest.cpp` | the playback rules, `particlePlaybackFrame`, the isolated frame, `particleLayerFinished`, the distance limit |
| `ParticleDescriptionTest.cpp` | the mapping, the particle amount and the guarantee that a loaded layer passes the renderer's validator |
| `ParticleLifetimeSystemTest.cpp` | the server clock rules |
| `ParticleEmitterBindingsTest.cpp`, `ParticleEmitterWrapperTests.cs` (managed) | the native bindings and the C# wrapper |
| `ParticleEffectEditsTest.cpp`, `ParticleCurveEditTest.cpp`, `ParticleEmitterInspectorTest.cpp`, `ParticlePreviewControlsTest.cpp` | the editor's headless decisions |

`ParticleBridge::update` needs a device and is not unit tested. Its decisions live in the headless seams above.

## Known limits

- Particles draw once per view after the models, terrain surfaces, foliage and smoke, depth tested and not written. The
  renderer orders the systems farthest center first, alpha ones before additive ones (`particleSystemDrawOrder`), and
  sorts the particles of an alpha system per view; additive particles are not sorted. A system is drawn whole, so the
  particles of two overlapping systems interleave wrongly, and they can sort wrongly against other blended surfaces.
- They are unlit and never sample the scene depth, so there are no lit or soft particles: an intersection with geometry
  is a hard edge.
- There is no collision with geometry, depth or physics bodies.
- A layer holds at most `ParticleEffect::maxParticlesPerLayer` (65536) particles and an effect
  `ParticleEffect::maxLayers` (8) layers.
