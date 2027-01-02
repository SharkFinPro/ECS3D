#ifndef ANIMATIONSYSTEM_H
#define ANIMATIONSYSTEM_H

#include <uuid.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class Animator;
class AssetRegistry;
class Object;
class ObjectManager;

// A clip that does not loop and reached the end it plays toward.
struct FinishedAnimation {
  uuids::uuid object;
  std::string clipName;
};

// Runs the server's side of the scene's Animators. No pose is evaluated.
class AnimationSystem {
public:
  // The Animators whose state was rewritten, for the caller to replicate.
  using Changed = std::vector<std::pair<uuids::uuid, std::shared_ptr<Animator>>>;

  // Views draw behind the server, so they need its clock a while after the last animation.
  static constexpr float clockTailSeconds = 0.5f;

  // Starts every Animator that has not started.
  static Changed start(const ObjectManager& objectManager, uint64_t tick);

  // The same for spawned subtrees, before they are sent.
  static void startSpawned(const std::vector<std::shared_ptr<Object>>& spawned, uint64_t tick);

  // One tick of a running scene. Returns those it started, and records the clips that finished.
  Changed fixedUpdate(const ObjectManager& objectManager, const AssetRegistry& assetRegistry, uint64_t tick,
                      float tickSeconds);

  // Of the last fixedUpdate, in list order.
  [[nodiscard]] const std::vector<FinishedAnimation>& finished() const { return m_finished; }

  // Whether views need the server's clock for something that animates.
  [[nodiscard]] bool needsClock(uint64_t tick) const;

  void pause(uint64_t tick);

  // Moves every start by the time paused. Does nothing unless paused.
  Changed resume(const ObjectManager& objectManager, uint64_t tick);

  void reset();

private:
  std::vector<FinishedAnimation> m_finished;
  std::optional<uint64_t> m_pausedAt;
  // The last tick on which something animated.
  std::optional<uint64_t> m_animatedAt;
  uint64_t m_clockTailTicks = 0;
};

#endif //ANIMATIONSYSTEM_H
