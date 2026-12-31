#include "ColliderBindings.h"
#include "BindingContext.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/Component.h>
#include <objects/components/collisions/BoxCollider.h>
#include <objects/components/collisions/CapsuleCollider.h>
#include <objects/components/collisions/Collider.h>
#include <objects/components/collisions/ConvexMeshCollider.h>
#include <objects/components/collisions/StaticMeshCollider.h>
#include <objects/components/collisions/CylinderCollider.h>
#include <objects/components/collisions/SphereCollider.h>
#include <memory>
#include <string>

namespace {
  // Also hands back the parsed object uuid, so a setter that needs to record a replicated edit doesn't
  // have to re-parse the string it just resolved.
  std::shared_ptr<Collider> find(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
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

    const auto collider = object->getComponent<Collider>(ComponentType::collider);
    if (collider && outObjectUUID)
    {
      *outObjectUUID = parsed.value();
    }

    return collider;
  }

  // Narrows to the concrete shape, failing (nullptr) when the collider is some other shape - the fail-safe
  // half of the box/sphere-only accessors.
  std::shared_ptr<BoxCollider> findBox(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    return std::dynamic_pointer_cast<BoxCollider>(find(uuid, outObjectUUID));
  }

  std::shared_ptr<SphereCollider> findSphere(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    return std::dynamic_pointer_cast<SphereCollider>(find(uuid, outObjectUUID));
  }

  std::shared_ptr<CapsuleCollider> findCapsule(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    return std::dynamic_pointer_cast<CapsuleCollider>(find(uuid, outObjectUUID));
  }

  std::shared_ptr<CylinderCollider> findCylinder(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    return std::dynamic_pointer_cast<CylinderCollider>(find(uuid, outObjectUUID));
  }

  std::shared_ptr<ConvexMeshCollider> findConvexMesh(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    return std::dynamic_pointer_cast<ConvexMeshCollider>(find(uuid, outObjectUUID));
  }

  std::shared_ptr<StaticMeshCollider> findStaticMesh(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    return std::dynamic_pointer_cast<StaticMeshCollider>(find(uuid, outObjectUUID));
  }

  // Applies a setter to a capsule, cylinder or static mesh and replicates the edit only when the stored value changed: the
  // setters drop non-finite input and clamp negatives, so the requested value says nothing about what was kept.
  template <typename Shape, typename Getter, typename Setter>
  bool editShape(const std::shared_ptr<Shape>& shape, const uuids::uuid& objectUUID, Getter getter, Setter setter)
  {
    if (!shape)
    {
      return false;
    }

    const auto before = getter(*shape);
    setter(*shape);

    if (getter(*shape) != before)
    {
      BindingContext::recordComponentEdit(objectUUID, shape);
    }

    return true;
  }

  template <typename Getter, typename Setter>
  bool editCapsule(const char* uuid, Getter getter, Setter setter)
  {
    uuids::uuid objectUUID;
    const auto capsule = findCapsule(uuid, &objectUUID);
    return editShape(capsule, objectUUID, getter, setter);
  }

  template <typename Getter, typename Setter>
  bool editCylinder(const char* uuid, Getter getter, Setter setter)
  {
    uuids::uuid objectUUID;
    const auto cylinder = findCylinder(uuid, &objectUUID);
    return editShape(cylinder, objectUUID, getter, setter);
  }
}

