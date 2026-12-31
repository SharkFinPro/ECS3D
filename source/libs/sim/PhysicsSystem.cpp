#include "PhysicsSystem.h"
#include "CenterOfMass.h"
#include "ComponentAccess.h"
#include "InertiaTensor.h"
#include "KinematicMotion.h"
#include "UnsweptMotion.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/ObjectOrder.h>
#include <objects/components/Component.h>
#include <objects/components/FiniteCheck.h>
#include <objects/components/RigidBody.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/Collider.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <cmath>
#include <optional>
#include <unordered_map>

namespace {
  struct CachedInertia {
    uint64_t worldID;
    uint64_t geometryRevision;
    bool trigger;
    uint8_t lockedRotation;
    glm::vec3 centerOfMass;
    std::optional<glm::mat3> inverse;
  };

  std::unordered_map<const RigidBody*, CachedInertia>& inertiaCache()
  {
    thread_local std::unordered_map<const RigidBody*, CachedInertia> cache;

    return cache;
  }

  // A push closer to the center than this gives no spin: the lever arm is too short to divide by.
  constexpr float minLeverArm = 0.01f;

  // Units per tick. A vertical speed below this is rounding left by contacts that cancel, not a body rising.
  constexpr float minRiseSpeed = 1e-5f;

  // glm's Euler constructor composes Rz * Ry * Rx, the same order the colliders and renderer apply.
  glm::quat orientationOf(const Transform& transform)
  {
    return glm::quat(glm::radians(transform.getRotation()));
  }

  // Velocity is a displacement per tick, so an acceleration in meters per second squared adds
  // a * unitsPerMeter * dt * dt, the same as gravity, and a change in meters per second adds
  // v * unitsPerMeter * dt.
  glm::vec3 velocityChangeOf(const RigidBody::PendingForce& pending, const float mass, const float dt)
  {
    const float perTick = PhysicsSystem::unitsPerMeter * dt * dt;
    const float perTickSpeed = PhysicsSystem::unitsPerMeter * dt;

    switch (pending.mode)
    {
      case ForceMode::force:
        return pending.force * (perTick / mass);
      case ForceMode::acceleration:
        return pending.force * perTick;
      case ForceMode::impulse:
        return pending.force * (perTickSpeed / mass);
      case ForceMode::velocityChange:
        return pending.force * perTickSpeed;
    }

    return glm::vec3(0);
  }

  // What integrate adds to the velocity each tick. Velocity is a displacement per tick, so an acceleration adds
  // a * dt * dt: that makes the fall distance after any time the same at every tick rate. The gravity is in meters
  // per second squared, so it is scaled to world units.
  glm::vec3 gravityStep(const RigidBody& body, const float dt)
  {
    if ((body.getLockedMovement() & axisLock::y) != 0)
    {
      return glm::vec3(0);
    }

    return { 0.0f, body.getGravity() * PhysicsSystem::unitsPerMeter * dt * dt, 0.0f };
  }

  // Cuts the locked axes out of a symmetric matrix, leaving the given value on their diagonal.
  void isolateAxes(glm::mat3& matrix, const uint8_t locked, const float diagonal)
  {
    for (int axis = 0; axis < 3; ++axis)
    {
      if ((locked & (1 << axis)) == 0)
      {
        continue;
      }

      for (int other = 0; other < 3; ++other)
      {
        matrix[axis][other] = 0.0f;
        matrix[other][axis] = 0.0f;
      }

      matrix[axis][axis] = diagonal;
    }
  }

  // Damping is a share per second, so the decay over a second is the same at any tick length.
  void dampLinear(RigidBody& body, const float dt)
  {
    const float damping = body.getLinearDamping();
    if (damping > 0.0f && body.getVelocity() != glm::vec3(0))
    {
      body.setVelocity(body.getVelocity() * std::exp(-damping * dt));
    }
  }

  void dampAngular(RigidBody& body, const float dt)
  {
    const float damping = body.getAngularDamping();
    if (damping > 0.0f && body.getAngularVelocity() != glm::vec3(0))
    {
      body.setAngularVelocity(body.getAngularVelocity() * std::exp(-damping * dt));
    }
  }
}

