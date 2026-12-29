#ifndef STATEDELTASTREAM_H
#define STATEDELTASTREAM_H

#include "Replication.h"
#include "scenes/SceneManager.h"
#include <Protocol.h>
#include <cstdint>
#include <optional>

class ObjectManager;

// The server's run of stateDeltas: each carries only the transforms written since the one before it.
class StateDeltaStream {
public:
  // nullopt while the scene is stopped, and when nothing changed. A paused scene's scripts can still move things,
  // so it sends like a running one.
  [[nodiscard]] std::optional<net::Message> next(const ObjectManager& objectManager, SceneStatus status,
                                                 const replication::StateDeltaClock& clock = {});

private:
  uint64_t m_changedAfter = 0;
};

#endif //STATEDELTASTREAM_H
