#ifndef AUDIOLISTENERSELECTION_H
#define AUDIOLISTENERSELECTION_H

#include <cstdint>
#include <optional>

#include <glm/vec3.hpp>

class ObjectManager;

// Where a client hears from. forward and up are unit length and at right angles when taken from an object.
struct AudioListenerPose {
  glm::vec3 position{0.0f};
  glm::vec3 forward{0.0f, 0.0f, -1.0f};
  glm::vec3 up{0.0f, 1.0f, 0.0f};
};

// The first active AudioListener with a Transform, in object tree order, on an object of playerSlot; else the first
// on an object of no player; else fallback. An object belongs to the slot of its own or its nearest ancestor's
// PlayerController, and another player's listener is never used. With a Camera it faces where that camera looks.
[[nodiscard]] std::optional<AudioListenerPose> chooseAudioListener(
  const ObjectManager& objectManager, std::optional<std::int32_t> playerSlot,
  const std::optional<AudioListenerPose>& fallback);

#endif  // AUDIOLISTENERSELECTION_H
