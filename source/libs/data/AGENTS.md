# AGENTS.md - ECS3DData

Agents load this file when they read a file in `source/libs/data/`. It holds what a change here must keep. The full
notes are in the ECS3DData section of [docs/architecture/library-reference.md](../../../docs/architecture/library-reference.md).

Related design notes: [replication.md](../../../docs/architecture/replication.md),
[prefabs.md](../../../docs/architecture/prefabs.md), [undo-redo.md](../../../docs/architecture/undo-redo.md),
[physics.md](../../../docs/architecture/physics.md), [terrain.md](../../../docs/architecture/terrain.md).

- The headless server links this library, so it takes no Vulkan or ImGui include. Lifting that needs a deliberate
  architecture decision recorded in the root `AGENTS.md`.
- A component holds state only: fields plus `serialize`/`loadFromJSON` for files and `pack`/`unpack` for the wire.
  Behavior lives in a system outside this library. Thread a new field through all four, and register a new component
  in `registerDataComponents()`.
- `ComponentType`'s value is the wire discriminator, assigned by enumerator order. A new enumerator also needs a row in
  the scripting library's `bindings/BindingCoverage.h`, or the build fails.
- Float and vec3 setters ignore non-finite input, since a non-finite float saves as json null and makes the file
  unreadable. New setters follow suit.
- `unpack` refuses a non-finite float with `RefusedPayload`. `loadFromJSON` reads floats through
  `objects/components/ComponentFieldReader.h`, which keeps the held value and logs a warning for null or
  non-finite input.
- A component that refuses a payload throws `RefusedPayload` (`Component.h`) before it assigns anything.
- `Transform`'s world getters compose `parentWorld * local`, with the Euler mapping in `RotationConvention.h` that every
  system shares. Collider caches key on `Transform::getWorldUpdateID`.
  Turn a quaternion into angles with `quatToEulerDegrees`, never `glm::eulerAngles`, which can give another
  orientation back near yaw +/-90.
- A change to `ObjectManager`'s object list, to an object's collider slot, scripts or `ConstantMotion`, or to a
  script's class name or an object's uuid calls `ObjectManager::noteStructureChange()`, or `TerrainBinder` and
  `ConstantMotionRunner` (which holds raw object pointers) keep a stale cache and `ScriptSystem` misses a removed
  script. A change to which components an object holds, other than scripts, calls `noteComponentChange()`, or
  `RenderSceneCache` draws from stale pointers. It copies each object's uuid and its ancestors' transforms too:
  `Object::setParent` notes a structure change itself, and a new way to change a parent goes through it.
- `ObjectIndex` backs the uuid and name lookups and holds raw pointers. An object joins or leaves it wherever it
  joins or leaves `getAllObjects()` or the pending additions, and a new write of an `Object`'s uuid or name calls
  `refreshIndex()`.
  It also keeps the lists behind `getObjectsWith`, which `Object::addComponent` and `removeComponent` maintain.
- A `stateDelta` carries only the parts of a `Transform` whose update ids moved. A new write of a live value goes
  through the setters, or `touch()` when it replaces the whole, or views never get it.
- `objectJournal` tells caches what to revisit. In its `space` topic (spatial caches), a write of a transform or of a
  collider's geometry, a transform or collider joining or leaving an object, and an object joining or leaving
  `getAllObjects()` note the object. In its `look` topic (drawing), a changed `ModelRenderer` value or collider
  render flag does; a collider load or unpack writes that flag under its `space` note. A new way to do one of these
  must note it too.
- A `sceneEdit` op that `replayableEdit` accepts is replayed by every view. It must give the same result there as on
  the server ([replication.md](../../../docs/architecture/replication.md#replayed-edits)).
- Recursion into a wire or JSON object tree stops at `maxObjectDepth` (`objects/Object.h`).
- A new id comes from `newUuid()` (`NewUuid.h`), never from a generator of its own.
- A user preference belongs in `ECS3DSettings`, not in a scene, a prefab or a snapshot.
- Terrain data has its own rules in [terrain/AGENTS.md](terrain/AGENTS.md).
