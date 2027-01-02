#ifndef STATEDELTASTREAM_H
#define STATEDELTASTREAM_H

#include "MotionSegments.h"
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
  // so it sends like a running one. Poses views compute from motion are left out, and while any object is in
  // motion or `animating` is set, a running scene's delta is sent even when empty, for the server's clock.
  [[nodiscard]] std::optional<net::Message> next(const ObjectManager& objectManager, SceneStatus status,
                                                 const replication::StateDeltaClock& clock = {},
                                                 const ConstantMotionRunner* motion = nullptr,
                                                 bool animating = false);

  // nullopt when there are none. Call takeObjectIds() after it, and send the ids first.
  // holdUntil: see buildMotionSegmentsMessage.
  [[nodiscard]] std::optional<net::Message> buildMotionSegments(const std::vector<ObjectMotionSegment>& segments,
                                                                uint64_t holdUntil = 0);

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