void PhysicsSystem::fixedUpdate(const ObjectManager& objectManager, const float dt)
{
  clearInertiaCache();

  UnsweptMoveTest unswept(objectManager);
  const auto poses = posesOfPushedBodies(objectManager);

  const auto objects = objectsInListOrder(objectManager, ComponentType::rigidBody);

  // Kinematic bodies first, so a dynamic body's unswept move test sees them where this tick leaves them.
  for (const auto* object : objects)
  {
    stepKinematic(*object, dt);
  }

  // In list order: a body's unswept move test sees the bodies stepped before it where they moved to.
  for (const auto* object : objects)
  {
    const auto rigidBody = object->findComponent<RigidBody>(ComponentType::rigidBody);
    const auto transform = object->findComponent<Transform>(ComponentType::transform);

    // A body instance another object took over is that object's to integrate.
    if (!rigidBody || !transform || rigidBody->getOwner() != object || rigidBody->isKinematic())
    {
      continue;
    }

    // Terrain is static geometry whatever else its object carries, as it is for CollisionSystem.
    const auto collider = object->findComponent<Collider>(ComponentType::collider);
    if (collider && collider->isTerrain())
    {
      rigidBody->clearPendingForces();
      continue;
    }

    // A sleeper stays put, held as it was. Moved from outside since, it wakes and is stepped as usual.
    if (rigidBody->isAsleep())
    {
      if (transform->getWorldUpdateID() == rigidBody->getSleepStamp())
      {
        rigidBody->setSkippedStep(true);
        continue;
      }

      rigidBody->wake();
    }

    rigidBody->setSkippedStep(false);
    step(unswept, *rigidBody, *transform, poses, dt);
  }
}

void PhysicsSystem::stepKinematic(const Object& object, const float dt)
{
  const auto body = object.findComponent<RigidBody>(ComponentType::rigidBody);
  const auto transform = object.findComponent<Transform>(ComponentType::transform);
  const auto* collider = componentAccess::own<Collider>(object, ComponentType::collider);
  if (!body || !body->isKinematic() || !transform || body->getOwner() != &object || (collider && collider->isTerrain()))
  {
    return;
  }

  body->clearPendingForces();
  body->wake();
  body->setFalling(false);
  body->setNextFalling(false);
  body->setSupportNormal(glm::vec3(0));
  body->setNextSupportNormal(glm::vec3(0));
  kinematicMotion::step(*body, *transform, dt);
}

PhysicsSystem::Poses PhysicsSystem::posesOfPushedBodies(const ObjectManager& objectManager)
{
  Poses poses;
  for (const auto* object : objectsInListOrder(objectManager, ComponentType::rigidBody))
  {
    const auto body = object->findComponent<RigidBody>(ComponentType::rigidBody);
    const auto transform = object->findComponent<Transform>(ComponentType::transform);
    if (body && transform && !body->getPendingForces().empty())
    {
      poses.try_emplace(body, Pose{ transform->getPosition(), orientationOf(*transform) });
    }
  }

  return poses;
}

glm::vec3 PhysicsSystem::carriedPoint(const Pose& from, const Transform& transform, const glm::vec3& position)
{
  const auto orientation = orientationOf(transform);

  // Exact compares: a body that did not move keeps the point to the bit.
  if (transform.getPosition() == from.position && orientation == from.orientation)
  {
    return position;
  }

  return transform.getPosition() + orientation * glm::inverse(from.orientation) * (position - from.position);
}

std::shared_ptr<RigidBody> PhysicsSystem::simulatedBodyOf(const Object& object)
{
  const auto holdsTerrain = [](const Object& owner)
  {
    const auto* collider = componentAccess::own<Collider>(owner, ComponentType::collider);

    return collider && collider->isTerrain();
  };

  if (holdsTerrain(object))
  {
    return nullptr;
  }

  auto body = object.getComponent<RigidBody>(ComponentType::rigidBody);

  return body && body->getOwner() && holdsTerrain(*body->getOwner()) ? nullptr : body;
}

