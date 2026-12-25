#include "AudioListenerSelection.h"
#include <objects/Object.h>
#include <objects/ObjectManager.h>
#include <objects/components/AudioListener.h>
#include <objects/components/PlayerController.h>
#include <objects/components/Transform.h>
#include <memory>
#include <vector>

#include <glm/gtc/quaternion.hpp>

namespace {
  struct ListenerSearch {
    std::optional<std::int32_t> playerSlot;
    const Transform* own = nullptr;
    const Transform* unowned = nullptr;

    void consider(const Object& object, const std::optional<std::int32_t> owner)
    {
      const auto listener = object.getComponent<AudioListener>(ComponentType::audioListener);
      const auto transform = object.getComponent<Transform>(ComponentType::transform);

      if (!listener || !listener->isActive() || !transform)
      {
        return;
      }

      if (!owner)
      {
        unowned = unowned ? unowned : transform.get();
      }
      else if (owner == playerSlot)
      {
        own = transform.get();
      }
    }

    void visit(const std::vector<std::shared_ptr<Object>>& objects, const std::optional<std::int32_t> inherited)
    {
      for (const auto& object : objects)
      {
        if (own)
        {
          return;
        }

        const auto controller = object->getComponent<PlayerController>(ComponentType::playerController);
        const auto owner = controller ? std::optional(controller->getPlayerSlot()) : inherited;

        consider(*object, owner);
        visit(object->getChildren(), owner);
      }
    }
  };
}

std::optional<AudioListenerPose> chooseAudioListener(const ObjectManager& objectManager,
                                                     const std::optional<std::int32_t> playerSlot,
                                                     const std::optional<AudioListenerPose>& fallback)
{
  ListenerSearch search{ .playerSlot = playerSlot };
  search.visit(objectManager.getObjects(), std::nullopt);

  const Transform* chosen = search.own ? search.own : search.unowned;
  if (!chosen)
  {
    return fallback;
  }

  const glm::quat orientation = chosen->getOrientation();

  return AudioListenerPose{ .position = chosen->getPosition(),
                            .forward = orientation * glm::vec3(0.0f, 0.0f, -1.0f),
                            .up = orientation * glm::vec3(0.0f, 1.0f, 0.0f) };
}