ColliderBindings ColliderBindingsProvider::getBindings()
{
  return ColliderBindings {
    .getShape = &bindGetShape,
    .getIsTrigger = &bindGetIsTrigger,
    .setIsTrigger = &bindSetIsTrigger,
    .getLayer = &bindGetLayer,
    .setLayer = &bindSetLayer,
    .getMask = &bindGetMask,
    .setMask = &bindSetMask,
    .getBounciness = &bindGetBounciness,
    .setBounciness = &bindSetBounciness,
    .getBoxOffset = &bindGetBoxOffset,
    .setBoxOffset = &bindSetBoxOffset,
    .getBoxSize = &bindGetBoxSize,
    .setBoxSize = &bindSetBoxSize,
    .getSphereOffset = &bindGetSphereOffset,
    .setSphereOffset = &bindSetSphereOffset,
    .getSphereRadius = &bindGetSphereRadius,
    .setSphereRadius = &bindSetSphereRadius,
    .has = &bindHas,
    .getCapsuleOffset = &bindGetCapsuleOffset,
    .setCapsuleOffset = &bindSetCapsuleOffset,
    .getCapsuleRadius = &bindGetCapsuleRadius,
    .setCapsuleRadius = &bindSetCapsuleRadius,
    .getCapsuleHeight = &bindGetCapsuleHeight,
    .setCapsuleHeight = &bindSetCapsuleHeight,
    .getConvexMeshOffset = &bindGetConvexMeshOffset,
    .setConvexMeshOffset = &bindSetConvexMeshOffset,
    .getConvexMeshVertexCount = &bindGetConvexMeshVertexCount,
    .getCylinderOffset = &bindGetCylinderOffset,
    .setCylinderOffset = &bindSetCylinderOffset,
    .getCylinderRadius = &bindGetCylinderRadius,
    .setCylinderRadius = &bindSetCylinderRadius,
    .getCylinderHeight = &bindGetCylinderHeight,
    .setCylinderHeight = &bindSetCylinderHeight,
    .getStaticMeshOffset = &bindGetStaticMeshOffset,
    .setStaticMeshOffset = &bindSetStaticMeshOffset,
    .getStaticMeshVertexCount = &bindGetStaticMeshVertexCount
  };
}

int ColliderBindingsProvider::bindGetShape(const char* uuid)
{
  const auto collider = find(uuid);
  if (!collider)
  {
    return 0; // none
  }

  // No default case: a ColliderType enumerator added without a case here trips -Wswitch, rather than
  // silently falling through to the wrong shape number. Keep this in step with the managed ColliderShape
  // enum in Collider.cs - see the pointer left on ColliderType's declaration.
  switch (collider->getColliderType())
  {
    case ColliderType::boxCollider:
      return 1;
    case ColliderType::sphereCollider:
      return 2;
    case ColliderType::capsuleCollider:
      return 3;
    case ColliderType::convexMeshCollider:
      return 4;
    case ColliderType::terrainCollider:
      return 5;
    case ColliderType::cylinderCollider:
      return 6;
    case ColliderType::staticMeshCollider:
      return 7;
  }

  return 0; // unreachable for a valid ColliderType; keeps this a well-formed non-void function under gcc
}

bool ColliderBindingsProvider::bindGetIsTrigger(const char* uuid)
{
  const auto collider = find(uuid);
  return collider && collider->isTrigger();
}

bool ColliderBindingsProvider::bindSetIsTrigger(const char* uuid, const bool isTrigger)
{
  uuids::uuid objectUUID;
  const auto collider = find(uuid, &objectUUID);
  if (!collider)
  {
    return false;
  }

  collider->setIsTrigger(isTrigger);

  // Not covered by the per-tick state delta (Transform only), so replicate it like the editor's own
  // component edits: buffer it here (scripting can't reach the net layer) for the app to broadcast.
  BindingContext::recordComponentEdit(objectUUID, collider);

  return true;
}

uint32_t ColliderBindingsProvider::bindGetLayer(const char* uuid)
{
  const auto collider = find(uuid);
  return collider ? collider->getLayer() : 0u;
}

bool ColliderBindingsProvider::bindSetLayer(const char* uuid, const uint32_t layer)
{
  uuids::uuid objectUUID;
  const auto collider = find(uuid, &objectUUID);
  if (!collider)
  {
    return false;
  }

  // setLayer clamps to 0-31, so the stored value can differ from the requested one either way - compare
  // before/after (not the requested value) to decide whether anything actually changed.
  const auto before = collider->getLayer();
  collider->setLayer(layer);
  const auto after = collider->getLayer();

  if (after != before)
  {
    BindingContext::recordComponentEdit(objectUUID, collider);
  }

  return true;
}

