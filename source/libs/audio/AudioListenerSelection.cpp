#include "AudioListenerSelection.h"
#include <objects/Object.h>
#include <objects/CameraSelection.h>
#include <objects/ObjectManager.h>
#include <objects/components/AudioListener.h>
#include <objects/components/PlayerController.h>
#include <objects/components/Transform.h>
#include <memory>
#include <vector>

#include <glm/mat3x3.hpp>
#include <glm/matrix.hpp>
#include <glm/gtc/quaternion.hpp>

namespace {
  struct ListenerSearch {
    std::optional<std::int32_t> playerSlot;
    const Object* own = nullptr;
    const Object* unowned = nullptr;

    void consider(const Object& object, const std::optional<std::int32_t> owner)
    {
      const auto listener = object.getComponent<AudioListener>(ComponentType::audioListener);

      if (!listener || !listener->isActive() || !object.getComponent<Transform>(ComponentType::transform))
      {
        return;
      }

      if (!owner)
      {
        unowned = unowned ? unowned : &object;
      }
      else if (owner == playerSlot)
      {
        own = &object;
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

  // With a Camera, active or not, the ears face as its view does, so left and right match the picture.
  AudioListenerPose poseOf(const Object& object)
  {
    const auto transform = object.getComponent<Transform>(ComponentType::transform);

    if (const auto camera = cameraViewOf(object))
    {
      // The rows of a view's rotation are the camera's right, up and backward in world space.
      const glm::mat3 axes = glm::transpose(glm::mat3(camera->view));

      return { .position = camera->position, .forward = -axes[2], .up = axes[1] };
    }

    const glm::quat orientation = transform->getOrientation();

    return { .position = transform->getPosition(),
             .forward = orientation * glm::vec3(0.0f, 0.0f, -1.0f),
             .up = orientation * glm::vec3(0.0f, 1.0f, 0.0f) };
  }
}

std::optional<AudioListenerPose> chooseAudioListener(const ObjectManager& objectManager,
                                                     const std::optional<std::int32_t> playerSlot,
                                                     const std::optional<AudioListenerPose>& fallback)
{
  ListenerSearch search{ .playerSlot = playerSlot };
  search.visit(objectManager.getObjects(), std::nullopt);

  const Object* chosen = search.own ? search.own : search.unowned;

  return chosen ? poseOf(*chosen) : fallback;
}
