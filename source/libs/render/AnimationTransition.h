#ifndef ANIMATIONTRANSITION_H
#define ANIMATIONTRANSITION_H

#include <animation/AnimationPlayback.h>
#include <optional>

// A state and what is left of the phase it is gliding away from.
struct PlayedState {
  AnimationState state;
  float glideOffset = 0.0f;    // shown phase minus the state's phase when the glide began, signed
  double glideStart = 0.0;     // tick
  float glideSeconds = 0.0f;   // 0: no glide

  [[nodiscard]] float phaseAtTick(double tick, float tickSeconds, float duration) const;
  // Drops a glide that has ended.
  void settle(double tick, float tickSeconds);
};

// How a view gets from one state to the next: a new clip cross-fades, and a new phase in the same one glides. All of
// it is counted from the new state's startTick, so that it does not depend on when a frame is drawn.
class AnimationTransition {
public:
  // The first state, which shows at once.
  void start(const AnimationState& state);
  void clear();

  // Whether the pose at next's startTick has to be kept as what next fades from. Ask before takeOver.
  [[nodiscard]] bool keepsPose(const AnimationState& next, bool resumed, float tickSeconds) const;

  // resumed: next is the current state with its start moved past a pause. duration is that of next's clip.
  void takeOver(const AnimationState& next, bool resumed, float tickSeconds, float duration);

  // Drops what has ended, so that ticks that go back a little after a resume bring none of it back.
  void settle(double tick, float tickSeconds);

  // Null before the first.
  [[nodiscard]] const PlayedState* current() const;

  // What fades out; null for the kept pose. Means something only while weight is below 1.
  [[nodiscard]] const PlayedState* from() const;

  // Of the current state against what fades out, 1 without a fade.
  [[nodiscard]] float weight(double tick, float tickSeconds) const;

private:
  [[nodiscard]] bool isNewClip(const AnimationState& next) const;
  void resume(const AnimationState& next);
  void changeClip(const AnimationState& next, float tickSeconds);
  void changePhase(const AnimationState& next, float tickSeconds, float duration);

  std::optional<PlayedState> m_current;
  std::optional<PlayedState> m_from;
  double m_fadeStart = 0.0;     // tick
  float m_fadeSeconds = 0.0f;   // 0: no fade
};

#endif //ANIMATIONTRANSITION_H