uint32_t ColliderBindingsProvider::bindGetMask(const char* uuid)
{
  const auto collider = find(uuid);
  return collider ? collider->getMask() : 0u;
}

bool ColliderBindingsProvider::bindSetMask(const char* uuid, const uint32_t mask)
{
  uuids::uuid objectUUID;
  const auto collider = find(uuid, &objectUUID);
  if (!collider)
  {
    return false;
  }

  collider->setMask(mask);

  BindingContext::recordComponentEdit(objectUUID, collider);

  return true;
}

float ColliderBindingsProvider::bindGetBounciness(const char* uuid)
{
  const auto collider = find(uuid);
  return collider ? collider->getBounciness() : 0.0f;
}

bool ColliderBindingsProvider::bindSetBounciness(const char* uuid, const float bounciness)
{
  uuids::uuid objectUUID;
  const auto collider = find(uuid, &objectUUID);
  if (!collider || collider->isTerrain())
  {
    return false;
  }

  // setBounciness clamps and ignores a non-finite value, so record only a real change.
  const float before = collider->getBounciness();
  collider->setBounciness(bounciness);

  if (collider->getBounciness() != before)
  {
    BindingContext::recordComponentEdit(objectUUID, collider);
  }

  return true;
}

bool ColliderBindingsProvider::bindGetBoxOffset(const char* uuid, float* x, float* y, float* z)
{
  const auto box = findBox(uuid);
  if (!box)
  {
    return false;
  }

  const auto offset = box->getLocalPosition();
  *x = offset.x;
  *y = offset.y;
  *z = offset.z;

  return true;
}

bool ColliderBindingsProvider::bindSetBoxOffset(const char* uuid, const float x, const float y, const float z)
{
  uuids::uuid objectUUID;
  const auto box = findBox(uuid, &objectUUID);
  if (!box)
  {
    return false;
  }

  // BoxCollider::setPosition drops non-finite input and leaves the offset untouched; compare before/after
  // rather than recording unconditionally, so a refused (non-finite) set doesn't queue a no-op edit.
  const auto before = box->getLocalPosition();
  box->setPosition({ x, y, z });
  const auto after = box->getLocalPosition();

  if (after != before)
  {
    BindingContext::recordComponentEdit(objectUUID, box);
  }

  return true;
}

bool ColliderBindingsProvider::bindGetBoxSize(const char* uuid, float* x, float* y, float* z)
{
  const auto box = findBox(uuid);
  if (!box)
  {
    return false;
  }

  const auto size = box->getLocalScale();
  *x = size.x;
  *y = size.y;
  *z = size.z;

  return true;
}

bool ColliderBindingsProvider::bindSetBoxSize(const char* uuid, const float x, const float y, const float z)
{
  uuids::uuid objectUUID;
  const auto box = findBox(uuid, &objectUUID);
  if (!box)
  {
    return false;
  }

  // Same non-finite-is-a-no-op rule as setBoxOffset above.
  const auto before = box->getLocalScale();
  box->setScale({ x, y, z });
  const auto after = box->getLocalScale();

  if (after != before)
  {
    BindingContext::recordComponentEdit(objectUUID, box);
  }

  return true;
}

bool ColliderBindingsProvider::bindGetSphereOffset(const char* uuid, float* x, float* y, float* z)
{
  const auto sphere = findSphere(uuid);
  if (!sphere)
  {
    return false;
  }

  const auto offset = sphere->getLocalPosition();
  *x = offset.x;
  *y = offset.y;
  *z = offset.z;

  return true;
}

