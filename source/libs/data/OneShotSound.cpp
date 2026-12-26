#include "OneShotSound.h"
#include "WireTypes.h"
#include <cmath>

namespace replication {
  net::Message buildPlaySound(const OneShotSound& sound)
  {
    net::Message message(net::MessageType::playSound);
    message.write(sound.clip);
    message.write(sound.position);
    message.write(sound.volume);
    message.write(sound.group);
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

    const bool finite = std::isfinite(sound.position.x) && std::isfinite(sound.position.y)
      && std::isfinite(sound.position.z);
    // A NaN volume fails both comparisons.
    const bool inRange = sound.volume >= 0.0f && sound.volume <= 1.0f;

    if (reader.remaining() != 0 || sound.clip.is_nil() || !finite || !inRange || !isAudioGroup(sound.group))
    {
      throw net::MessageError("Refused a malformed playSound message");
    }

    return sound;
  }
}
