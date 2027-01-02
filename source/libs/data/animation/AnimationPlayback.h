#ifndef ANIMATIONPLAYBACK_H
#define ANIMATIONPLAYBACK_H

#include <uuid.h>
#include <cstdint>

namespace net {
  class Message;
  class MessageReader;
}

// What an object plays. The server replicates it, and every side computes the same pose from it.
struct AnimationState {
  uuids::uuid clip;            // nil: the rest pose
  uint64_t startTick = 0;      // the server tick this state began on
  float startPhase = 0.0f;     // 0..1 of the clip at startTick
  float speed = 1.0f;          // clip seconds per second; negative plays backward
  bool loop = true;
  float blendSeconds = 0.0f;   // with a new sequence the cross-fade time, otherwise the phase glide time
  uint16_t sequence = 0;       // raised when a clip is played or stopped, so playing the same clip again is seen

  bool operator==(const AnimationState&) const = default;
};

// A phase this close to an end of the clip is at that end.
inline constexpr double phaseEndTolerance = 1e-6;

// Where the state is at a tick, in clips: a looping state is not wrapped, so 2.25 is a quarter into the third lap
// and -0.5 is half a lap backward of the start. One that does not loop stays in 0..1.
[[nodiscard]] double positionAt(const AnimationState& state, double tick, float tickSeconds, float duration);

// How far through the clip the state is at a tick, 0..1. A looping state never returns 1.
[[nodiscard]] float phaseAt(const AnimationState& state, double tick, float tickSeconds, float duration);

// Whether a clip that does not loop has reached the end it plays toward.
[[nodiscard]] bool finishedAt(const AnimationState& state, double tick, float tickSeconds, float duration);

// The signed step from one phase to another, when looping the shorter way round and forward on a tie.
[[nodiscard]] float phaseStep(float from, float to, bool loop);

// A phase moved by a step, wrapped when looping and otherwise held to the clip.
[[nodiscard]] float movePhase(float phase, float by, bool loop);

void packAnimationState(net::Message& message, const AnimationState& state);

[[nodiscard]] AnimationState unpackAnimationState(net::MessageReader& reader);   // throws RefusedPayload

#endif //ANIMATIONPLAYBACK_H
