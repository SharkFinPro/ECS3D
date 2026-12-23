#ifndef PLAYERLIMITS_H
#define PLAYERLIMITS_H

#include <cstddef>
#include <cstdint>

namespace net {

// What one player connection may send a server. The same figures apply to an editor on a play server, which
// is admitted without a token.
struct PlayerLimits
{
  int32_t maxMessageBytes = 64 * 1024;
  // 0 means no rate limit. An inputState stays near 200 bytes, so this covers 1000 of them a second about seven times.
  int32_t bytesPerSecond = 2 * 1024 * 1024;
  // Room for several seconds of input while the server's loop is stalled.
  std::size_t queueBytes = std::size_t{4} * 1024 * 1024;
};

// The waiting bytes allowed to an editor on an edit server, which sends whole projects and terrain.
inline constexpr std::size_t editorQueueBytes = std::size_t{512} * 1024 * 1024;

}

#endif //PLAYERLIMITS_H
