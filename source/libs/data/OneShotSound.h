#ifndef ONESHOTSOUND_H
#define ONESHOTSOUND_H

#include "objects/components/AudioGroup.h"
#include <Protocol.h>
#include <glm/vec3.hpp>
#include <cstdint>
#include <optional>
#include <uuid.h>

// A sound a script asked views to play once at a fixed position (MessageType::playSound).
struct OneShotSound {
  uuids::uuid clip;
  glm::vec3 position{0.0f};
  // In [0, 1].
  float volume = 1.0f;
  AudioGroup group = AudioGroup::effects;
  // The only player slot that hears it, or every view when empty. The server routes by it; it is not packed.
  std::optional<int32_t> playerSlot;
};

namespace replication {
  [[nodiscard]] net::Message buildPlaySound(const OneShotSound& sound);

  // Throws net::MessageError for a nil clip, a non-finite value, a volume outside [0, 1], an unknown group or a
  // payload of the wrong length.
  [[nodiscard]] OneShotSound readPlaySound(const net::Message& message);
}

#endif //ONESHOTSOUND_H
