#include "RigidBodyBindings.h"
#include "BindingContext.h"
#include <WorldUnits.h>
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/RigidBody.h>
#include <objects/components/Transform.h>
#include <objects/components/collisions/ColliderPlacement.h>
#include <memory>
#include <string>

namespace {
  // Also hands back the parsed object uuid, so a setter that needs to record a replicated edit doesn't
  // have to re-parse the string it just resolved (see ModelRendererBindings).
  std::shared_ptr<RigidBody> find(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    const auto objectManager = BindingContext::getObjectManager();
    if (!objectManager || !uuid)
    {
      return nullptr;
    }

    const auto parsed = uuids::uuid::from_string(std::string(uuid));
    if (!parsed.has_value())
    {
      return nullptr;
    }

    const auto object = objectManager->getObjectByUUID(parsed.value());
    if (!object)
    {
      return nullptr;
    }

    const auto rigidBody = object->getComponent<RigidBody>(ComponentType::rigidBody);
    if (rigidBody && outObjectUUID)
    {
      *outObjectUUID = parsed.value();
    }

    return rigidBody;
  }

  // A script's velocity is meters per second; the body stores world units per tick.
  float unitsPerTickPerMeterSecond()
  {
    return worldUnitsPerMeter * BindingContext::getStepSeconds();
  }

  // The component setters below silently ignore a non-finite write (RigidBody::setMass etc.), so calling
  // recordComponentEdit unconditionally would broadcast a full component for a set that did nothing. Exact
  // compare is correct here - it is only asking whether the setter actually wrote a new value, not doing
  // float math of its own.
  template<typename T>
  bool valueChanged(const T& before, const T& after)
  {
    return before != after;
  }
}

RigidBodyBindings RigidBodyBindingsProvider::getBindings()
{
  return RigidBodyBindings {
    .applyForce = &bindApplyForce,
    .setVelocity = &bindSetVelocity,
    .isFalling = &bindIsFalling,
    .has = &bindHas,
    .setAngularVelocity = &bindSetAngularVelocity,
    .getVelocity = &bindGetVelocity,
    .getAngularVelocity = &bindGetAngularVelocity,
    .getMass = &bindGetMass,
    .setMass = &bindSetMass,
    .getFriction = &bindGetFriction,
    .setFriction = &bindSetFriction,
    .getGravity = &bindGetGravity,
    .setGravity = &bindSetGravity,
    .getDoGravity = &bindGetDoGravity,
    .setDoGravity = &bindSetDoGravity,
    .getLinearDamping = &bindGetLinearDamping,
    .setLinearDamping = &bindSetLinearDamping,
    .getAngularDamping = &bindGetAngularDamping,
    .setAngularDamping = &bindSetAngularDamping,
    .getLockedMovement = &bindGetLockedMovement,
    .setLockedMovement = &bindSetLockedMovement,
    .getLockedRotation = &bindGetLockedRotation,
    .setLockedRotation = &bindSetLockedRotation,
    .getCenterOfMass = &bindGetCenterOfMass,
    .setCenterOfMass = &bindSetCenterOfMass,
    .getWorldCenterOfMass = &bindGetWorldCenterOfMass,
    .getKinematic = &bindGetKinematic,
    .setKinematic = &bindSetKinematic
  };
}

void RigidBodyBindingsProvider::bindApplyForce(const char* uuid, float x, float y, float z, float px, float py,
                                               float pz, const int mode)
{
  const auto rigidBody = find(uuid);
  if (!rigidBody || mode < 0 || mode > static_cast<int>(ForceMode::velocityChange))
  {
    return;
  }

  // Queue the force on the data instead of reaching into ECS3DSim from here; PhysicsSystem drains the
  // pending forces during its tick (keeping scripting independent of sim).
  rigidBody->addPendingForce({ x, y, z }, { px, py, pz }, static_cast<ForceMode>(mode));
}

void RigidBodyBindingsProvider::bindSetVelocity(const char* uuid, float x, float y, float z)
{
  const auto rigidBody = find(uuid);
  if (!rigidBody)
  {
    return;
  }

  rigidBody->setVelocity(glm::vec3(x, y, z) * unitsPerTickPerMeterSecond());
}

void RigidBodyBindingsProvider::bindSetAngularVelocity(const char* uuid, float x, float y, float z)
{
  const auto rigidBody = find(uuid);
  if (!rigidBody)
  {
    return;
  }

  rigidBody->setAngularVelocity({ x, y, z });
}

bool RigidBodyBindingsProvider::bindIsFalling(const char* uuid)
{
  const auto rigidBody = find(uuid);
  if (!rigidBody)
  {
    return false;
  }

  return rigidBody->isFalling();
}