void PhysicsSystem::step(UnsweptMoveTest& unswept, RigidBody& body, Transform& transform, const Poses& poses,
                         const float dt)
{
  // The body moves by the velocity the last tick's contacts left it, and only then takes this tick's forces
  // and gravity. The contact solver sees those before they move anything, so what a support or friction
  // holds never moves at all.
  integrate(unswept, body, transform, dt);

  // Any forces a script queued this tick (e.g. PlayerScript's input-driven movement). A script names a point on
  // the body as it stood, so the point follows the move and turn just made, or a push at the center would spin it.
  if (const auto from = poses.find(&body); from != poses.end())
  {
    for (const auto& pending : body.getPendingForces())
    {
      const auto position = carriedPoint(from->second, transform, pending.position);
      applyVelocityChange(body, transform, velocityChangeOf(pending, body.getMass(), dt), position, dt);
    }
  }
  body.clearPendingForces();

  applyGravity(body, transform, dt);
}

void PhysicsSystem::catchUp(RigidBody& body, const Transform& transform, const float dt)
{
  advanceSupport(body);
  applyGravity(body, transform, dt);
}

void PhysicsSystem::advanceSupport(RigidBody& body)
{
  // A body locked along y is held up by the lock.
  const bool canFall = (body.getLockedMovement() & axisLock::y) == 0;
  body.setFalling(canFall && body.getNextFalling());
  body.setNextFalling(canFall);
  body.setSupportNormal(body.getNextSupportNormal());
  body.setNextSupportNormal(glm::vec3(0));
}

void PhysicsSystem::applyGravity(RigidBody& body, const Transform& transform, const float dt)
{
  if (body.getDoGravity())
  {
    applyVelocityChange(body, transform, gravityStep(body, dt), centerOfMass::worldOf(body, transform), dt);
  }
}

glm::vec3 PhysicsSystem::displacementOf(UnsweptMoveTest& unswept, const RigidBody& body,
                                        const Transform& transform)
{
  const auto velocity = body.getVelocity();
  if (velocity == glm::vec3(0))
  {
    return velocity;
  }

  // Exact compares: equal values mean nothing has written either since the solve, so its sweep covers this move.
  const auto& swept = body.getLastSweep();
  const bool inPlace = swept && swept->position == transform.getPosition();
  if ((inPlace && swept->velocity == velocity) || !unswept.meets(body, velocity))
  {
    return velocity;
  }

  // The new velocity waits for this tick's solve to sweep it. A body still in place meanwhile makes the move the
  // last solve allowed.
  return inPlace ? withoutAxes(swept->velocity, body.getLockedMovement()) : glm::vec3(0);
}

void PhysicsSystem::integrate(UnsweptMoveTest& unswept, RigidBody& body, Transform& transform,
                              const float dt)
{
  advanceSupport(body);

  if (const auto displacement = displacementOf(unswept, body, transform); displacement != glm::vec3(0))
  {
    transform.moveWorld(displacement);
  }
  dampLinear(body, dt);

  // Angular velocity is a world-space axis. Added to the Euler angles, it would turn a tilted body about
  // partly rotated axes, so a restoring torque could never right it and the body would keep spinning.
  const auto angularVelocity = body.getAngularVelocity();
  const float angularSpeed = glm::length(angularVelocity);
  // Slower spin is kept for torque to build on, but turning by it would only rewrite a resting body's angles
  // with float noise every tick.
  if (angularSpeed >= restAngularSpeed)
  {
    const auto turn = glm::angleAxis(glm::radians(angularSpeed) * dt, angularVelocity / angularSpeed);
    centerOfMass::turnAbout(body, transform, [&transform, &turn]
    {
      transform.setWorldRotation(glm::degrees(glm::eulerAngles(turn * orientationOf(transform))));
    });
  }

  dampAngular(body, dt);
}

