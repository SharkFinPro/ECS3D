# AGENTS.md - ECS3DScripting

Agents load this file when they read a file in `source/libs/scripting/`. It holds what a change here must keep. The
full notes are in [docs/architecture/scripting.md](../../../docs/architecture/scripting.md) and
[docs/architecture/script-bindings.md](../../../docs/architecture/script-bindings.md).

- `ScriptSystem` drives scripts through the `ScriptRuntime` interface and does not include the CLR host, so the test
  suite tests it against a fake. `ScriptEngine` is the CLR-backed implementation, built by `ScriptEngineFactory`.
  Those two files are `ECS3DScripting`; everything else is the CLR-free `ECS3DScriptingCore`, which the suite links.
- `fixedUpdate` and `variableUpdate` are made only for instances that reported needing them. Anything added to
  `Bridge.RunFixedUpdate` beyond the timers and the virtual must count in `ScriptInstance.tickNeeds`, or a skipped
  instance loses it. See the Per-tick calls section of the scripting note.
- A new `ScriptBase` callback that takes a contact must count in `contactNeeds`, or its contact arrives empty.
- A new callback into a script is timed with `ScriptTimes::measure` around the runtime call
  ([profiling.md](../../../docs/architecture/profiling.md#script-class-times)).
- Each native binding is a function-pointer struct mirrored by a C# `[StructLayout(Sequential)]` struct and
  registered through `Bridge`. **Add new fields at the end of both**, or the layouts stop matching.
- `bindings/` covers Transform, RigidBody, InputUtils, World, Camera, Collider, ModelRenderer, LightRenderer,
  Environment, PostProcessing, ConstantMotion, Animator, ParticleEmitter, AudioSource, AudioListener,
  PlayerController and ScriptFault, plus `InputState` and `BindingContext`.
  `bindings/BindingCoverage.h` fails the build for a `ComponentType` with no scripting decision.
- A script wrapper must reach its object through `ObjectHandles` or a uuid lookup on each call, never a cached
  pointer: a preview points the bindings at a scratch copy with the same uuids.
- Script-facing linear velocity is meters per second. `RigidBodyBindings` converts with `BindingContext`'s step
  seconds, which `ScriptSystem::fixedUpdate` sets from each tick's `dt`; the body stores units per tick.
- Reaching another object's component is a `tryGet` that returns false when it is absent; nothing throws in the tick
  loop.
- A binding that changes scene structure buffers the change on `BindingContext`, and `ServerApp` drains and
  replicates it after the tick. `BindingContext::PreviewScope` must swap every buffer and counter a script can
  write, a new one included. While a `ScriptPassGuard` is alive, `ObjectManager::addObject` queues a new object
  instead of growing the vector a script pass iterates.
- A spawned object has script instances while still in `getPendingAdditions()`, so a loop that looks for
  instances (orphan sweep, field sync, stop) has to include that list.
- Scripts reach `sim` only through data: forces queue on the `RigidBody`, queries arrive as function pointers
  `ServerApp` injects into `BindingContext`, and collision events arrive as uuid pairs with plain contact data. This
  library does not link `sim`.
- On the managed side, `ScriptBase` (object scripts) and `SceneScript` (scene scripts) share `ScriptInstance`.
  `ScriptBridge/` builds through CMake only, and its tests live in `source/tests/managed/`.
