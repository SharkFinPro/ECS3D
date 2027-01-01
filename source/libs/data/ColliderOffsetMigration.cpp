#include "ColliderOffsetMigration.h"
#include "PrefabConversion.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "scenes/SceneAsset.h"
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>
#include <cmath>

namespace {
  // The local offset whose world offset is the given one. An axis the scale cannot express (zero, or a division
  // that overflows) keeps the value it has before dividing.
  [[nodiscard]] glm::vec3 localOffsetFor(const Transform& transform, const glm::vec3& worldOffset)
  {
    const glm::vec3 turned = glm::inverse(transform.getOrientation()) * worldOffset;
    const glm::vec3 scale = transform.getScale();

    glm::vec3 local = turned;
    for (int axis = 0; axis < 3; ++axis)
    {
      if (const float divided = turned[axis] / scale[axis]; std::isfinite(divided))
      {
        local[axis] = divided;
      }
    }

    return local;
  }

  template <typename Shape>
  [[nodiscard]] bool convertShape(Collider& collider, const Transform& transform)
  {
    auto& shape = static_cast<Shape&>(collider);
    const glm::vec3 offset = shape.getLocalPosition();

    if (offset == glm::vec3(0.0f))
    {
      return false;
    }

    shape.setPosition(localOffsetFor(transform, offset));

    return shape.getLocalPosition() != offset;
  }

  [[nodiscard]] bool convertCollider(Collider& collider, const Transform& transform)
  {
    switch (collider.getColliderType())
    {
      case ColliderType::boxCollider:
        return convertShape<BoxCollider>(collider, transform);
      case ColliderType::sphereCollider:
        return convertShape<SphereCollider>(collider, transform);
      case ColliderType::capsuleCollider:
        return convertShape<CapsuleCollider>(collider, transform);
      case ColliderType::cylinderCollider:
        return convertShape<CylinderCollider>(collider, transform);
      case ColliderType::convexMeshCollider:
        return convertShape<ConvexMeshCollider>(collider, transform);
      case ColliderType::terrainCollider:
      case ColliderType::staticMeshCollider:
        break;
    }

    return false;
  }

  // True when any offset changed.
  [[nodiscard]] bool convertObjects(const ObjectManager& objects)
  {
    bool changed = false;

    for (const auto& object : objects.getAllObjects())
    {
      const auto transform = object->getComponent<Transform>(ComponentType::transform);
      const auto collider = object->getComponent<Collider>(ComponentType::collider);

      if (transform && collider)
      {
        changed = convertCollider(*collider, *transform) || changed;
      }
    }

    return changed;
  }
}

void migrateColliderOffsets(const std::vector<std::shared_ptr<SceneAsset>>& scenes, AssetRegistry& assets,
                            const std::shared_ptr<ComponentRegistry>& componentRegistry)
{
  for (const auto& scene : scenes)
  {
    static_cast<void>(convertObjects(*scene->getObjectManager()));
  }

  convertPrefabBodies(assets, componentRegistry, "collider offsets", convertObjects);
}
