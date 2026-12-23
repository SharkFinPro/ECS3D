#ifndef STATEDELTASTREAM_H
#define STATEDELTASTREAM_H

#include "scenes/SceneManager.h"
#include <Protocol.h>
#include <cstdint>
#include <optional>

class ObjectManager;

// The server's run of stateDeltas: each carries only the transforms written since the one before it.
class StateDeltaStream {
public:
  // nullopt while the scene is not running, and when nothing changed. What changes while not running goes out
  // with the first running call.
  [[nodiscard]] std::optional<net::Message> next(const ObjectManager& objectManager, SceneStatus status);

private:
  uint64_t m_changedAfter = 0;
};

#endif //STATEDELTASTREAM_H
