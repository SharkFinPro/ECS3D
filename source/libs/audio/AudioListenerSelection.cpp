#include "AudioListenerSelection.h"
#include <objects/Object.h>
#include <objects/CameraSelection.h>
#include <objects/ObjectManager.h>
#include <objects/ObjectOrder.h>
#include <objects/components/AudioListener.h>
#include <objects/components/PlayerController.h>
#include <objects/components/Transform.h>
#include <memory>

#include <glm/mat3x3.hpp>
#include <glm/matrix.hpp>
#include <glm/gtc/quaternion.hpp>

namespace {
  // The player slot of the nearest PlayerController on object or above it.
  std::optional<std::int32_t> ownerOf(const Object& object)
  {
    std::shared_ptr<Object> parent;

    for (const Object* current = &object; current; current = parent.get())
    {
      if (const auto controller = current->findComponent<PlayerController>(ComponentType::playerController))
      {
        return controller->getPlayerSlot();
      }

      parent = current->getParent();
    }

    return std::nullopt;
  }

  bool isListening(const Object& object)
  {
    const auto listener = object.findComponent<AudioListener>(ComponentType::audioListener);

    return listener && listener->isActive() && object.findComponent<Transform>(ComponentType::transform);
  }

  // With a Camera, active or not, the ears face as its view does, so left and right match the picture.
  AudioListenerPose poseOf(const Object& object)
  {
    const auto transform = object.findComponent<Transform>(ComponentType::transform);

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
  std::shared_ptr<Object> chosen;

  // The player's own listener, else one no player owns; the first of either in tree order.
  if (playerSlot)
  {
    chosen = firstInTreeOrder(objectManager, ComponentType::audioListener, [&playerSlot](const Object& object)
    {
      return isListening(object) && ownerOf(object) == playerSlot;
    });
  }

  if (!chosen)
  {
    chosen = firstInTreeOrder(objectManager, ComponentType::audioListener, [](const Object& object)
    {
      return isListening(object) && !ownerOf(object);
    });
  }

  return chosen ? poseOf(*chosen) : fallback;
}
