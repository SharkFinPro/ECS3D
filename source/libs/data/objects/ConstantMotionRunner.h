#ifndef CONSTANTMOTIONRUNNER_H
#define CONSTANTMOTIONRUNNER_H

#include "ConstantMotionPose.h"
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>
#include <uuid.h>

class ConstantMotion;
class Object;
class ObjectManager;
class Transform;

namespace constantMotion {
  // Physics moves an object that owns a RigidBody, so its ConstantMotion does nothing.
  [[nodiscard]] bool ignoredByRigidBody(const Object& object);
}

// One stretch of unbroken motion: where it started, at which fixed step of the server, and how it moves.
struct MotionSegment {
  uint64_t startTick = 0;
  MotionPose base;
  MotionSpec spec;
};

// A segment and the object it moves.
using ObjectMotionSegment = std::pair<uuids::uuid, MotionSegment>;

// Drives a scene's ConstantMotion components on the server: step writes each tick's poses, and sync says which
// segments views need.
class ConstantMotionRunner {
public:
  // How long an object something writes over is left alone before views compute it again: longer than a slow
  // editor frame or a script's every other tick, so that a writer costs no segment a write.
  static constexpr double quietSeconds = 0.2;

  // The scene starts: every motion leaves from the pose it has then.
  void reset();

  void pause(uint64_t tick);

  // Moves every start by the time paused, so nothing jumps. Does nothing unless paused.
  void resume(uint64_t tick);

  // Writes each motion's pose for one tick of a running scene. A position something else wrote restarts the
  // travel from there, a rotation turns the base and keeps the travel's phase, and a scale changes neither. A
  // changed component value or parent starts a new segment.
  void step(const ObjectManager& objectManager, uint64_t tick, float tickSeconds);

  // Call after a tick's writes. Returns the segments views do not have yet: a new or changed one, or one with no
  // motion when a motion ends or something keeps writing over it. A transform whose motion ends is marked for
  // the next state delta.
  [[nodiscard]] std::vector<ObjectMotionSegment> sync(const ObjectManager& objectManager, uint64_t tick);

  // The segments views hold, for one that joins.
  [[nodiscard]] std::vector<ObjectMotionSegment> publishedSegments() const;

  // Whether views compute this object's pose, so a state delta leaves out the transform as it stands.
  [[nodiscard]] bool isShownByViews(const uuids::uuid& uuid, const Transform& transform, uint64_t changedAfter) const;

  // Whether a motion is moving this object, whether or not views compute it.
  [[nodiscard]] bool isMoving(const uuids::uuid& uuid) const { return m_states.contains(uuid); }

  // Whether any object is in motion, which views need the server's clock for.
  [[nodiscard]] bool isActive() const { return !m_states.empty(); }

private:
  struct State {
    MotionSegment segment;
    // What the transform held after the motion's last write.
    MotionPose written;
    // The transform's update id after that write, and after the newest write by anyone else.
    uint64_t ownStamp = 0;
    uint64_t externalStamp = 0;
    // Nil at the root.
    uuids::uuid parent;
    // Something else moved or turned the object since the last sync.
    bool overwritten = false;
    // Views hold a moving segment for it, which is stale after a changed component value.
    bool published = false;
    bool stale = false;
    // The last tick something else moved or turned it.
    std::optional<uint64_t> writtenOverAt;
  };

  // The objects with a ConstantMotion, listed again only after the scene's structure changed.
  const std::vector<Object*>& objectsWithMotion(const ObjectManager& objectManager);

  // The object's state, made or brought up to date with whatever was written since the last write made here.
  // nullptr when nothing moves it.
  State* follow(Object& object, Transform& transform, uint64_t tick);

  [[nodiscard]] bool isQuiet(const State& state, uint64_t tick) const;

  // Views stop computing the object, and the state delta carries it from here.
  static void end(const uuids::uuid& uuid, const State& state, const Transform& transform, uint64_t tick,
                  std::vector<ObjectMotionSegment>& out);

  std::vector<Object*> m_objects;
  const ObjectManager* m_manager = nullptr;
  uint64_t m_revision = 0;

  std::unordered_map<uuids::uuid, State> m_states;
  std::optional<uint64_t> m_pausedAt;
  float m_tickSeconds = 0.0f;
};

#endif //CONSTANTMOTIONRUNNER_H
