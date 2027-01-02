# Script binding coverage

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

Each *Bindings provider exposes its component's full public surface except
for internal bookkeeping, listed here so a future gap is a deliberate decision, not an oversight. Every
component's own `serialize`/`loadFromJSON`/`pack`/`unpack` stays unexposed the same way across all five
(project/wire plumbing, not gameplay state), not just Transform's. `TransformBindings` also leaves out
`getWorldUpdateID`/`markReparented` (cache-invalidation bookkeeping for colliders, not scene data).
`getOrientation` crosses as four named floats (x, y, z, w), since glm and System.Numerics order a quaternion's
constructor differently, and the C# wrapper turns the -Z, +X and +Y axes by it for `getForward`, `getRight` and
`getUp`. `RigidBodyBindings` leaves
out `getPendingForces`/`clearPendingForces` (the queue `applyForce` already writes to; PhysicsSystem
drains it). It also leaves out `setFalling`/`getNextFalling`/`setNextFalling` (PhysicsSystem's own double-buffered
falling state; `isFalling` is the read-only query scripts get). It also leaves out `getSupportNormal`/`setSupportNormal`/`getNextSupportNormal`/`setNextSupportNormal`,
the contact normal its support pressed on it with.
`ColliderBindings` covers the shared trigger, layer, mask, bounciness and physics material (by asset uuid; a terrain
refuses one). It also covers each shape's offset and size:
box size, sphere radius, capsule and cylinder radius and height (the cylinder's is the full height from cap to cap), and the
convex and static meshes' offset and read-only vertex count. Anything a script sets on a static mesh collider replicates
the whole component, mesh included. `getShape` also reports a terrain (5), which has no accessors of its own.
A shape's accessors fail safely on a collider of another shape. `CameraBindings` covers every field on
`Camera`; its setters clamp fov/near/far to the same valid range as the editor UI (`Camera::minFovDegrees`/
`maxFovDegrees`/`minNearPlane`/`minFarPlaneFor`), so a script cannot produce a degenerate projection.
`InputUtilsBindings` already covers everything `InputState` queries;
`setKeysPressed`/`setFocused`/`setMouse`/`applyMessage`/`setView`/`clearMouseDeltas`/`commitInputEdges`/
`discardInputEdges`/`removeSlot` stay
unexposed because they are the write side ServerApp feeds from the network and the per-tick bookkeeping
that resets it - in this design scripts only consume input, so that side belongs to ServerApp - and
there is no player-agnostic aggregate for mouse position/delta/scroll/buttons because, unlike a key (held or
pressed this tick) or focus, a position has no sensible "any player" combination; only the per-object reads make
sense there.
`setCursorLockedForObject` is the one thing a script writes there: the object's own wish, held on `BindingContext`,
which `isCursorLockedForObject` reads back (see [camera-and-input.md](camera-and-input.md)).
`cursorRayForObject` turns the slot's view into a world ray from the camera object it names, and reports none
when any link of that chain is missing.
`PlayerControllerBindings` covers the component's only field, `playerSlot` - `getPlayerSlot`/`setPlayerSlot`
plus `has` - reached via `World.tryGetPlayerController` (including a script's own object, by passing
`ScriptBase.EntityId`). `PlayerController::setPlayerSlot` does not constrain the value it is given, so
neither does the setter: a negative or unassigned slot matches no connected player, so the object reads
no input. Script components are reachable managed-side only (instances live in `Bridge._instances`, so no
native binding exists): typed through `World.tryGetScript<T>`/`ScriptBase.getScript<T>`, or by class name
through `World.tryGetScript(uuid, className, out ScriptHandle)`, whose `tryGetField` reads only
`[ExposeToEditor]` fields and whose `tryInvoke` runs under the target's fault gate and refuses `ScriptBase`'s
lifecycle methods.
`ModelRendererBindings` covers the model, texture, `shouldRender`, two-sided, alpha cutoff and texture offset, scale
and scroll speed; reflectivity, refraction and the specular map are not exposed. The two-sided, alpha cutoff and
texture setters replicate only when they changed the component, as do the `PlayerVisibility` ones
(`hiddenFromOwnCamera`, `visibleToPlayers`), which `ParticleEmitterBindings` has too. `showOnlyTo` and `showToAll`
are managed conveniences over the mask.
`ParticleEmitterBindings` covers every field on `ParticleEmitter`: the effect (as a uuid string, validated against
the `AssetRegistry` as an `AssetType::ParticleEffect` record, with an empty or nil uuid clearing it), playing, play on
start, speed, destroy when finished, `restart` and the read-only restart sequence, reached via
`World.tryGetParticleEmitter`. Every setter replicates through the component-edit path, and only when it changed the
component (speed is clamped and a non-finite speed ignored by the component's own setter); `restart` always changes
the sequence, so it always replicates.
`AudioSourceBindings` covers every field on `AudioSource`, `restart` and the read-only restart sequence, reached via
`World.tryGetAudioSource`. It follows `ParticleEmitterBindings`: the clip is a uuid string validated as an
`AssetType::Audio` record (empty or nil clears it), and a setter replicates through the component-edit path only when
it changed the component, so the component's clamping decides what a number does and a non-finite number or an unknown
group records nothing.
`EnvironmentBindings` reads and writes the whole sky in one call, and the whole fog in another, as `SkySettings` and
`FogSettings` structs whose layouts the native and managed sides share, so a script that changes several values each tick
crosses once and records one edit, and only when the stored sky or fog changed. It is reached via
`World.tryGetEnvironment`. The managed wrapper is `SceneEnvironment`, since a class named `Environment` would make
`System.Environment` ambiguous in scripts.
`AudioListenerBindings` covers `active`, reached via `World.tryGetAudioListener`, with the same replication rule.
`PostProcessingBindings` covers every field of `PostEffects`, reached via `World.tryGetPostProcessing`, with the same
replication rule. Every setter goes through `PostProcessing::setEffects`, so clamping and refusal live in the
component. The tone map crosses as an int, and one that names no `ToneMap` is ignored. A script that changes a value
every tick, such as an exposure fade, sends one component edit per tick. Stopping the scene discards what scripts set.
`ConstantMotionBindings` covers `spin`, `velocity`, `period`, `repeat` and the read-only `isMoving`, reached via
`World.tryGetConstantMotion`, with the same replication and stop rules. The setters are the component's own, and a
repeat number that names no `MotionRepeat` is ignored. A change while the scene runs
[starts a new motion segment](replication.md#constant-motion) from the current pose, so the object does not jump,
but the travel that `period` and `repeat` measure starts over from there, forward. A script that changes a value
every tick sends one component edit and one segment per tick.
`AnimatorBindings` plays, stops and adjusts the [`Animator`](animation.md#scripts), reached via
`World.tryGetAnimator`, with the same replication and stop rules. A change is recorded only when the state differs.
`WorldBindings::playSound` queues a one-shot [sound](replication.md) on `BindingContext` rather than changing the
scene: it takes the clip uuid, position, volume (clamped to [0, 1]) and group, and returns false, queuing nothing, for a
clip that is no `AssetType::Audio` record, a non-finite number, an unknown group, a stopped scene or a full tick.
`playSoundFor` queues the same with a player slot and also refuses a slot outside 0..`maxPlayerSlot`.
`playSoundShaped` and `playSoundShapedFor` also take a `SoundShape` by value, clamped to
[the source's limits](audio.md#one-shot-sounds); the other two queue its defaults.
`WorldBindings::preloadSound` remembers a clip on `BindingContext` for the running scene, for views to
[load ahead](audio.md#preloading). It returns false for a clip that is no `AssetType::Audio` record, a stopped scene
or a new clip past `maxPreloadedSounds`.
`WorldBindings::loadScene` records a [scene change](scripting.md#changing-scenes) on `BindingContext` from a scene
name and a comma-separated list of object uuids to carry. It returns false for a scene that is not running or an
unknown name, which is logged as an error and leaves an earlier request standing. A uuid that is malformed, unknown
or of an object being destroyed is left out with a warning.
`raycastAll`, `shapeCast` (the sphere, box and capsule casts) and `overlapShape` (the box and capsule overlaps) cross
as one `ScriptQuery` struct, and their results come back as fixed-size records in a thread-local native buffer: one
call whatever the number of hits, and on the managed side one string per hit, its uuid. They let no exception out.
The current scene's scene scripts are reached through `World.tryGetSceneScript<T>` or, from any script,
`getSceneScript<T>` and `requireSceneScript<T>`, which logs one error per caller instance and type for each stretch when
none is attached. A faulted scene script is skipped, as an object script is.

## Transform spaces

`Transform` names each value's space: `get`/`setWorld*` and `get`/`setLocal*` for position, rotation and scale.
`getPosition`, `getRotation` and `getScale` are short names for the world getters. `setPosition`, `setRotation`,
`setScale` and `World.setPositions` are obsolete names for the local setters.

The native world setters (`Transform::setWorldPosition`, `setWorldRotation`, `setWorldScale`) convert through the
parent. A value equal to what the getter returns is dropped before converting, so a read written back does not
drift. World scale is the component-wise product down the chain.

## Object handles

`TransformBindings` takes a 64-bit handle instead of a uuid string, since parsing the string cost most of a call.
`ObjectHandles` hands it out (slot index plus generation, one per object) and resolves it without a lookup. A
handle resolves only while its object is alive, registered with the manager the bindings point at and still
under the same uuid. So a preview's scratch copy and the authored scene never reach each other through one.
Released slots are swept and reused as the table fills, which bounds it by the objects held at once, and no
scene switch has to clear it.

The managed `Transform` acquires its handle on first use. A call that finds it stale acquires again by uuid, which
is how a wrapper follows an object recreated by undo or stop. While that finds nothing, each call looks again and is
otherwise a no-op. A loss is warned about once, and all wrappers together log at most one such line every five
seconds, which counts the losses it left out.

`World.getPositions`, `World.setLocalPositions` and `World.setWorldPositions` cross once for a whole span of
wrappers. A world batch that met a stale handle runs again whole, which keeps its order. The other wrappers still
pass uuid strings; `ObjectHandles` resolves to an `Object`, so they can move to handles too.