bool RigidBodyBindingsProvider::bindHas(const char* uuid)
{
  return find(uuid) != nullptr;
}

void RigidBodyBindingsProvider::bindGetVelocity(const char* uuid, float* x, float* y, float* z)
{
  const auto rigidBody = find(uuid);
  if (!rigidBody)
  {
    return;
  }

  const auto velocity = rigidBody->getVelocity() / unitsPerTickPerMeterSecond();
  *x = velocity.x;
  *y = velocity.y;
  *z = velocity.z;
}

void RigidBodyBindingsProvider::bindGetAngularVelocity(const char* uuid, float* x, float* y, float* z)
{
  const auto rigidBody = find(uuid);
  if (!rigidBody)
  {
    return;
  }

  const auto angularVelocity = rigidBody->getAngularVelocity();
  *x = angularVelocity.x;
  *y = angularVelocity.y;
  *z = angularVelocity.z;
}

float RigidBodyBindingsProvider::bindGetMass(const char* uuid)
{
  const auto rigidBody = find(uuid);
  return rigidBody ? rigidBody->getMass() : 0.0f;
}

void RigidBodyBindingsProvider::bindSetMass(const char* uuid, const float mass)
{
  uuids::uuid objectUUID;
  const auto rigidBody = find(uuid, &objectUUID);
  if (!rigidBody)
  {
    return;
  }

  const auto before = rigidBody->getMass();
  rigidBody->setMass(mass);

  // Not covered by the per-tick state delta (Transform only), so replicate it like the editor's own
  // component edits: buffer it here (scripting can't reach the net layer) for the app to broadcast. Only
  // when the setter actually changed the value - a non-finite mass is a silent no-op.
  if (valueChanged(before, rigidBody->getMass()))
  {
    BindingContext::recordComponentEdit(objectUUID, rigidBody);
  }
}

float RigidBodyBindingsProvider::bindGetFriction(const char* uuid)
{
  const auto rigidBody = find(uuid);
  return rigidBody ? rigidBody->getFriction() : 0.0f;
}

void RigidBodyBindingsProvider::bindSetFriction(const char* uuid, const float friction)
{
  uuids::uuid objectUUID;
  const auto rigidBody = find(uuid, &objectUUID);
  if (!rigidBody)
  {
    return;
  }

  const auto before = rigidBody->getFriction();
  rigidBody->setFriction(friction);

  if (valueChanged(before, rigidBody->getFriction()))
  {
    BindingContext::recordComponentEdit(objectUUID, rigidBody);
  }
}

float RigidBodyBindingsProvider::bindGetGravity(const char* uuid)
{
  const auto rigidBody = find(uuid);
  return rigidBody ? rigidBody->getGravity() : 0.0f;
}

void RigidBodyBindingsProvider::bindSetGravity(const char* uuid, const float gravity)
{
  uuids::uuid objectUUID;
  const auto rigidBody = find(uuid, &objectUUID);
  if (!rigidBody)
  {
    return;
  }

  const auto before = rigidBody->getGravity();
  rigidBody->setGravity(gravity);

  if (valueChanged(before, rigidBody->getGravity()))
  {
    BindingContext::recordComponentEdit(objectUUID, rigidBody);
  }
}

bool RigidBodyBindingsProvider::bindGetDoGravity(const char* uuid)
{
  const auto rigidBody = find(uuid);
  return rigidBody && rigidBody->getDoGravity();
}

void RigidBodyBindingsProvider::bindSetDoGravity(const char* uuid, const bool doGravity)
{
  uuids::uuid objectUUID;
  const auto rigidBody = find(uuid, &objectUUID);
  if (!rigidBody)
  {
    return;
  }

  const auto before = rigidBody->getDoGravity();
  rigidBody->setDoGravity(doGravity);

  if (valueChanged(before, rigidBody->getDoGravity()))
  {
    BindingContext::recordComponentEdit(objectUUID, rigidBody);
  }
}

float RigidBodyBindingsProvider::bindGetLinearDamping(const char* uuid)
{
  const auto rigidBody = find(uuid);
  return rigidBody ? rigidBody->getLinearDamping() : 0.0f;
}

void RigidBodyBindingsProvider::bindSetLinearDamping(const char* uuid, const float damping)
{
  uuids::uuid objectUUID;
  const auto rigidBody = find(uuid, &objectUUID);
  if (!rigidBody)
  {
    return;
  }

  const auto before = rigidBody->getLinearDamping();
  rigidBody->setLinearDamping(damping);

  if (valueChanged(before, rigidBody->getLinearDamping()))
  {
    BindingContext::recordComponentEdit(objectUUID, rigidBody);
  }
}

