#ifndef ONESHOTSOUND_H
#define ONESHOTSOUND_H

#include "objects/components/AudioGroup.h"
#include <Protocol.h>
#include <glm/vec3.hpp>
#include <uuid.h>

// A sound a script asked every view to play once at a fixed position (MessageType::playSound).
struct OneShotSound {
  uuids::uuid clip;
  glm::vec3 position{0.0f};
  // In [0, 1].
  float volume = 1.0f;
  AudioGroup group = AudioGroup::effects;
};

namespace replication {
  [[nodiscard]] net::Message buildPlaySound(const OneShotSound& sound);

  // Throws net::MessageError for a nil clip, a non-finite value, a volume outside [0, 1], an unknown group or a
  // payload of the wrong length.
  [[nodiscard]] OneShotSound readPlaySound(const net::Message& message);
}

#endif //ONESHOTSOUND_H
