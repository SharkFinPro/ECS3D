#ifndef MOTIONSEGMENTS_H
#define MOTIONSEGMENTS_H

#include "objects/ConstantMotionRunner.h"
#include <Protocol.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>
#include <uuid.h>

class Transform;
class ViewObjectIds;

// motionSegments messages: a uint64 hold tick, a count, then per segment (uint32 object id, uint64 start tick, base
// position and rotation, spin, velocity, float period, uint8 repeat). A segment with no spin and no velocity ends
// its object's motion. The hold tick is the one a preceding snapshot's poses are of, and 0 for a change.
[[nodiscard]] net::Message buildMotionSegmentsMessage(uint64_t holdUntil,
                                                      const std::vector<std::pair<uint32_t, MotionSegment>>& segments);

// A view's segments: for each object the one it draws and those yet to start.
class ViewMotion {
public:
  // The object's transform in the view, null when the view does not have the object.
  using Lookup = std::function<std::shared_ptr<Transform>(const uuids::uuid&)>;

  // Takes the pose to show. ending: the motion is over, and this is where it left the object.
  using Show = std::function<void(const uuids::uuid&, Transform&, const MotionPose&, bool ending)>;

  // The most segments kept for one object; past it the oldest of those yet to start are dropped.
  static constexpr std::size_t maxQueued = 64;

  // Throws net::MessageError on a malformed message, before changing anything. An unknown id is skipped.
  void receive(const net::Message& message, const ViewObjectIds& ids, const Lookup& targetOf);

  // Drops the segments of objects the view no longer has, and those made for a parent the object has left: they
  // are poses in that parent's space.
  void prune(const Lookup& targetOf);

  // Shows every object whose segment has started by the given tick, which may fall between two, and forgets the
  // segments that tick is past. No tick before an object's hold tick is shown, so it does not step back.
  void show(double tick, float tickSeconds, const Show& draw);

  // A state delta of this tick set the object's transform: an ending that old is not drawn over it.
  void noteDelta(const uuids::uuid& uuid, uint64_t tick);

  // The same poses, forgetting nothing.
  void peek(double tick, float tickSeconds, const Show& draw) const;

  void clear() { m_objects.clear(); }

  [[nodiscard]] std::size_t queuedCount() const;

private:
  struct Queued {
    MotionSegment segment;
    uuids::uuid parent;
    // An ending a later delta has overtaken.
    bool superseded = false;
  };

  struct Entry {
    std::weak_ptr<Transform> transform;
    uint64_t holdUntil = 0;
    // Ordered by start tick.
    std::vector<Queued> queue;
  };

  // Draws the entry's segment at index, if it has started and the object is still under its parent.
  static bool showSegment(const uuids::uuid& uuid, const Entry& entry, std::size_t index, double at,
                          float tickSeconds, const Show& draw);

  std::unordered_map<uuids::uuid, Entry> m_objects;
};

#endif //MOTIONSEGMENTS_H
