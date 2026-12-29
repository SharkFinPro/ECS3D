#include "SoundPreload.h"
#include "WireTypes.h"
#include <cstdint>

namespace replication {
  net::Message buildPreloadSounds(const std::vector<uuids::uuid>& clips)
  {
    net::Message message(net::MessageType::preloadSounds);
    message.write(static_cast<uint32_t>(clips.size()));

    for (const auto& clip : clips)
    {
      message.write(clip);
    }

    return message;
  }

  std::vector<uuids::uuid> readPreloadSounds(const net::Message& message)
  {
    net::MessageReader reader(message);

    const auto count = reader.read<uint32_t>();
    if (count == 0 || count > maxPreloadedSounds)
    {
      throw net::MessageError("Refused a preloadSounds message with a bad clip count");
    }

    std::vector<uuids::uuid> clips;
    clips.reserve(count);

    for (uint32_t i = 0; i < count; ++i)
    {
      const auto clip = reader.read<uuids::uuid>();
      if (clip.is_nil())
      {
        throw net::MessageError("Refused a preloadSounds message with a nil clip");
      }

      clips.push_back(clip);
    }

    if (reader.remaining() != 0)
    {
      throw net::MessageError("Refused a preloadSounds message with trailing bytes");
    }

    return clips;
  }
}
