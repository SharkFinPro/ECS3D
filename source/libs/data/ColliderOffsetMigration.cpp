#include "ColliderOffsetMigration.h"
#include "assets/AssetRegistry.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/BoxCollider.h"
#include "objects/components/collisions/CapsuleCollider.h"
#include "objects/components/collisions/ConvexMeshCollider.h"
#include "objects/components/collisions/CylinderCollider.h"
#include "objects/components/collisions/SphereCollider.h"
#include "scenes/SceneAsset.h"
#include <Log.h>
#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>
#include <nlohmann/json.hpp>
#include <cmath>
#include <exception>
#include <string>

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

  void convertPrefab(AssetRecord record, AssetRegistry& assets,
                     const std::shared_ptr<ComponentRegistry>& componentRegistry)
  {
    try
    {
      ObjectManager scratch(componentRegistry);
      const auto root = scratch.restoreSubtree(nlohmann::json::parse(record.body), nullptr, 0);

      if (convertObjects(scratch))
      {
        record.body = root->serialize().dump();
        assets.registerAsset(record);
      }
    }
    catch (const std::exception& e)
    {
      Log::warn(LogCategory::assets,
                "Left the collider offsets of prefab '" + record.path + "' unconverted: " + e.what());
    }
  }
}

void migrateColliderOffsets(const std::vector<std::shared_ptr<SceneAsset>>& scenes, AssetRegistry& assets,
                            const std::shared_ptr<ComponentRegistry>& componentRegistry)
{
  for (const auto& scene : scenes)
  {
    static_cast<void>(convertObjects(*scene->getObjectManager()));
  }

  // Copied first: registering updates the record being read.
  std::vector<AssetRecord> prefabs;
  for (const auto& [uuid, record] : assets.getAssets())
  {
    if (record.type == AssetType::Prefab)
    {
      prefabs.push_back(record);
    }
  }

  for (const auto& prefab : prefabs)
  {
    convertPrefab(prefab, assets, componentRegistry);
  }
}