bool ColliderBindingsProvider::bindSetSphereOffset(const char* uuid, const float x, const float y, const float z)
{
  uuids::uuid objectUUID;
  const auto sphere = findSphere(uuid, &objectUUID);
  if (!sphere)
  {
    return false;
  }

  // SphereCollider::setPosition drops non-finite input the same way BoxCollider::setPosition does - same
  // before/after compare so a refused set doesn't queue a no-op edit.
  const auto before = sphere->getLocalPosition();
  sphere->setPosition({ x, y, z });
  const auto after = sphere->getLocalPosition();

  if (after != before)
  {
    BindingContext::recordComponentEdit(objectUUID, sphere);
  }

  return true;
}

bool ColliderBindingsProvider::bindGetSphereRadius(const char* uuid, float* radius)
{
  const auto sphere = findSphere(uuid);
  if (!sphere)
  {
    return false;
  }

  *radius = sphere->getLocalRadius();

  return true;
}

bool ColliderBindingsProvider::bindSetSphereRadius(const char* uuid, const float radius)
{
  uuids::uuid objectUUID;
  const auto sphere = findSphere(uuid, &objectUUID);
  if (!sphere)
  {
    return false;
  }

  // SphereCollider::setRadius drops non-finite input too - same before/after compare.
  const auto before = sphere->getLocalRadius();
  sphere->setRadius(radius);
  const auto after = sphere->getLocalRadius();

  if (after != before)
  {
    BindingContext::recordComponentEdit(objectUUID, sphere);
  }

  return true;
}

bool ColliderBindingsProvider::bindGetCapsuleOffset(const char* uuid, float* x, float* y, float* z)
{
  const auto capsule = findCapsule(uuid);
  if (!capsule)
  {
    return false;
  }

  const auto offset = capsule->getLocalPosition();
  *x = offset.x;
  *y = offset.y;
  *z = offset.z;

  return true;
}

bool ColliderBindingsProvider::bindSetCapsuleOffset(const char* uuid, const float x, const float y, const float z)
{
  return editCapsule(uuid,
                     [](const CapsuleCollider& capsule) { return capsule.getLocalPosition(); },
                     [&](CapsuleCollider& capsule) { capsule.setPosition({ x, y, z }); });
}

bool ColliderBindingsProvider::bindGetCapsuleRadius(const char* uuid, float* radius)
{
  const auto capsule = findCapsule(uuid);
  if (!capsule)
  {
    return false;
  }

  *radius = capsule->getLocalRadius();

  return true;
}

bool ColliderBindingsProvider::bindSetCapsuleRadius(const char* uuid, const float radius)
{
  return editCapsule(uuid,
                     [](const CapsuleCollider& capsule) { return capsule.getLocalRadius(); },
                     [&](CapsuleCollider& capsule) { capsule.setRadius(radius); });
}

bool ColliderBindingsProvider::bindGetCapsuleHeight(const char* uuid, float* height)
{
  const auto capsule = findCapsule(uuid);
  if (!capsule)
  {
    return false;
  }

  *height = capsule->getLocalHeight();

  return true;
}

bool ColliderBindingsProvider::bindSetCapsuleHeight(const char* uuid, const float height)
{
  return editCapsule(uuid,
                     [](const CapsuleCollider& capsule) { return capsule.getLocalHeight(); },
                     [&](CapsuleCollider& capsule) { capsule.setHeight(height); });
}

bool ColliderBindingsProvider::bindHas(const char* uuid)
{
  return find(uuid) != nullptr;
}

bool ColliderBindingsProvider::bindGetConvexMeshOffset(const char* uuid, float* x, float* y, float* z)
{
  const auto hull = findConvexMesh(uuid);
  if (!hull)
  {
    return false;
  }

  const auto offset = hull->getLocalPosition();
  *x = offset.x;
  *y = offset.y;
  *z = offset.z;

  return true;
}

