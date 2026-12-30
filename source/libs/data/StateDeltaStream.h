#ifndef STATEDELTASTREAM_H
#define STATEDELTASTREAM_H

#include "ObjectIds.h"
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

  // The objectIds message a view needs before the delta next() just returned. Call it after every next(), since
  // ids are also retired when there is no delta.
  [[nodiscard]] std::optional<net::Message> takeObjectIds() { return m_ids.takeUnsent(); }

  // The whole table, for a view being sent a snapshot of its own.
  [[nodiscard]] std::optional<net::Message> objectIdTable() const { return m_ids.buildTable(); }

private:
  ServerObjectIds m_ids;
  uint64_t m_changedAfter = 0;
};

#endif //STATEDELTASTREAM_H
