#ifndef ANIMATOR_H
#define ANIMATOR_H

#include "Component.h"
#include "../../animation/AnimationPlayback.h"
#include <uuid.h>
#include <cstdint>

// Says what its owner plays. This is data only: every side works out the pose from the state.
class Animator final : public Component {
public:
  static constexpr float minSpeed = -10.0f;
  static constexpr float maxSpeed = 10.0f;

  Animator();

  // Authored: what plays when the scene starts. Nil: no clip.
  [[nodiscard]] uuids::uuid getClip() const;
  void setClip(const uuids::uuid& clip);

  [[nodiscard]] bool getPlayOnStart() const;
  void setPlayOnStart(bool playOnStart);

  // Clamped to [minSpeed, maxSpeed]; negative plays backward.
  [[nodiscard]] float getSpeed() const;
  void setSpeed(float speed);

  [[nodiscard]] bool getLoop() const;
  void setLoop(bool loop);

  // Runtime state: on the wire, never in the file.
  [[nodiscard]] AnimationState getState() const;

  // These rewrite the state from `tick`, the server's current one.
  void resetForStart(std::uint64_t tick);
  void play(const uuids::uuid& clip, float blendSeconds, float startPhase, std::uint64_t tick);
  using Component::stop;
  void stop(float blendSeconds, std::uint64_t tick);
  void setSpeed(float speed, std::uint64_t tick, float tickSeconds, float duration);
  void setPhase(float phase, float seconds, std::uint64_t tick);

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

  // Takes the authored fields of a packed form and returns its state without assigning it. Refuses what unpack does.
  AnimationState unpackAuthored(net::MessageReader& messageReader);

private:
  // Starts a new sequence of the state.
  void raise(AnimationState state, float startPhase, float blendSeconds, std::uint64_t tick);

  // Moves the state on within its sequence.
  void adjust(AnimationState state, float startPhase, float glideSeconds, std::uint64_t tick);

  ComponentVariable<uuids::uuid> m_clip{uuids::uuid{}};
  ComponentVariable<bool> m_playOnStart{true};
  ComponentVariable<float> m_speed{1.0f};
  ComponentVariable<bool> m_loop{true};
  ComponentVariable<AnimationState> m_state{AnimationState{}};

  // Whether the state's startTick is the tick play or stop raised its sequence.
  bool m_sequenceRaised = false;
};

#endif //ANIMATOR_H
