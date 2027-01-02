#ifndef ANIMATIONSYSTEM_H
#define ANIMATIONSYSTEM_H

#include <uuid.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

struct AnimationState;
class Animator;
class AssetRegistry;
class ObjectManager;

// A clip that does not loop and reached the end it plays toward.
struct FinishedAnimation {
  uuids::uuid object;
  std::string clipName;
  // The state's, which a later play or stop raises.
  uint16_t sequence = 0;
  // One added in its place has the same sequence if neither has played or stopped.
  std::weak_ptr<const Animator> animator;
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

  // One tick of a running scene. Returns those it started, and records the clips that finished.
  Changed fixedUpdate(const ObjectManager& objectManager, const AssetRegistry& assetRegistry, uint64_t tick,
                      float tickSeconds);

  // Of the last fixedUpdate, in list order.
  [[nodiscard]] const std::vector<FinishedAnimation>& finished() const { return m_finished; }

  // False once the object is gone, or its Animator was replaced or has since played or stopped: a stale event.
  [[nodiscard]] static bool stillFinished(const ObjectManager& objectManager, const FinishedAnimation& finished);

  // Whether views need the server's clock for something that animates.
  [[nodiscard]] bool needsClock(uint64_t tick) const;

  void pause(uint64_t tick);

  // The tick the pause began, empty unless paused.
  [[nodiscard]] std::optional<uint64_t> pausedAt() const { return m_pausedAt; }

  // Moves every start by the time paused. Does nothing unless paused.
  Changed resume(const ObjectManager& objectManager, uint64_t tick);

  void reset();

private:
  // Remembers a running fade or glide, which the next state may replace while views still run it.
  void noteBlend(const AnimationState& state, uint64_t tick, float tickSeconds);

  std::vector<FinishedAnimation> m_finished;
  std::optional<uint64_t> m_pausedAt;
  // The last tick fixedUpdate ran.
  std::optional<uint64_t> m_steppedAt;
  // The last tick on which a clip played or a state was new.
  std::optional<uint64_t> m_animatedAt;
  // The tick, with its fraction, at which the longest fade or glide seen ends.
  std::optional<double> m_blendingUntil;
  uint64_t m_clockTailTicks = 0;
};

#endif //ANIMATIONSYSTEM_H
