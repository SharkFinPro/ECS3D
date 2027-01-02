#ifndef ANIMATOR_H
#define ANIMATOR_H

#include "Component.h"
#include "../../animation/AnimationLayer.h"
#include "../../animation/AnimationPlayback.h"
#include <uuid.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class Object;

// Says what its owner plays. This is data only: every side works out the pose from the state.
class Animator final : public Component {
public:
  static constexpr float minSpeed = -10.0f;
  static constexpr float maxSpeed = 10.0f;
  static constexpr std::size_t maxArrivedStates = 32;

  // A state per layer, the base first.
  using LayerStates = std::array<AnimationState, maxAnimationLayers>;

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

  // The further layers, over the base. Never null, and replaced rather than changed, so a view can hold it.
  [[nodiscard]] std::shared_ptr<const AnimationLayers> getLayers() const;
  // Cut to what fits, weights clamped to 0..1; a non-finite weight is 1.
  void setLayers(AnimationLayers layers);
  void setLayerWeight(std::size_t layer, float weight);

  // Runtime state: on the wire, never in the file.
  [[nodiscard]] AnimationState getState() const;
  // Layer 0 is the base. A layer that does not exist has a default state.
  [[nodiscard]] AnimationState getLayerState(std::size_t layer) const;

  // The states unpacked since the last take, oldest first, so that a view misses none that arrived between two frames.
  [[nodiscard]] std::vector<AnimationState> takeArrivedStates(std::size_t layer = 0);

  // The state a start at `tick` gives, from the authored fields.
  [[nodiscard]] AnimationState startState(std::uint64_t tick) const;

  // These rewrite the state from `tick`, the server's current one.
  void resetForStart(std::uint64_t tick);
  void play(const uuids::uuid& clip, float blendSeconds, float startPhase, std::uint64_t tick);
  using Component::stop;
  void stop(float blendSeconds, std::uint64_t tick);
  void setSpeed(float speed, std::uint64_t tick, float tickSeconds, float duration);
  void setPhase(float phase, float seconds, std::uint64_t tick);
  void setLoop(bool loop, std::uint64_t tick, float tickSeconds, float duration);
  // Like play and stop, on one layer; nothing for a layer that does not exist.
  void playOnLayer(std::size_t layer, const uuids::uuid& clip, float blendSeconds, float startPhase, bool loop,
                   std::uint64_t tick);
  void stopLayer(std::size_t layer, float blendSeconds, std::uint64_t tick);
  // The server has packed the state for every view, so later changes may replace its fade or glide time.
  void markStateSent();

  // The last speed a script asked for and was too small a change to apply, so that its small steps add up. An
  // applied change, a start or an unpack drops it. Server bookkeeping, neither saved nor sent.
  void requestSpeed(float speed);
  [[nodiscard]] std::optional<float> getRequestedSpeed() const;

  // Calls resetForStart unless the component has started already; true when it did.
  bool startIfNeeded(std::uint64_t tick);
  // Moves a started state on by the time since `pausedAt`, so its phase is the one it paused at.
  bool resume(std::uint64_t pausedAt, std::uint64_t tick);
  // True the first time the current sequence is found finished.
  bool takeFinished(std::uint64_t tick, float tickSeconds, float duration);
  bool takeLayerFinished(std::size_t layer, std::uint64_t tick, float tickSeconds, float duration);
  // Takes over what pack leaves out, for a live copy of `source`.
  void continueFrom(const Animator& source);

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

  // Takes the authored fields of a packed form and returns its states without assigning them. Refuses what unpack does.
  LayerStates unpackAuthored(net::MessageReader& messageReader);

private:
  struct LayerRuntime {
    ComponentVariable<AnimationState> state{AnimationState{}};
    bool finishedTaken = false;
    std::vector<AnimationState> arrived;
  };

  // Null for the base and for a layer that does not exist.
  [[nodiscard]] LayerRuntime* runtimeOf(std::size_t layer);

  // Starts a new sequence of the state.
  void raise(AnimationState state, float startPhase, float blendSeconds, std::uint64_t tick);

  // Moves the state on within its sequence.
  void adjust(AnimationState state, float startPhase, float glideSeconds, std::uint64_t tick);

  ComponentVariable<uuids::uuid> m_clip{uuids::uuid{}};
  ComponentVariable<bool> m_playOnStart{true};
  ComponentVariable<float> m_speed{1.0f};
  ComponentVariable<bool> m_loop{true};
  ComponentVariable<AnimationState> m_state{AnimationState{}};
  ComponentVariable<std::shared_ptr<const AnimationLayers>> m_layers{std::make_shared<const AnimationLayers>()};
  std::array<LayerRuntime, maxAnimationLayers - 1> m_layerRuntimes;

  // Whether blendSeconds is a fade (of play or stop) or a glide (of setPhase) that is not sent yet.
  bool m_sequenceRaised = false;
  bool m_glideUnsent = false;

  std::vector<AnimationState> m_arrivedStates;

  // Server bookkeeping, neither saved nor sent.
  bool m_started = false;
  bool m_finishedTaken = false;
  std::optional<float> m_requestedSpeed;
};

// Starts every Animator in the subtrees that has not started, as objects spawned mid-run need before they are sent.
void startAnimators(const std::vector<std::shared_ptr<Object>>& roots, std::uint64_t tick);

#endif //ANIMATOR_H
