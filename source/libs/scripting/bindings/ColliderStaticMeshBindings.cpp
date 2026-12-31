#include "ColliderBindings.h"
#include "ColliderLookup.h"
#include <objects/components/collisions/StaticMeshCollider.h>
#include <cstdint>
#include <memory>

namespace {
  using colliderLookup::editShape;
  using colliderLookup::find;

  std::shared_ptr<StaticMeshCollider> findStaticMesh(const char* uuid, uuids::uuid* outObjectUUID = nullptr)
  {
    return std::dynamic_pointer_cast<StaticMeshCollider>(find(uuid, outObjectUUID));
  }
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