float RigidBodyBindingsProvider::bindGetAngularDamping(const char* uuid)
{
  const auto rigidBody = find(uuid);
  return rigidBody ? rigidBody->getAngularDamping() : 0.0f;
}

void RigidBodyBindingsProvider::bindSetAngularDamping(const char* uuid, const float damping)
{
  uuids::uuid objectUUID;
  const auto rigidBody = find(uuid, &objectUUID);
  if (!rigidBody)
  {
    return;
  }

  const auto before = rigidBody->getAngularDamping();
  rigidBody->setAngularDamping(damping);

  if (valueChanged(before, rigidBody->getAngularDamping()))
  {
    BindingContext::recordComponentEdit(objectUUID, rigidBody);
  }
}

int RigidBodyBindingsProvider::bindGetLockedMovement(const char* uuid)
{
  const auto rigidBody = find(uuid);
  return rigidBody ? rigidBody->getLockedMovement() : 0;
}

void RigidBodyBindingsProvider::bindSetLockedMovement(const char* uuid, const int axes)
{
  uuids::uuid objectUUID;
  const auto rigidBody = find(uuid, &objectUUID);
  if (!rigidBody)
  {
    return;
  }

  const auto before = rigidBody->getLockedMovement();
  rigidBody->setLockedMovement(static_cast<std::uint8_t>(axes & axisLock::all));

  if (valueChanged(before, rigidBody->getLockedMovement()))
  {
    BindingContext::recordComponentEdit(objectUUID, rigidBody);
  }
}

int RigidBodyBindingsProvider::bindGetLockedRotation(const char* uuid)
{
  const auto rigidBody = find(uuid);
  return rigidBody ? rigidBody->getLockedRotation() : 0;
}

void RigidBodyBindingsProvider::bindSetLockedRotation(const char* uuid, const int axes)
{
  uuids::uuid objectUUID;
  const auto rigidBody = find(uuid, &objectUUID);
  if (!rigidBody)
  {
    return;
  }

  const auto before = rigidBody->getLockedRotation();
  rigidBody->setLockedRotation(static_cast<std::uint8_t>(axes & axisLock::all));

  if (valueChanged(before, rigidBody->getLockedRotation()))
  {
    BindingContext::recordComponentEdit(objectUUID, rigidBody);
  }
}

void RigidBodyBindingsProvider::bindGetCenterOfMass(const char* uuid, float* x, float* y, float* z)
{
  const auto rigidBody = find(uuid);
  const auto center = rigidBody ? rigidBody->getCenterOfMass() : glm::vec3(0);
  *x = center.x;
  *y = center.y;
  *z = center.z;
}

void RigidBodyBindingsProvider::bindSetCenterOfMass(const char* uuid, const float x, const float y, const float z)
{
  uuids::uuid objectUUID;
  const auto rigidBody = find(uuid, &objectUUID);
  if (!rigidBody)
  {
    return;
  }

  const auto before = rigidBody->getCenterOfMass();
  rigidBody->setCenterOfMass({ x, y, z });

  if (valueChanged(before, rigidBody->getCenterOfMass()))
  {
    BindingContext::recordComponentEdit(objectUUID, rigidBody);
  }
}

void RigidBodyBindingsProvider::bindGetWorldCenterOfMass(const char* uuid, float* x, float* y, float* z)
{
  const auto rigidBody = find(uuid);
  const auto* owner = rigidBody ? rigidBody->getOwner() : nullptr;
  const auto transform = owner ? owner->getComponent<Transform>(ComponentType::transform) : nullptr;
  // A kinematic body turns about its transform, whatever its offset.
  const auto offset = rigidBody && !rigidBody->isKinematic() ? rigidBody->getCenterOfMass() : glm::vec3(0);
  const auto center = transform ? colliderWorldCenter(*transform, offset) : glm::vec3(0);
  *x = center.x;
  *y = center.y;
  *z = center.z;
}

bool RigidBodyBindingsProvider::bindGetKinematic(const char* uuid)
{
  const auto rigidBody = find(uuid);
  return rigidBody && rigidBody->isKinematic();
}

void RigidBodyBindingsProvider::bindSetKinematic(const char* uuid, const bool kinematic)
{
  uuids::uuid objectUUID;
  const auto rigidBody = find(uuid, &objectUUID);
  if (!rigidBody)
  {
    return;
  }

  const auto before = rigidBody->isKinematic();
  rigidBody->setKinematic(kinematic);

  if (valueChanged(before, rigidBody->isKinematic()))
  {
    BindingContext::recordComponentEdit(objectUUID, rigidBody);
  }
}
