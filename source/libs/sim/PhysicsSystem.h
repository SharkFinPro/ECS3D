#ifndef PHYSICSSYSTEM_H
#define PHYSICSSYSTEM_H

#include <WorldUnits.h>
#include <glm/gtc/quaternion.hpp>
#include <glm/mat3x3.hpp>
#include <glm/vec3.hpp>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

class Object;
class ObjectManager;
class Transform;
class RigidBody;
class UnsweptMoveTest;

class PhysicsSystem {
public:
  // Moves every body by its velocity, then adds the tick's queued forces and gravity to that velocity. The
  // contact solver in CollisionSystem::fixedUpdate runs next and answers them before they move anything. A velocity
  // or position written since that solve is not swept yet, and a move that could so jump through something waits.
  static void fixedUpdate(const ObjectManager& objectManager, float dt);

  // The body that moves the object's collider: its own or the nearest ancestor's. A terrain is static, so an object
  // whose own collider is a terrain has none, and a body on a terrain object is never simulated, so it is none to
  // the colliders below it as well.
  [[nodiscard]] static std::shared_ptr<RigidBody> simulatedBodyOf(const Object& object);

  // What a tick adds to a body's velocity under its gravity. Velocity is a displacement per tick, so an
  // acceleration adds a * dt * dt: that makes the fall distance after any time the same at every tick rate. The
  // gravity is in meters per second squared, so it is scaled to world units.
  [[nodiscard]] static glm::vec3 gravityStep(const RigidBody& body, float dt);

  // What fixedUpdate would have done this tick to a sleeper it passed by, for one woken later in the tick: the
  // support bookkeeping and gravity. A sleeper has no velocity, so the step would have moved it nowhere, and a force
  // queued after fixedUpdate waits for the next tick as it would on an awake body.
  static void catchUp(RigidBody& body, const Transform& transform, float dt);

  // A change of velocity at position, in units per tick like the velocity it is added to. Mass does not scale
  // it: off the center of mass it turns the body as far as an impulse of mass times the change would. The spin is
  // stored in degrees per second, which is what needs dt.
  static void applyVelocityChange(RigidBody& body, const Transform& transform, const glm::vec3& velocityChange,
                                  const glm::vec3& position, float dt);

  // In mass times units per tick (not the SI impulse of ForceMode::impulse), so the same impulse moves and turns
  // a body of twice the mass half as far.
  static void applyImpulse(RigidBody& body, const Transform& transform, const glm::vec3& impulse,
                           const glm::vec3& position, float dt);

  // A body's gravity is in meters per second squared, and the engine's content is authored at this many world units
  // per meter.
  static constexpr float unitsPerMeter = worldUnitsPerMeter;

  // The server's fixed tick.
  static constexpr float referenceStep = 1.0f / 50.0f;

  // Degrees per second. Spin a resting body still carries relative to its support below this is dropped,
  // and any spin below it is too slow to turn a body at all.
  static constexpr float restAngularSpeed = 0.01f;

  // The inertia cache is per thread and only trusted within a tick; every thread that resolves contacts clears its
  // own before its first response of the tick.
  static void clearInertiaCache();

  // Per unit mass, as a change of velocity turns the body whatever its mass, from the shapes of the body's
  // colliders (InertiaTensor.h), and zero about the axes its rotation is locked on. Empty for a body too degenerate
  // to invert, which then gets no angular response.
  [[nodiscard]] static std::optional<glm::mat3> worldInverseInertia(const RigidBody& body, const Transform& transform);

private:
  static void stepKinematic(const Object& object, float dt);

  // Whether the object's body is its own and one physics moves.
  [[nodiscard]] static bool integrates(const Object& object, const RigidBody* body);

  // Where a body with queued forces was before the step moved anything, which is what their positions were
  // taken against.
  struct Pose {
    glm::vec3 position;
    glm::quat orientation;
  };
  using Poses = std::unordered_map<const RigidBody*, Pose>;

  [[nodiscard]] static Poses posesOfPushedBodies(const std::vector<Object*>& objects);

  // Where the point of the body that was at position in that pose is now.
  [[nodiscard]] static glm::vec3 carriedPoint(const Pose& from, const Transform& transform, const glm::vec3& position);

  static void step(UnsweptMoveTest& unswept, RigidBody& body, Transform& transform, const Poses& poses, float dt);

  // Moves the support the body found last tick into place, and starts this tick's search for one.
  static void advanceSupport(RigidBody& body);

  static void applyGravity(RigidBody& body, const Transform& transform, float dt);

  // How far the body moves this tick: by its velocity, unless that is unswept and could pass through something.
  [[nodiscard]] static glm::vec3 displacementOf(UnsweptMoveTest& unswept, const RigidBody& body,
                                                const Transform& transform);

  // Moves and turns the body by its velocity and spin, then damps both.
  static void integrate(UnsweptMoveTest& unswept, RigidBody& body, Transform& transform, float dt);

  [[nodiscard]] static std::optional<glm::mat3> computeWorldInverseInertia(const RigidBody& body,
                                                                           const Transform& transform);
};

#endif //PHYSICSSYSTEM_H
