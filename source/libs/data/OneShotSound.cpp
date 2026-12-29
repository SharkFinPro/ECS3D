#include "OneShotSound.h"
#include "WireTypes.h"
#include <cmath>

namespace {
  // A NaN fails every comparison.
  [[nodiscard]] bool isWithinLimits(const SoundShape& shape)
  {
    return shape.minDistance >= AudioSource::shortestDistance && shape.maxDistance <= AudioSource::longestDistance
      && shape.maxDistance >= shape.minDistance && shape.pitch >= AudioSource::minPitch
      && shape.pitch <= AudioSource::maxPitch;
  }
}

namespace replication {
  net::Message buildPlaySound(const OneShotSound& sound)
  {
    net::Message message(net::MessageType::playSound);
    message.write(sound.clip);
    message.write(sound.position);
    message.write(sound.volume);
    message.write(sound.group);
    message.write(sound.shape.minDistance);
    message.write(sound.shape.maxDistance);
    message.write(sound.shape.pitch);
    return message;
  }

  OneShotSound readPlaySound(const net::Message& message)
  {
    net::MessageReader reader(message);

    OneShotSound sound;
    sound.clip = reader.read<uuids::uuid>();
    sound.position = reader.read<glm::vec3>();
    sound.volume = reader.read<float>();
    sound.group = reader.read<AudioGroup>();
    sound.shape.minDistance = reader.read<float>();
    sound.shape.maxDistance = reader.read<float>();
    sound.shape.pitch = reader.read<float>();

    const bool finite = std::isfinite(sound.position.x) && std::isfinite(sound.position.y)
      && std::isfinite(sound.position.z);
    // A NaN volume fails both comparisons.
    const bool inRange = sound.volume >= 0.0f && sound.volume <= 1.0f;

    if (reader.remaining() != 0 || sound.clip.is_nil() || !finite || !inRange || !isAudioGroup(sound.group)
        || !isWithinLimits(sound.shape))
    {
      throw net::MessageError("Refused a malformed playSound message");
    }

    return sound;
  }
}