bool ColliderBindingsProvider::bindSetConvexMeshOffset(const char* uuid, const float x, const float y, const float z)
{
  uuids::uuid objectUUID;
  const auto hull = findConvexMesh(uuid, &objectUUID);
  if (!hull)
  {
    return false;
  }

  // Same non-finite-is-a-no-op rule as setBoxOffset.
  const auto before = hull->getLocalPosition();
  hull->setPosition({ x, y, z });
  const auto after = hull->getLocalPosition();

  if (after != before)
  {
    BindingContext::recordComponentEdit(objectUUID, hull);
  }

  return true;
}

bool ColliderBindingsProvider::bindGetConvexMeshVertexCount(const char* uuid, uint32_t* count)
{
  const auto hull = findConvexMesh(uuid);
  if (!hull)
  {
    return false;
  }

  *count = static_cast<uint32_t>(hull->getHull().vertices.size());

  return true;
}

bool ColliderBindingsProvider::bindGetCylinderOffset(const char* uuid, float* x, float* y, float* z)
{
  const auto cylinder = findCylinder(uuid);
  if (!cylinder)
  {
    return false;
  }

  const auto offset = cylinder->getLocalPosition();
  *x = offset.x;
  *y = offset.y;
  *z = offset.z;

  return true;
}

bool ColliderBindingsProvider::bindSetCylinderOffset(const char* uuid, const float x, const float y, const float z)
{
  return editCylinder(uuid,
                      [](const CylinderCollider& cylinder) { return cylinder.getLocalPosition(); },
                      [&](CylinderCollider& cylinder) { cylinder.setPosition({ x, y, z }); });
}

bool ColliderBindingsProvider::bindGetCylinderRadius(const char* uuid, float* radius)
{
  const auto cylinder = findCylinder(uuid);
  if (!cylinder)
  {
    return false;
  }

  *radius = cylinder->getLocalRadius();

  return true;
}

bool ColliderBindingsProvider::bindSetCylinderRadius(const char* uuid, const float radius)
{
  return editCylinder(uuid,
                      [](const CylinderCollider& cylinder) { return cylinder.getLocalRadius(); },
                      [&](CylinderCollider& cylinder) { cylinder.setRadius(radius); });
}

bool ColliderBindingsProvider::bindGetCylinderHeight(const char* uuid, float* height)
{
  const auto cylinder = findCylinder(uuid);
  if (!cylinder)
  {
    return false;
  }

  *height = cylinder->getLocalHeight();

  return true;
}

bool ColliderBindingsProvider::bindSetCylinderHeight(const char* uuid, const float height)
{
  return editCylinder(uuid,
                      [](const CylinderCollider& cylinder) { return cylinder.getLocalHeight(); },
                      [&](CylinderCollider& cylinder) { cylinder.setHeight(height); });
}

bool ColliderBindingsProvider::bindGetStaticMeshOffset(const char* uuid, float* x, float* y, float* z)
{
  const auto mesh = findStaticMesh(uuid);
  if (!mesh)
  {
    return false;
  }

  const auto offset = mesh->getLocalPosition();
  *x = offset.x;
  *y = offset.y;
  *z = offset.z;

  return true;
}

bool ColliderBindingsProvider::bindSetStaticMeshOffset(const char* uuid, const float x, const float y, const float z)
{
  uuids::uuid objectUUID;
  const auto mesh = findStaticMesh(uuid, &objectUUID);
  return editShape(mesh, objectUUID,
                   [](const StaticMeshCollider& collider) { return collider.getLocalPosition(); },
                   [&](StaticMeshCollider& collider) { collider.setPosition({ x, y, z }); });
}

bool ColliderBindingsProvider::bindGetStaticMeshVertexCount(const char* uuid, uint32_t* count)
{
  const auto mesh = findStaticMesh(uuid);
  if (!mesh)
  {
    return false;
  }

  *count = mesh->getMesh() ? static_cast<uint32_t>(mesh->getMesh()->positions().size()) : 0u;

  return true;
}
