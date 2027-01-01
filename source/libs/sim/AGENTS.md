# AGENTS.md - ECS3DSim

Agents load this file when they read a file in `source/libs/sim/`. It holds what a change here must keep. Read
[docs/architecture/physics.md](../../../docs/architecture/physics.md) before changing collision response, friction,
resting or the contact manifold: that behavior is tuned as a whole, and the suite pins much of it.

- Linear velocity is displacement per tick. Angular velocity is a world-space axis in degrees per second. Convert
  angular velocity to radians per tick before combining the two; `applyVelocityChange`, `applyImpulse` and
  `CollisionSystem::fixedUpdate` take `dt` for that.
- A tick moves each body by its velocity, then applies forces and gravity, then finds and solves the contacts.
  `ContactSolver` owns the response: it changes velocities and pushes bodies out of overlap, and nothing else may.
- A body's locked axes (`RigidBody::getLockedMovement`, `getLockedRotation`) hold no velocity. Anything that moves or
  turns a body from a contact, an overlap or an earlier sweep drops the locked part (`withoutAxes`, physics.md).
- A body turns about its center of mass (`CenterOfMass.h`), not its transform position: take arms from
  `centerOfMass::worldOf`, turn a body through `centerOfMass::turnAbout`, and read its velocity as that point's.
- A kinematic body is static geometry with a velocity: decide "can this be moved" with `collisions::isDynamic` (in
  the solver, a zero inverse mass), not with whether there is a body, and how far a body moves this tick with
  `collisions::motionOf`, not its velocity (physics.md, Kinematic bodies).
- Each solve records where it leaves a body (`RigidBody::setLastSweep`). Code that moves a body between the solve
  and the next step makes that move unswept, which is tested for passing through things (physics.md).
- A body's gravity is in meters per second squared, applied as `PhysicsSystem::unitsPerMeter` world units per meter,
  so heights in content are in world units. A script sees linear velocity in meters per second: the scripting
  bindings and `velocityChangeOf` convert, and everything stored or replicated stays in units per tick.
- The inertia tensor is per unit mass and comes from the body's collider shapes (`InertiaTensor.h`). A velocity change
  moves and turns a body alike whatever its mass, while an impulse is divided by the mass.
- Orientation turns by composing a rotation onto it, not by adding to the Euler angles, and the result is written back
  through `Transform::setWorldRotation`.
- Scripts reach physics only through data: forces queue on the `RigidBody` with a `ForceMode`, and collision events
  cross to scripts as uuid pairs and `CollisionContact` data that `ServerApp` carries. This library does not link
  scripting.
- `CollisionSystem` hands each island's contacts to the solver lowest first by bounding-box minY, so a stack settles
  the same wherever along x it sits. Islands solve in parallel, so a solve may write only its own island's bodies. A static collider it
  reads is shared between islands: a new lazy cache on a collider must also be filled by
  `collisions::warmContactCaches`.
- The `CollisionSystem` profile scopes (`Broad phase`, `Narrow phase`, `Response`) open on the calling thread around
  each phase; never put one inside the OpenMP region.
- Terrain and static meshes share `collisions/StaticSurface.h`: branch on `Collider::isStaticSurface`, not on the
  kind, unless only one of them has the thing.
- Bodies at rest sleep (physics.md, Sleeping). A new way to move a body, change what holds it up or edit static
  geometry must wake the sleepers it affects, through a `RigidBody` setter, the transform or the static signature
  `CollisionSystem::wakeChangedSleepers` hashes, or a sleeper stays floating where it was.
- Joints are solved inside the island solver with the contacts, never on their own: a joint links its bodies' islands,
  its velocity rows run in every velocity pass, and its drift is corrected in the separation passes, never by a
  velocity bias. The binding cache in `CollisionSystem` is runtime only (never serialized or replicated) and `reset`
  clears it.
- The narrow phase entry points are `collisions::findContact` and `collisions::intersects` (`collisions/NarrowPhase.h`).
- Scene queries use a cached bounds tree (physics.md, The query bounds tree): a new collider shape needs a case
  in `queries/ColliderBounds.cpp`, and a new way to change world geometry must note `objectJournal`.
- Compare physics results in tests with a tolerance: results pass through matrix math and accumulation.