void PhysicsSystem::applyVelocityChange(RigidBody& body, const Transform& transform, const glm::vec3& velocityChange,
                                        const glm::vec3& position, const float dt)
{
  const auto velocity = body.getVelocity() + velocityChange;
  body.setVelocity(velocity);

  if (velocity.y > minRiseSpeed && velocity.y - velocityChange.y < 0)
  {
    body.setFalling(true);
    body.setNextFalling(true);
  }

  const auto r = position - centerOfMass::worldOf(body, transform);
  if (glm::length(r) <= minLeverArm)
  {
    return;
  }

  if (const auto inverseInertia = worldInverseInertia(body, transform))
  {
    body.setAngularVelocity(body.getAngularVelocity() +
                            glm::degrees(*inverseInertia * glm::cross(r, velocityChange)) / dt);
  }
}

void PhysicsSystem::applyImpulse(RigidBody& body, const Transform& transform, const glm::vec3& impulse,
                                 const glm::vec3& position, const float dt)
{
  applyVelocityChange(body, transform, impulse / body.getMass(), position, dt);
}

std::optional<glm::mat3> PhysicsSystem::worldInverseInertia(const RigidBody& body, const Transform& transform)
{
  // A response asks for the same body's inverse several times between moves. A body made of its own collider
  // alone is keyed on everything its tensor reads: the world stamp (stamps are never reused, so a recycled
  // address misses) and the collider's geometry and trigger flag. A body with descendants is not cached, since
  // their transforms are not in the key.
  auto& cache = inertiaCache();

  const Object* owner = body.getOwner();
  const bool cacheable = owner && owner->getChildren().empty();
  uint64_t worldID = 0;
  uint64_t geometryRevision = 0;
  bool trigger = false;
  const uint8_t lockedRotation = body.getLockedRotation();
  const auto centerOfMass = body.getCenterOfMass();

  if (cacheable)
  {
    const auto& components = owner->getComponents();
    if (const auto it = components.find(ComponentType::collider); it != components.end())
    {
      const auto collider = static_cast<const Collider*>(it->second.get());
      geometryRevision = collider->getGeometryRevision();
      trigger = collider->isTrigger();
    }

    worldID = transform.getWorldUpdateID();

    if (const auto found = cache.find(&body); found != cache.end() && found->second.worldID == worldID &&
        found->second.geometryRevision == geometryRevision && found->second.trigger == trigger &&
        found->second.lockedRotation == lockedRotation && found->second.centerOfMass == centerOfMass)
    {
      return found->second.inverse;
    }
  }

  const auto inverse = computeWorldInverseInertia(body, transform);

  if (cacheable)
  {
    cache[&body] = { worldID, geometryRevision, trigger, lockedRotation, centerOfMass, inverse };
  }

  return inverse;
}

void PhysicsSystem::clearInertiaCache()
{
  // Bounds the cache to the bodies alive this tick; entries validate themselves, so this is only housekeeping.
  inertiaCache().clear();
}

std::optional<glm::mat3> PhysicsSystem::computeWorldInverseInertia(const RigidBody& body, const Transform& transform)
{
  auto inertiaTensor = inertia::worldTensor(body.getOwner(), transform, body.getCenterOfMass());

  // With rotation locked, the response is the inverse of the free block of the tensor, not the free part of the
  // whole inverse. A one on each locked diagonal inverts that block alone, and is zeroed afterwards.
  const uint8_t locked = body.getLockedRotation();
  isolateAxes(inertiaTensor, locked, 1.0f);

  // A zeroed scale axis puts a zero or non-finite entry on the diagonal. Inverting that gives inf/NaN angular
  // velocity that never recovers, so the body gets no angular response instead of spinning up to garbage.
  constexpr float minDiagonal = 1e-6f;
  const glm::vec3 diagonal(inertiaTensor[0][0], inertiaTensor[1][1], inertiaTensor[2][2]);
  if (diagonal.x <= minDiagonal || diagonal.y <= minDiagonal || diagonal.z <= minDiagonal ||
      !finiteCheck::isFinite(diagonal))
  {
    return std::nullopt;
  }

  auto inverse = glm::inverse(inertiaTensor);
  if (!finiteCheck::isFinite(glm::vec3(inverse[0][0], inverse[1][1], inverse[2][2])))
  {
    return std::nullopt;
  }

  isolateAxes(inverse, locked, 0.0f);

  return inverse;
}
