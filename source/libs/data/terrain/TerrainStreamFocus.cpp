#include "TerrainStreamFocus.h"
#include "objects/Object.h"
#include "objects/ObjectManager.h"
#include "objects/components/PlayerController.h"
#include "objects/components/Transform.h"
#include "objects/components/collisions/Terrain.h"
#include <glm/gtc/quaternion.hpp>
#include <cmath>
#include <memory>

namespace
{
  // The lowest uuid wins, and the first in getAllObjects() order where uuids repeat.
  bool precedes(const Object& object, const Object& other)
  {
    const auto uuid = object.getUUID();
    const auto otherUUID = other.getUUID();

    return uuid < otherUUID || (uuid == otherUUID && object.getListOrder() < other.getListOrder());
  }
}

namespace terrain
{
  glm::vec3 streamFocus(const ObjectManager& objects, const uuids::uuid& terrain, const glm::vec3 worldPoint,
                        const float voxelSize)
  {
    const Object* owner = nullptr;

    // getComponent measured faster than findComponent in this file; measure before converting.
    for (const auto* object : objects.getObjectsWith(ComponentType::collider))
    {
      const auto component = object->getComponent<Terrain>(ComponentType::collider);
      if (!component || component->getTerrainUUID() != terrain ||
          !object->getComponent<Transform>(ComponentType::transform))
      {
        continue;
      }

      if (owner == nullptr || precedes(*object, *owner))
      {
        owner = object;
      }
    }

    if (owner == nullptr)
    {
      return worldPoint;
    }

    const auto transform = owner->getComponent<Transform>(ComponentType::transform);
    const glm::vec3 local = glm::inverse(transform->getOrientation()) * (worldPoint - transform->getPosition());

    // A description is validated, so this only protects other callers from a NaN focus.
    if (!std::isfinite(voxelSize) || voxelSize <= 0.0f)
    {
      return local;
    }

    return local / voxelSize;
  }

  std::optional<glm::vec3> playerPosition(const ObjectManager& objects, const int32_t slot)
  {
    const Object* found = nullptr;

    for (const auto* object : objects.getObjectsWith(ComponentType::playerController))
    {
      const auto controller = object->getComponent<PlayerController>(ComponentType::playerController);
      if (!controller || controller->getPlayerSlot() != slot ||
          !object->getComponent<Transform>(ComponentType::transform))
      {
        continue;
      }

      if (found == nullptr || precedes(*object, *found))
      {
        found = object;
      }
    }

    if (found == nullptr)
    {
      return std::nullopt;
    }

    return found->getComponent<Transform>(ComponentType::transform)->getPosition();
  }
}
