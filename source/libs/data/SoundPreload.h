#ifndef SOUNDPRELOAD_H
#define SOUNDPRELOAD_H

#include <Protocol.h>
#include <cstddef>
#include <vector>
#include <uuid.h>

// The clips scripts asked views to load ahead of playing them (MessageType::preloadSounds).

// The most clips one running scene may preload.
inline constexpr std::size_t maxPreloadedSounds = 64;

namespace replication {
  // At most maxPreloadedSounds clips.
  [[nodiscard]] net::Message buildPreloadSounds(const std::vector<uuids::uuid>& clips);

  // Throws net::MessageError for a count of 0 or over maxPreloadedSounds, a nil clip or a payload of the wrong
  // length.
  [[nodiscard]] std::vector<uuids::uuid> readPreloadSounds(const net::Message& message);
}

#endif //SOUNDPRELOAD_H
