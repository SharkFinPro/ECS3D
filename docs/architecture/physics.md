# Physics and collision

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

## ECS3DSim

`ECS3DSim` holds `PhysicsSystem` (integration and forces), `CollisionSystem` (the sweep, the islands and the
contacts handed to the solver), `ContactSolver` (the response) and the narrow phase under `collisions/`.

### Units and the step

- Linear velocity is displacement per tick. Scripts read and write it in meters per second (`unitsPerMeter * dt`
  converts), and queue an impulse or a velocity change in SI, scaled the same way. Angular velocity is a
  world-space axis in degrees per second, so convert it to radians per tick before combining the two; `applyVelocityChange`, `applyImpulse` and
  `CollisionSystem::fixedUpdate` take `dt` for that.
- Gravity adds `g * unitsPerMeter * dt * dt` to the velocity each tick, so a fall covers the same distance at any
  tick rate. A body's gravity is in meters per second squared, and the content is authored at
  `PhysicsSystem::unitsPerMeter` (`worldUnitsPerMeter`, 5) world units per meter, so the server's default gravity
  falls at 49.05 world units per second squared.
- The inertia tensor is per unit mass and comes from the body's collider shapes in world geometry (see
  [Inertia](#inertia)), so a velocity change moves and turns a body alike whatever its mass while an impulse is
  divided by the mass for both.
- Orientation turns by composing a rotation onto it rather than by adding to the Euler angles, and the result is
  written back through `Transform::setWorldRotation`, since the rotation it turned is combined with the parent's.
- **The step order.** `PhysicsSystem::fixedUpdate` first moves each body by the velocity the last tick's solve left
  it, then adds the tick's queued forces and gravity to that velocity. `CollisionSystem::fixedUpdate` runs next: it
  finds the contacts, solves them and separates the bodies. The solver so sees a force before it moves anything,
  and what a support or friction holds never moves at all. A force acts on the position one tick after it is
  queued.
- **Where a force acts.** A queued force's position names a point of the body as it stood when the step began. The
  step moves and turns that point with the body before taking the lever arm, so a push at the center of a moving
  body spins it no more than on a still one. The force's direction stays in world space. A transform written between
  the script's read and the step still shifts the point against the body.
- **Unswept moves.** A velocity or position written since the last solve (a script, a teleport, a new body) has not
  been swept when the next step moves the body. Each solve records the velocity and position it leaves a body at
  (`RigidBody::getLastSweep`), and a body still matching both moves as usual. Otherwise the move still happens
  unless it is longer than the smallest half thickness of one of the body's colliders and its path goes into
  something (`UnsweptMoveTest`, `UnsweptMotion.h`): more than `collisions::contactMargin` of the move goes against
  the swept contact's normal, so sliding over a floor or leaving it does not count, and pairs a hinge keeps from
  colliding are skipped. Then the body makes the last swept move instead, or none if it was also moved, keeps the new
  velocity, and this tick's solve sweeps it. The path test does not sweep rotation and takes other bodies as standing
  still. A false positive costs one tick per write, so a script that writes every tick moves by the last solved
  velocity meanwhile. A bounce off static geometry turns a velocity back without sweeping it, so such a solve
  records none (`RigidBody::isBouncedBack`): the next step tests the move, and a body that would meet something
  waits a tick for the solve. One whose every bounce
  meets something again, as a very fast ball between walls closer than a tick's travel, stays where it is while its
  velocity turns to and fro.
- Spin below `PhysicsSystem::restAngularSpeed` does not turn a body.
- **Center of mass.** `RigidBody::centerOfMass` is an offset in the object's local space, turned and scaled with it
  like a collider offset, zero by default. The body turns about that point (`CenterOfMass.h`): it is where gravity
  acts, what contact and joint arms and a force's lever are measured from, and what the inertia is taken about. The
  body's velocity is that point's, so a spinning body with an offset moves its transform around it, a locked
  movement axis holds the point rather than the transform, and a script's force at the transform position turns
  the body; scripts read the point in world space with `getWorldCenterOfMass`, as the shipped scripts that push a
  body do. Rotation is not swept, so neither is that orbit of the transform.
- **Damping.** Each body has a `linearDamping` (default 0) and an `angularDamping` (default 0.5), shares per second:
  every tick scales its velocity or angular velocity by `exp(-damping * dt)`, so both decay at the same rate per second
  at any tick length. A step damps after its move and before forces and gravity, so a falling body with linear damping
  `d` approaches about `g / d`. At zero linear damping a body in flight keeps its horizontal speed.
- **Axis locks.** `lockedMovement` and `lockedRotation` are bits per WORLD axis. `RigidBody` keeps both velocities
  free of any part on a locked axis, so forces, gravity and scripts need no case of their own; a transform a script or
  the editor writes is not restricted. The rotational response is the inverse of the free block of the inertia tensor
  (`worldInverseInertia`), not the free part of the whole inverse, which differs for a turned body. The solver moves a
  body only along its free axes, and `liftOutOfStatic` and an unswept move drop the locked part too. A contact that
  neither side can answer with 1% of its inverse mass (a normal all but along a locked axis) is left alone, so an
  overlap the lock forbids closing flings nothing; with one side answering, both take part. A joint with a locked side
  damps its matrices, which the locks can leave singular, by no less than a share of the bodies' whole inertia or
  mass. A body locked along y gets no gravity, counts as held rather than falling, and holds what is on it as static
  geometry does in the settle pass and the bounce.
- Whether a body is falling, and the normal of what it rests on (`RigidBody::getSupportNormal`), are what the
  previous tick's solve recorded: integration hands each tick's record on to the next and clears it. The support
  normal is the flattest upward contact normal that carried load, world up when there was none.

### Kinematic bodies

A `RigidBody` with `kinematic` set is static geometry that has a velocity. Only its owner moves it: by its velocity
and angular velocity, or by writing its transform (a script, the editor, `ConstantMotion`). Forces, gravity, damping,
contacts, joints, axis locks and the center of mass have no effect on it, it turns about its transform position, it
is never falling and never asleep, and its contacts and joints treat it as infinitely heavy. It is bounced off by
bounciness alone, as static geometry is. A static surface (terrain or a static mesh) stays where it is, whatever its
body says.

- **What is felt.** `PhysicsSystem` steps kinematic bodies before the others (`KinematicMotion.h`), and the solver
  reads the step's record (`RigidBody::KinematicStep`): the velocities the body has now, plus any move of its
  transform since its last step that the step did not make. A velocity set in one tick therefore moves it from the
  next, after the solve has seen it, so what rides or is pushed by it moves by the same amount in the same tick.
  A written transform is only seen once it has happened, so what it carries trails a change by one tick of movement.
  A write faster than `maxCarriedSpeed` (40 m/s) or `maxCarriedTurnRate` (2000 degrees per second) is a teleport and
  carries nothing; the velocity fields have no limit.
- **Riders keep their momentum.** A platform that stops or starts downward faster than gravity leaves what stood on
  it in flight. Friction carries a rider sideways up to its limit. Where a kinematic body turns about the contact
  normal, as under a rider on a turntable, the solver gives the contact the arc the other side's center moves along
  (`arcOf`), or the rider would creep outward.
  A spin of more than a whole turn a tick turns nothing.
- **Sweeping.** Its motion stretches its broad-phase bounds as a velocity does, so a fast pusher meets a thin body
  and a fast body meets a thin moving wall. Rotation is not swept, and neither is a first written move.
- **Nested bodies.** A kinematic body under another body is carried by its parent's transform and moves by its own
  velocities, which are in world space. What it touches feels both, the parent's part a step late. With a body
  physics moves anywhere above it, it is solved in the island of the outermost body.
- **Pauses.** A transform written while the scene is paused carries nothing on resume (`forgetWrites`).
- **Pairs.** Against static geometry or another kinematic body it is not tested, as two static colliders are not:
  no response and no events. A joint between it and static geometry or the world holds nothing.
- **Islands and sleep.** It joins no islands. What touches a moving one does not fall asleep, and
  `CollisionSystem::wakeKinematicNeighbors` wakes the sleepers by one that moves, changes or is removed, and a move of
  one that owns a hinge wakes what hangs from it. Bodies on a still one sleep as on the ground.

### Physics materials

A `PhysicsMaterial` asset holds a friction (0 to 1000) and a bounciness (0 to 1) that replace those of whatever uses
it: a collider's `material`, or the `physicsMaterial` of a terrain palette entry. A uuid naming no asset counts as
none and is logged once.

- `ServerApp` refreshes a `PhysicsMaterialTable` from the asset registry after scripts and before collisions. The table
  re-reads bodies only when `AssetRegistry::getVersion` moved, so an edit reaches every user that tick.
- `ContactMaterials` resolves each collider's uuid once per tick, in the broad phase, into a pointer the contact pair
  carries. A scene without materials resolves to null everywhere and solves as it did without the feature.
- On terrain the material is the ground's: for each contact patch, the palette entry of the solid sample nearest the
  surface under the middle of its points, where the tick's sweep lands them. Where the middle hangs over no ground,
  as across a trench, the deepest point is read instead. One patch takes one material, so a body across a border
  takes that of its middle.
- A sleeper wakes when what its own collider resolves to changes, and any change to what static geometry or a terrain
  palette resolves to wakes every sleeper.

### Broad phase and islands

`CollisionSystem` sweeps and prunes in minX order. Each collider's bounds are stretched by its body's velocity, so a
pair that meets within the tick is found before it overlaps. Each edge scans forward only and tests a pair once,
from its lower-indexed edge, when either side is dynamic (a body that is not kinematic). A pair whose colliders
resolve to the same rigid body, or where one object is an ancestor of the other, is skipped before the narrow phase,
and so is a pair whose layers do not collide and a pair a joint keeps apart (see [Joints](#joints)).

The narrow phase is not symmetric in its arguments, so each dynamic side asks `collisions::intersects` with itself
first and keeps its own answer and GJK's final simplex (`OverlapWitness`). A pair neither side sees overlapping is
asked whether it `approaches`: with the two sweeps against each other, and with each alone against the other
standing still, since a body about to be stopped by its own support no longer moves with what falls onto it.

An island is the bodies linked by dynamic-vs-dynamic hits, by one body's hierarchy or by a joint between them; static
and kinematic colliders link nothing. An island may hold joints and no contacts, so a jointed
assembly in free fall is still solved.
A trigger pair is recorded for events and gets no response. Each island's pairs are ordered by the lower of their two
bounding-box minY values (the bounds stretched by the tick's sweep), lowest first, so the solver's passes run up and
down a stack and the order does not depend on where along x a body sits. With OpenMP the narrow phase runs per sweep
edge and the solve per island, each island on one thread, so results match a serial pass. A static surface's edge is the
exception: it usually has the lowest min x and its sweep reaches every body, so one iteration would test them all
serially. Its pairs are tested in a parallel loop of their own, run after the per-edge loop rather than nested in it,
each writing its own slot so the hits stay in ascending edge order.

An exception may not leave an OpenMP loop, so the narrow-phase and island loops catch it per iteration. A failed
narrow-phase iteration drops only the hits it had not yet found, and the tick still solves the rest. It records no
collision events, so the next good tick diffs against the last dispatched set, and `fixedUpdate` rethrows the first
error for the caller to log. An island failure is rethrown after its loop.

For each pair of an island `CollisionSystem::solveIsland` asks `collisions::findContact` for the contact, the way
the sweep saw the pair: from the overlap witness for a pair that overlaps, and with the approach sweeps, in the
order above, for one that approaches. A pair that only touches has no depth to measure, so it is asked for pressed
0.02 together along the line between the colliders. `liftOutOfStatic` then moves any body deeper than
`collisions::contactMargin` into static geometry out to half that margin, deepest contact first, and measures that
body's other contacts again, each with the sweep or press it was found with, so a pair about to meet is still
stopped where it meets.

### Events and contacts

A tick's enters, stays and exits are the diff of its touching object pairs against the last tick's. A pair touches when
either side sees it overlap, when it is a pair of sleepers that touched before, or when it was only approaching and the
solve bounced it, since such a pair may part without ever overlapping. Any other approaching pair raises nothing until
it overlaps, normally the next tick, so a script hearing an enter finds the hit already solved: a body landing on
static geometry has been stopped. A pair with a trigger collider is a trigger pair. A pair that changes kind while
touching exits as the old kind and enters as the new. An exit pair carries no colliders.

`CollisionSystem::contactOf` gives a solid pair's `CollisionContact` from the contact cache, measured only when asked:
the points, their load-weighted average, the normal, the closing speed taken before anything was solved, and the
impulse (normal, bounce and friction) on `pair.a`'s object. Speed and impulse are converted to m/s and newton-seconds.

- **The whole hit.** What the solve did to a pair that was only approaching is kept for one tick. If the pair enters on
  the next, the enter reports the larger closing speed and both ticks' impulse and normal. Nothing older is kept, so a
  pair held short of touching tick after tick (a rider on a platform lowered under it) does not add its weight up, and
  a hit that took several approach ticks reports only the last of them. A stay reports its own tick.
- **Impulse is the contact's**, equal and opposite on the two sides. A light body under a heavier one takes only a
  share of it (see Shares), so its velocity changes by less than the impulse says, and the contact below it reports
  less than the whole weight above.
- **Sleepers.** Their kept contacts report speed zero and the impulse they were holding.
- **Points.** The narrow phase puts the points of an approaching manifold on the moving body, so `contactOf` moves the
  reported ones onto what they meet, each manifold along its own normal. The solver's points are not changed.

### The contact

A `collisions::Contact` holds the translation that moves the first collider out (`minimumTranslationVector`), up to
four points and a depth for each. `advance` is how much of the depth the first collider's sweep accounts for, and
`overlap()` is the rest: how far the shapes are into each other now, negative while they are still apart.

- A box or hull face manifold also reports the points of the other face within `contactMargin` (0.1) short of the
  reference face, with a negative depth. A face about to land flat then has its late corners stopped where they
  arrive. The deepest point takes the contact's overlap and the others keep their distance from it.
- For a box or hull pair resting face on face the normal is snapped to the reference face's own
  (`Polytope::faceOnDirection`), so it does not carry EPA's rounding.
- A swept query stretches the first collider's `SupportShape` along the sweep. Round pairs answer it from their
  closest points and the sweep's closing distance (`findRoundApproach`).
- The shortest way out of a sweep through something thin can be on through its far side, or past an edge. When EPA's
  push goes on along the sweep by more than a tenth of `contactMargin`, or reports more than `contactMargin` of
  overlap, the contact is measured where the pair meets instead. A pair already overlapping, by no more than
  `contactMargin`, takes the contact it has now. A pair apart is swept only to just past `collisions::timeOfImpact`
  (a bisection on GJK), where the way out is back, so the normal and the distance left are the ones at the first
  touch, however the other shape is turned or how far it reaches. A shape already deeper in did not sweep through
  anything, and keeps the contact EPA gave it.

### The solver

`ContactSolver::solve` resolves one island's contacts together (`ContactSolver.h`), with the island's joints
relaxed in the same passes (see [Joints](#joints)). Every contact point is a
constraint along the normal and two tangents, each keeping the total impulse it has applied so a later pass can
take some back. Static geometry is one body with no inverse mass. In order:

1. **Bounce.** Pairs with restitution trade their closing speed first, one pair at a time and again while any is
   still closing at `minBounceSpeed` (two units a second) or more, up to 16 sweeps. A ball striking a row of
   touching ones so hands its speed along and sends the last one off. Only a point that touches, or reaches the
   other shape this tick, bounces.
2. **Warm start.** Each pair starts from the impulses it ended the last tick with (`CollisionSystem`'s contact
   cache, keyed by the collider pair), where the normal still agrees and a point is still about where it was. A
contact of one point both ticks keeps its impulse wherever the point has moved.
3. **Velocity passes.** 32 passes over the constraints, alternating direction. Each resists rolling, then holds
   sliding, then stops the points closing, so the normal impulses have the last word. A point short of the other
   shape may close the distance it has left this tick and no more, and a point that bounces (see Bounciness) is
   made to leave at its bounce speed.
4. **Settle.** A pass up from the ground stops each body on the one holding it up as on static geometry, friction
   included, for contacts within 45 degrees of vertical. The impulse joins the contact's total, so the next tick
   starts with the body below carrying it.
5. **Separation.** Four passes move the bodies out of overlap, 0.8 of what is past `penetrationSlop` (0.0005) a
   tick, as a push kept apart from the velocity so it adds no speed, and the settle pass runs again on the pushes.
   A resting pair stays the slop into each other, so its contact is an overlap the narrow phase measures.
   The turn a push gives a body turns its angular velocity too, joints' drift corrections included. A spin left
   in the world would end up about other axes of the body: cheap spin about a thin body's length would become a
   tumble with far more energy. A body with locked rotations drops the locked part of the turned spin, and is
   scaled down if the rest holds more energy than before the turn.
6. **Finish.** Each contact that carried load records its support (see the step above), the impulses go to the
   cache, and velocities and pushes are written back. A body held on a face (three points or more) or on a rolling
   contact has spin within `restAngularSpeed` of its support's dropped, so it comes exactly to rest.

What the constraints are made of:

- **Friction** is Coulomb: at each point it holds up to the coefficient times that point's normal impulse. The
  coefficient is the geometric mean of the two sides', and one side's own where the other has none. A side's is its
  material's, else its body's; static geometry without a material has none.
- **Rolling resistance** applies when either collider is a sphere, a capsule or a cylinder: an angular impulse up to a
  tenth of the friction coefficient times the shape's world radius times the load. A capsule or cylinder lying along a
  two-point contact (for a cylinder, one whose points lie along its axis) rolls only about its own axis. A cylinder whose contact normal is within 45 degrees of its axis
  stands on a cap and has no rolling resistance, so it rests like a box.
- **Restitution** applies between two bodies only. It is full for a body in flight or one struck level with its
  support, and falls linearly to none as the hit presses a resting body into its support, reaching zero at 45
  degrees. The pair takes the lesser of its two sides.
- **Bounciness** is a side's 0 to 1, its material's or else its collider's own, and a pair takes the larger of its
  two, so a bouncy ball bounces on a plain floor. A terrain has only what its ground's material gives it. Two moving bodies whose restitution is 0.75 or more (hit about level) keep the
  exchange of step 1, at the bounciness if that is more. Otherwise, where the bounciness is more than the pair's
  restitution (always against static geometry), it replaces the exchange: each point that touches or reaches the other
  shape this tick, and struck at `minBounceSpeed` or more, leaves at the bounciness times that speed, solved with the
  other points so a box landing flat rises without spin. The speed struck at leaves out the gravity the tick added, or
  a perfect bounce would climb. Friction and points bounced together could still hand a tumbling box energy, so a body
  that bounced off static geometry and is linked to nothing that moves is scaled back to the kinetic energy it struck
  with (`limitBounceEnergy`), as seen from the fastest kinematic surface it bounces off; a body that bounces off another
  dynamic body is not held so. A point so bounced starts from no
  cached impulse, caches none (it is reported as bounce impulse) and holds nothing up. The bounce is made where the
  body is found, so it can turn back short of the surface by up to one tick's travel.
- **Shares.** A resting body pressed into its support by a heavier one, within 45 degrees of the support normal,
  takes only the share of each impulse that the mass ratio gives it (`shareTakenBy`), as if it weighed what
  presses on it; its support takes the rest. A stack then settles as one of equal bodies does whatever its masses.

**Fast hits on static geometry.** Rotation is not swept, and a corner contact can cancel a fast body's velocity by
spinning it through radians in one tick, leaving its center to carry on through the other shape. A contact with
static geometry therefore draws its levers in toward the body's center of mass, and the differences between its points'
depths with them, until one impulse at the middle of the points it reaches turns the body by `maxUnsweptTurn` (0.12
radians). For a bounce it is the impulse that bounces the body, which changes its whole closing speed and more. The
direction of the spin is kept. That measure leaves out friction and the turn that lays a face flat, so a hit can still
turn a body further. The levers are drawn in only when the body closes by more than the half thickness of its thickest
collider in a tick (`halfThicknessOf`, which turning the scene does not change), so slower drops and toppling are not
held. A face landing flat and a sphere turn nothing by that measure. Contacts with a terrain or a static mesh are
left as they are.

**Static geometry.** The static body is the island's slot zero (`staticSlot`). It never moves, so the solver leaves
it out of relative velocities and pushes and gives it no impulse. That changes no result: its velocity, spin and
push stay exactly zero either way.

**Precomputed turns.** This is the one place the solver's arithmetic is not the plain formula, and it is not bit for
bit with it. An impulse `j` along a direction `d` at arm `r` turns a body by `I^-1 (r x (j d))`. Each `SolverPoint`
computes `I^-1 (r x d)` once per tick for its normal and both tangents, on both sides (`normalTurn`,
`tangentTurn` and the `other` versions), and the velocity passes then add `j` times that, through `applyTurning`.
In exact arithmetic the two are equal. In floats the multiply happens in a different order, so the spin each pass
leaves differs in its last bits.

- **What it changes:** individual runs, not behavior. A pile settles the same way and to the same tolerances, but a
  chaotic sequence (a tower collapsing, a ball rolling on a ridge) amplifies the rounding, so a recorded run does not
  replay exactly against one made before the change. The suite compares physics with tolerances, so it is unaffected;
  a test that pins an exact float from the velocity passes would not survive it.
- **Where it applies:** only the 32 velocity passes (relax and friction), where nearly all impulses are applied.
  Bounce, warm start, settle and separation still turn each impulse through the inertia.
- **Why:** on the Terrain Basin scene the velocity passes were a third of the single-threaded tick, and the
  matrix multiply in each impulse was the largest part of them.
- **To undo it:** have `relax` and `holdSliding` call `apply` with the impulse vector again and drop the turn fields.
  Nothing else depends on them.

### Joints

A `HingeJoint` (data only, in `ECS3DData`) is solved inside the island solver, so a jointed assembly and the
contacts on it settle together.

- **Gather.** `CollisionSystem::fixedUpdate` reads the `HingeJoint` on each object's own components (never a parent's)
  once per tick, serially. Side A is the owner's `PhysicsSystem::simulatedBodyOf`, side B the connected object's, or the
  world when the uuid is nil. A joint is inert, with no log, when the uuid names no object, when B resolves to no body
  and its object has no `Transform` (a joint to a static object, with a collider or without, holds A to that object's
  frame), when both sides are the same body, when neither side is dynamic, when the owner or a body's object has no
  `Transform`, or when A's world anchor or axis is not finite. The connected object is looked up with
  `ObjectManager::getObjectByUUID`, and a scene with no joints does no joint work.
- **Binding.** A joint holds the pose it is first solved in. `m_jointBindings`, keyed by the component, keeps the anchor
  and axis in B's frame (position and orientation, no scale; a static B's own transform), or in world space when B is
  the world, and the impulses the joint ended the last tick with. A missing entry, or one whose owner, connected uuid,
  anchor, axis or frame body differs from the component's now, binds again from the current pose; an entry for a joint
  not gathered this tick is dropped, and `reset` clears them all, so each run binds from its start pose. Side A's world
  anchor and axis come from the owner's transform every tick (the anchor through the owner's position, rotation and
  scale, as a child's position goes) and B's from its current frame, so a joint follows a static object that moves, and
  a sleeper held to one wakes when that object's `Transform::getWorldUpdateID` changes. The binding also keeps one
  reference direction across the axis, in the owner's frame and in B's, which is what the limit angle is measured
  against; a change of the limits never rebinds, so angle 0 stays the bind pose, while a change of the anchor, axis
  or connected object rebinds and so moves angle 0. None of this is serialized or
  replicated.
- **Collision filter.** A jointed pair collides only when `collideConnected` is set. The pairs are sorted once per tick
  (keyed by the body, or for static geometry the object) and `forEachCandidate` skips them beside the assembly check,
  so the narrow phase, the events and the solve never see them.
- **Islands.** The union-find links the islands of a joint's two dynamic bodies, and a jointed body with no collider
  gets a node of its own, joined to the body it is nested under as a collider's edge is. Each joint is solved in the
  island of its dynamic body, and a joint whose bodies all sleep is left out. `solveIsland` builds the world-space
  `JointPair`s after `liftOutOfStatic`, so they use the poses the solve starts from, and the impulses each ends with go
  back to the bindings serially.
- **Rows.** Per joint the solver computes once per tick the arms from the two centers of mass, the 3x3 point effective mass
  `(1/mA + 1/mB) I - [rA]x IA^-1 [rA]x - [rB]x IB^-1 [rB]x`, two unit directions perpendicular to A's world axis and
  their 2x2 angular effective mass. The point row (relative anchor velocity to zero, an accumulated vector impulse) and
  the two angular rows (relative spin on each perpendicular direction to zero) are warm started from the last tick,
  then relaxed in every one of the 32 velocity passes: after the contacts going forward and before them coming back,
  so a change still travels both ways. A joint takes a full share, never `shareTakenBy`. The settle pass changes a
  wheel's velocity without its joints, so the joints take four more passes after it. A matrix is inverted only when
  its determinant is a fixed fraction of the trace's power, so the guard holds at any scale; a joint whose anchors,
  axes or gap are not finite is left out of the solve.
- **Limits.** With `limitsEnabled`, the hinge angle is the turn from B's reference to A's, both flattened across A's
  axis (`atan2` of the axial part of their cross product over their dot), positive right-handed about the axis,
  unwrapped about the middle of the limits so a range of up to a full turn has no jump inside it; a reference along the
  axis leaves the hinge unlimited that tick. The solver orders the pair (lower is the smaller). Two one-sided rows about
  the axis, solved in `relaxJoint` beside the angular rows through the axial effective mass, bound the relative spin `w`
  per tick: `w >= min(lower - angle, 0)` and `w <= max(upper - angle, 0)`, so a body may approach a limit only as far as
  is left this tick and not at all once at or past it. Their impulses are accumulated, clamped to their sign, and always
  present while limits are on, so a body well inside its range moves as an unlimited hinge does; equal limits make a
  two-sided window and hold the angle. The net limit impulse rides in the axial part of the joint's angular impulse, so
  it warm starts the row of its own sign.
- **Drift** is corrected in the separation passes, never with a velocity bias: each pass drives the anchor gap to zero by
  `separationShare` of its starting gap, and A's axis toward B's (the turn `cross(axisA, axisB)`, which is already off
  the hinge axis) the same way, through `applyPush` and the same effective masses, accumulated and unclamped. The
  velocity rows therefore stay exact and a joint adds no speed. Overshoot of a limit is corrected the same way: a
  one-sided push about the axis toward `separationShare` of the overshoot, through the axial effective mass.
- **Bearing damping** removes `min(1, bearingDamping * dt)` of the relative spin about the axis once per tick before the
  passes, through the axial effective mass. It is not warm started, so it brakes a wheel without fighting the rows.
- **Support.** The joints on a body hold it up as a contact does when their velocity impulses on it add up to a
  direction past `sideContactNormalY` and an upward part of at least `jointCarryShare` of the body's weight over the
  tick: the body is not falling, its next support normal is that direction when it is flatter than the one it has, and
  it counts as steady. Direction alone is not load, so a cart in free fall is never resting. A chassis on jointed wheels
  is so resting, and a resting cart can sleep.

The solve is a Gauss-Seidel sweep, so it converges as fast as the mass ratio allows: the cold first ticks of a chassis
four times the mass of its four wheels sag the anchors a few thousandths of a unit before the warm start settles them.

The Welcome scene's cart (`buildRollingCart` in `DefaultWelcome.cpp`) is a chassis on four cylinder wheels (radius 0.5,
tire width 0.3), each hinged to the chassis, siblings under a root with no body; `DefaultWelcomePhysicsTest.cpp` rolls
it down its ramp and pushes it.

### Sleeping

A pile at rest is still solved every tick for contacts that change nothing, so bodies that have stayed at rest
long enough sleep. The state is runtime only on `RigidBody` (`isAsleep`, its sleep group, its rest count), never
saved or replicated.

- **Falling asleep.** After the solve, `CollisionSystem::sleepRestingIslands` looks at each solved island. A body is
  at rest when it is supported this tick, steadily held (`RigidBody::isSteady`, which the solver writes: on a face of
  three points or more or a rolling contact, or at three points or more between its loaded contacts, as a box with an
  edge on the ground leaning on another is; not balanced on one edge or corner), slower than `sleepSpeed` (0.05 units
  per second) and turning slower than `sleepAngularSpeed` (1 degree per second). When every body of an island has
  been at rest for `sleepSeconds` (0.5) in a row, the whole island sleeps as one group, with its velocities zeroed.
  One restless body keeps its island awake. The bodies of an island's joints count with the rest, so a jointed
  assembly sleeps as one group.
- **Asleep.** `PhysicsSystem` does not move or accelerate a sleeper. The sweep does not test a pair with no awake
  body in it (two sleepers, or a sleeper and static geometry): the pair is recorded as `sleeping`, is not solved,
  keeps last tick's touch for the collision events (so a resting pair keeps reporting stay), and its cached impulses
  are kept for the warm start when it wakes and for `contactOf`.
- **Waking.** Any of these wakes the body's whole group:
  - a queued force, or a change of velocity, angular velocity, mass or gravity (the `RigidBody` setters);
  - a move of its transform from outside (`PhysicsSystem` compares the world update id against the one at sleep);
  - a change of its own collider's bounds, layer, mask or trigger flag;
  - a move of its collider under another body (both the group it slept with and the new owner's wake);
  - one of its group's colliders taken away (its object removed, or its collider or body), since the rest may have
    rested on it;
  - any change to the static colliders' bounds, layers, masks or trigger flags, a terrain's revision, or a static
    mesh's pose or geometry revision (`wakeChangedSleepers` hashes them). It wakes every sleeper, since a pile may rest
    on what changed, so a static collider a script moves every tick keeps the whole scene awake;
  - a joint to an awake body, or to a static frame that moved (`wakeJointedSleepers`, before the sweep and again before
    the solve), so a joint never spans an awake body and a sleeping one;
  - an awake body touching or about to meet it (`wakeTouchedSleepers`, after the narrow phase). The woken bodies'
    untested pairs are then tested as the sweep would have, which may reach more sleepers, before the islands are
    built, so the woken pile is solved with all its contacts that tick. Pairs are found from bounds swept before
    the wake, so a pair only the woken body's first gravity step would reach is found the tick after.
- **Catching up.** A sleeper `PhysicsSystem` passed by this tick is marked (`hasSkippedStep`). Woken later in the
  tick it takes `PhysicsSystem::catchUp`: the support bookkeeping and gravity the step would have given it. It moves
  nowhere, since it had no velocity, so it falls from the tick it wakes, as an awake body would.

What it changes: a resting pile stops creeping by float noise, and bodies that would have kept drifting slower than
the thresholds stop. On the Terrain Basin benchmark (`BasinBenchmarkTest`) about half the bodies are asleep after
20 seconds. Most of the awake ones are held in islands by a few that lean on an edge or still roll.

### Narrow phase

`NarrowPhase.h`'s `findContact`, `intersects` and `approaches` are the entry points. GJK and EPA query each
collider through a `SupportShape` refreshed once per call, and `findContact` starts EPA from the sweep's witness
simplex while neither collider's world update id or geometry revision has moved since. A pair of spheres and
capsules skips GJK, since a sphere is a capsule with a zero-length core segment. That pair is solved from the
closest points between the two core segments, treated as two spheres. Parallel overlapping capsules report two
manifold points. Every other pair goes through GJK/EPA, where a capsule's contact feature is its cap points facing
the other shape, clamped onto a box's footprint. A cylinder's is four spaced points on the rim of the cap facing the
other shape when that cap is flush: the cap rim's reach along the contact normal exceeds the lowest of the four samples
by at most `1e-3 * max(r, 1) + 0.02 * 2r` (the cap diameter, whatever the height). Otherwise it is the rim points
reaching furthest toward the shape (two lying on its side, one tilted onto a rim edge), taken in within a tolerance
scaled by the cylinder's length, or the contact margin if larger, at most `Contact::points` wide. Depths are measured
from the deepest point emitted. A cylinder paired with a capsule or another cylinder clips the two shapes' touching
features as a hull pair does, then pulls every point within the contact plane into the cap disc of each cylinder that
is flush on a cap (the same test as above), alternating between the two discs for a cap on a cap. A tilted cylinder is
not clamped. Points farther from either solid than the overlap plus 0.02 times the smaller radius are dropped, since the
clip can return points of a wider feature that touch neither; if none remain, the deepest touching-feature point stands
alone. Near-duplicates are dropped and at most four points are kept, spread apart. The result can depend on the pair
order. Two parallel lying round features (parallel cylinders, a capsule beside a cylinder) touch at
both ends of the stretch they share, since two lines have no area to clip. A cylinder is not a round shape for the
analytic path, so every pair holding one goes through GJK/EPA. Against terrain a cylinder takes the terrain polytope
path with its own query points (see [terrain.md](terrain.md#physics)).

EPA grows its polytope in double precision, winding each new face from the horizon edge it replaces. The closest
face's distance bounds the depth from below, and the support along its normal from above, since moving by that
support distance separates the pair along that normal. EPA converges when the two agree to within a few float ulps
of the support point, and reports the best measured support translation: an exit short of convergence (a repeated
vertex, a face with no reliable normal, the iteration cap) measures every remaining face normal and takes the
least. The answer therefore never depends on which of several equally furthest corners a support function returns,
which `EpaConvergenceTest` pins against an exact separating-axis depth. A flat GJK tetrahedron, which touching
shapes give, starts from the triangle holding the origin plus the support above it, or reports no overlap when no
triangle holds it; an overlap within the convergence band is reported as no contact, since the shapes only touch.

A box or hull face manifold is the overlap polygon of the two faces: the incident face clipped to the reference
face's side planes and cut at the reference plane, on the incident face (so at its depth, which differs from the
reference face's only by a tilt), reduced to at most four corners, the deepest and the three that cover the most
area. A small face on a larger or turned one so keeps its whole footprint, and two faces crossing at an angle keep
the corners where their edges cross.

`collisions/SupportFaces.h` returns a box's or convex mesh's world-space planar faces (outward normal,
counter-clockwise corners, center; coplanar hull triangles merged in the hull's own space) with `faceToward` and
`clampToFace` queries. The contact response does not use them. `collisions::warmContactCaches` fills a static
collider's lazy caches (box world frame, hull face normals and support faces) before the islands read it in
parallel.

`queries/HullQueries` answers raycasts and sphere overlaps against a convex hull exactly, orienting each face away
from the hull center so a mirrored transform still works. `SceneQueries` answers a cylinder in place: its side
and flat caps for raycasts, the closest point on the solid for sphere overlaps. Both queries skip trigger
colliders unless the caller sets `includeTriggers`, so a checkpoint volume does not block sight lines, picks or
blasts. The library operates on `ECS3DData` via accessors.

`raycastAll`, `shapeCast` and `overlapShape` (`queries/ShapeQueries.cpp`, types in `data/SceneQueryTypes.h`) follow
the same layer, trigger and ignore rules. A shape is a sphere, box or capsule carried by a probe: a collider on an
object no manager holds, moved without noting `objectJournal`, so the narrow phase tests it as it stands. A sphere
cast against a sphere or capsule is a ray against that shape grown by the radius. Other pairs run
`collisions::timeOfImpact` over only the stretch where the two bounding boxes can meet, since its bisection is
relative to the sweep's length, and read the normal and point from `findContact` just past the touch. A shape that
starts overlapping hits at distance 0 with the normal against the cast.

Terrain has no surface to sweep against, so a cast walks the shape along. It skips a voxel at a time, only over samples
that prove nothing there can overlap: the field's distance cannot say that, since a heightmap column two samples from a
wall reads saturated air. Where the proof fails it steps by the shape's thinnest half extent, held between 0.125 and
0.25 voxels, and bisects the first step that overlaps. A graze shallower than a step can be missed. The walk gives up
after 16384 steps: 16384 voxels over open air, 2048 to 4096 skimming the ground. A sphere of 3 voxels' radius or more is
also tested at points on its front half, 0.5 voxel apart (at most 4096, so coarser past about 13 voxels), since its
center can read saturated while its surface is in the ground. It can so touch before `overlapSphere` would. A feature
narrower than the points' spacing can fall between them: up to that radius the cast stops a fraction of a voxel late,
and past it (the points are then about 0.039 of the radius apart) a thin spike can be passed altogether and the ground
under it reported. A capsule with a radius above about four voxels (the field's band) notices terrain only once its
segment is within about four voxels of it, in casts and overlaps alike, so it can reach into the ground first.

### The query bounds tree

`SceneQueries` does not try every object. `queries/QueryCache` keeps a `BoundsTree` of the world boxes of one
manager's colliders. It only picks candidates; the exact shape tests run on live data, so answers match
the `BruteForce` twins of the queries, the tests' reference, bit for bit. A shape cast asks the tree for a box carried
along a ray.

A query first refits the listed objects (and descendants) that `objectJournal` names and forgets the unlisted
ones, so the cost follows the number of changes. It scans the whole manager on the first query, after a load or
restore (which a scene stop does) and when the journal has overflowed. A transform change must go through
`Transform`, and a collider geometry change through `Collider::invalidateBoundingBox`, or queries miss it.

Terrain, flattened boxes or hulls, and hulls whose face planes do not close around their vertices have no
trustworthy box, so every query tries them, and a ray query with one runs in list order, not nearest first, as a
terrain raymarch depends on the reach it is given. Ties go to the later object in list order, and overlap
results come in list order.

## Contact clipping

`sim/collisions/ContactManifold.h` builds contact points for two convex shapes from
plain vertex spans. Each shape's touching feature is the vertices within a tolerance of the extreme one along
the contact normal. The side with more points is the reference polygon; the other side is ordered into a
polygon, clipped to the reference's edge planes (Sutherland-Hodgman) and projected onto its plane. Features
with no area reduce to one point midway between their closest points, except two lines within about a degree of
parallel that overlap along their length, which give the two ends of the overlap, laid on the reference line's plane.
A pair holding a convex mesh collider and a box or another hull takes its manifold from
`referenceFaceManifold` (`FaceManifold.h`), built the way the box pair is. Each shape offers its face normals
(`hullFaceNormals` for a hull, skipping slivers). The side whose face is more nearly parallel to the contact
normal is the reference, and alignments within `faceAlignmentTie` tie, going to the first collider. The box pair
uses the same band. The reference polygon is the convex hull of the touching vertices projected along the face. The
other side's touching face, or an edge of it, is clipped to the reference polygon's side planes
(`detail::clipToPolygon`, shared with the clipping above) and cut at the reference face's plane. A point within a
tolerance scaled to the coordinates' magnitude of a side plane counts as on it, so an edge lying on one is not split
by rounding. A corner, or an edge or face that clips to nothing, is clamped into the polygon instead. The overlap
polygon can have more than four corners, and then the deepest is kept with the three that cover the most area. The box
pair goes through the same function. So a box-shaped hull makes the same `Contact` a box does. A side with no faces
falls back to the clipping above.
A pair holding a capsule and a hull takes its manifold from that clipping in `Polytope`, at most
`Contact::points` wide, with the capsule's cap points or the cylinder's feature points as its feature. So a capsule or
cylinder lying along a hull edge gets the two-point overlap too.

## Inertia

`sim/InertiaTensor.h` computes each collider shape's world-space mass distribution: volume, centroid
and second moment per unit mass. It combines a body's colliders by volume share into one per-unit-mass inertia
tensor about the body's center of mass, with the parallel-axis theorem. `PhysicsSystem::worldInverseInertia` inverts it
for a body, so a sphere, capsule, cylinder or hull spins and tips as its own shape does. A body with no usable collider
falls back to the box of its scale.

## Hull validation

`ConvexHullValidation.h` holds `isValidConvexHull`, which checks a hull's structure but
not its convexity: vertex and index counts within the limits, finite vertices, every index naming a vertex.
`makeUnitCubeHull` is the default hull for a collider.

## Terrain

The `Terrain` component is a `Collider` that names a signed distance volume by uuid. It is a static broad-phase edge
that meets only dynamic bodies, and it ignores any `RigidBody` on its object. The sweep, solve and lift treat its
contacts like any other static contact, with the contact index as the solver's warm-start `subIndex`. The contact
generator (`collisions::findTerrainContacts`), fast-body tracing, deep penetration, scene queries, thread safety and
the known limits are in [terrain.md](terrain.md#physics).

## Static mesh collider

A `StaticMeshCollider` is a static surface (`Collider::isStaticSurface`), as terrain is: its object's rigid body is
ignored and it is never a trigger. One with no mesh takes part in no pair (`collisions::isInert`).

Rays and sphere overlaps (`queries/MeshQueries`) find its triangles, under any offset, rotation and scale. A ray meets
front faces only, the counter-clockwise side as seen in the world (a mirroring scale turns the winding back). A mesh
has no inside: a ray that starts behind a face passes through it, and none reports distance 0 for being enclosed. The
ray test is watertight, so a ray along a shared edge or through a shared vertex cannot slip between triangles, and a
tie between triangles goes to the lower index. Under a zero scale that turns a triangle into a line, a ray does not meet it. A sphere overlaps when any triangle comes within its radius, from
either side. Its bounds in the query tree are those of its triangles' box in the world.

`overlapShape` and `shapeCast` (`queries/MeshShapeQueries`) take each triangle near the shape or its path exactly: a
box by the separating axes over the whole cast, a sphere as a ray against the triangle rounded by its radius, and a
capsule as the same ray against the prism the triangle sweeps along the capsule's core. A shape that touches a
triangle from either side overlaps, so a cast from there hits at distance 0. Otherwise a cast meets the mesh from in
front only, judged per touch: among the triangles touched at once, one must not be left through its front (as a ray
requires) and one, the same or another folded behind it along an outward edge, must have the contact on its front. A
single triangle is both at a face; at an edge sharper than a right angle two share the work, so a closed mesh is not
passed through there. A cast passes through a face it comes at from behind, and does not meet the rim of an open
single-faced sheet while moving even slightly away from its front, as a cast angled a little upward toward a floor's
edge from above does. Among triangles touched at once the one squarest to the contact answers, which keeps a flat floor's normal at its shared
edges and corners. A cast that starts inside a concave closed mesh can still meet a sharp inward edge or notch
from the solid side, since the two faces there read as a touch.

The two kinds of static surface share one path through `CollisionSystem`
([StaticSurface.h](../../source/libs/sim/collisions/StaticSurface.h)): each pair gives several contacts from the
dynamic body's view, told apart by `subIndex`, its loop over pairs runs in parallel, and a body lifted out of static
geometry is measured again by the closest normal. A change of mesh, pose, layer or mask wakes the sleepers.

**Faces** ([MeshFaces.h](../../source/libs/data/objects/components/collisions/MeshFaces.h)). The mesh is queried as
convex polygons: coplanar triangles joined across edges, or lying along each other at a T-junction, become one face, or
a few where the plane is not convex, and copies of a triangle count once. Faces are built with the mesh, and so the
answer does not depend on how a plane is cut. A plane keeps its separate triangles where joining them would lose a
piece of its rim.

**Contacts** ([MeshContact.h](../../source/libs/sim/collisions/MeshContact.h)). Each face within reach, the move of
the tick plus the contact margin in any direction, is met in world space by itself and gives its own distance and
direction. So a surface the body meets only after another has turned it is already in the solve. A face pushes from
its front (counter-clockwise; a mirrored world scale turns it over so the outside stays outside), and only a body
whose reference point is in front of it or came through it in the tick's move. The reference point is inside the body
(a hull's centroid, otherwise the shape's center). A face larger than the body's reach is cut to it first.

- **Directions.** The face's normal, or across an open rim or a ridge turned 5 degrees or more (judged after scaling)
  anything between it and the neighbor's. Across a flat, concave or slighter seam the faces answer alone, which is why
  nothing catches on a floor.
- **Apart.** The direction to the nearest point. For a fast body it is the one of the separating directions that the
  move closes last, where the two will meet, so a body is not held off a ledge it goes past.
- **Level with a rim.** A mesh knows nothing of what lies beside it. A body sliding at a face from beside it (at least
  0.002 a tick along it), its underside nearest the rim no more than 0.02 under the face's plane (and 5 degrees of
  slope more per unit it is still short of the rim) and coming down on it no steeper than that, is held by the face
  and not by its rim, so flush or nearly flush meshes are crossed as one. Only a rim crossed sideways counts, not one
  crossed up or down along the world's y: over the top of a ledge's side a body is not beside it, and that side's push
  alone would let it through a gap it should rest across. So two wall meshes stacked flush, or two on a slope over 45
  degrees, are not crossed as one up or down.
- **Low lips.** A body sliding in the same sense that would move past an open rim, or a ridge turned 45 degrees or
  more, no more than 0.205 above its lowest point is lifted onto the face instead, and the wall below pushes nothing.
  Speed gained from stopping at a sill threw bodies several units up. This lets a fast body climb a 0.1 or 0.2 lip
  that box colliders can stop it at.
- **Overlapping.** The shortest way off the face that its edges allow. The depth is measured along that direction. A
  body whose reference point came through the face is pushed back along the face's normal, however small the face.
- **One push for one overlap.** A touch is dropped when another's push already keeps the body clear of its face, which
  keeps a body over a trench or past a table's side from being thrown out through the wall.
- **Points.** The body's side toward the direction, clipped to the face. A cylinder's or capsule's side that lies
  square to the direction is a line, which also gives both ends of its stretch along an edge of the face: one end
  alone turned a fast cylinder about it and threw it several units. Contacts within 5 degrees of each other become one
  of at most four spread points (a sphere keeps one). The deepest 8 are kept, then ordered by direction, so that warm
  starting follows a contact as depths trade places.

**Cost.** A face is looked at once, and each touch is held against a bounded number of planes, so the work grows with
the faces in reach. A body moving fast looks first at what is near, then at the rest of its reach, leaving out the
parts of the mesh that lie behind the planes already found. Ground with many directions to it (rough ground under a
large body, the inside of a bowl crossed at speed) has as many faces to look at.

A fast body stops at a wall one triangle thick. The throws in
[MeshThrowLongTest.cpp](../../source/tests/integration/MeshThrowLongTest.cpp) hold bodies on a mesh inside the
same places as on box colliders, and [MeshDropTest.cpp](../../source/tests/integration/MeshDropTest.cpp) drops every shape against slabs.

Limits, as [MeshOracleTest.cpp](../../source/tests/integration/MeshOracleTest.cpp) measures them against convex colliders: a body
that rotation carries behind a face without its reference point crossing it is not pushed out; faces are met one at a
time, so a few shallow poses in a hundred at a corner are pushed further than need be, most for a thin disc; a gap
contact is a plane at one direction, so a fast body passing close by a rim, other than level with its face, can be
slowed by it. A fast cylinder meeting a step as high as its middle can be left leaning on the edge, which box colliders
do not do. A capsule moving 2 a tick is still thrown by lips of a hundredth or two, and 5 units up by an edge of half a
unit; a box that fast climbs such an edge from about one start in 200. The depths and heights of a level body and of a
low lip are lengths in world units: they do not shrink with a small mesh, whose steps of that size are crossed. One box
in sixty left across a seam uneven by 0.005 to 0.02 can stay awake. A body on rough ground takes one contact per
differing face direction, each of which the solver pays for. Past a fixed budget of work, which only meshes piled on
themselves reach, edges stay outer and triangles stay apart. Coordinates are floats: thousands of units from a mesh's
own origin, T-junctions are matched to within rounding there.

[MeshPhysicsLedgeTest.cpp](../../source/tests/MeshPhysicsLedgeTest.cpp) has a disabled benchmark: 200 mixed bodies on 100,000
triangles, beside the same on a box floor.

Every object carries its own copy of its mesh in a file and in a snapshot, however many share one in memory: 100 copies
of a 100,000 triangle mesh make 240 MB of project file. A message over `TransportBackend.MaxMessageBytes` (64 MiB,
see [transport.md](transport.md)) is not sent, so a scene with about 14 objects at the largest mesh, or about three
dozen with a 100,000 triangle grid, never reaches a client. The server logs the refusal; the client stays connected
with nothing to show, and a snapshot it asks for after an edit is refused the same way.

## Convex mesh collider

The `ConvexMeshCollider` component (`data/objects/components/collisions/`) holds its
hull inline, as local-space vertices and triangle indices. The server therefore works without the model the
hull came from. Its `sourceModel` field only records where the hull was built. A fresh one is the unit cube
and places itself like a `BoxCollider` with the same offsets. Its `setHull`, `loadFromJSON` and `unpack`
refuse an invalid hull and change nothing. Before it allocates, `unpack` bounds each count. It caches its world
mass distribution, filled by `InertiaTensor`'s `hullOf` and keyed on a counter its world vertices bump when
they rebuild. The narrow phase, scene queries, scripts and the inspector all handle it, as their own sections
describe.
