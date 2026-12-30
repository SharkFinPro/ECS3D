#ifndef CONSTANTMOTIONRUNNER_H
#define CONSTANTMOTIONRUNNER_H

#include "ConstantMotionPose.h"
#include <cstdint>
#include <optional>
#include <unordered_map>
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

// Writes the poses of a scene's ConstantMotion components on the server.
class ConstantMotionRunner {
public:
  // The scene starts: every motion leaves from the pose it has then.
  void reset();

  void pause(uint64_t tick);

  // Moves every start by the time paused, so nothing jumps. Does nothing unless paused.
  void resume(uint64_t tick);

  // Writes each motion's pose for one tick of a running scene. A position something else wrote restarts the
  // travel from there, a rotation turns the base and keeps the travel's phase, and a scale changes neither.
  void step(const ObjectManager& objectManager, uint64_t tick, float tickSeconds);

private:
  struct State {
    MotionSegment segment;
    // What the transform held after the motion's last write.
    MotionPose written;
  };

  // The objects with a ConstantMotion, listed again only after the scene's structure changed.
  const std::vector<Object*>& objectsWithMotion(const ObjectManager& objectManager);

  static void follow(State& state, const MotionSpec& spec, const MotionPose& current, uint64_t tick,
                     float tickSeconds);

  std::vector<Object*> m_objects;
  const ObjectManager* m_manager = nullptr;
  uint64_t m_revision = 0;

  std::unordered_map<uuids::uuid, State> m_states;
  std::optional<uint64_t> m_pausedAt;
};

#endif //CONSTANTMOTIONRUNNER_H
