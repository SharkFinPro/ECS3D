#ifndef PARTICLEEMITTER_H
#define PARTICLEEMITTER_H

#include "Component.h"
#include "PlayerVisibility.h"
#include <cstdint>
#include <uuid.h>

// Puts a particle effect on the owner. This is data only: playback lives in the renderer.
class ParticleEmitter final : public Component {
public:
  static constexpr float minSpeed = 0.0f;
  static constexpr float maxSpeed = 10.0f;

  ParticleEmitter();

  // Nil: no effect.
  [[nodiscard]] uuids::uuid getEffect() const;
  void setEffect(const uuids::uuid& effect);

  // Whether the effect plays when the scene starts. While stopped, the setter also sets the authored `playing`,
  // so start() seeds the live value like any field.
  [[nodiscard]] bool getPlayOnStart() const;
  void setPlayOnStart(bool playOnStart);

  // Runtime state: the file format does not carry it (the authored value always follows playOnStart), but the
  // wire does, so a running object's snapshot keeps the server's live value across Object::unpack's stop and
  // restart.
  [[nodiscard]] bool getPlaying() const;
  void setPlaying(bool playing);

  // Bumped by restart(); the renderer restarts the effect whenever it sees the value change.
  [[nodiscard]] std::uint32_t getRestartSequence() const;
  void setRestartSequence(std::uint32_t restartSequence);
  void restart();

  // Playback rate multiplier, clamped to [minSpeed, maxSpeed].
  [[nodiscard]] float getSpeed() const;
  void setSpeed(float speed);

  // Whether the owner is destroyed once the effect has finished.
  [[nodiscard]] bool getDestroyWhenFinished() const;
  void setDestroyWhenFinished(bool destroyWhenFinished);

  [[nodiscard]] PlayerVisibility getVisibility() const;
  void setVisibility(const PlayerVisibility& visibility);

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

private:
  ComponentVariable<uuids::uuid> m_effect{uuids::uuid{}};
  ComponentVariable<bool> m_playOnStart{true};
  ComponentVariable<bool> m_playing{true};
  ComponentVariable<std::uint32_t> m_restartSequence{0};
  ComponentVariable<float> m_speed{1.0f};
  ComponentVariable<bool> m_destroyWhenFinished{false};
  ComponentVariable<PlayerVisibility> m_visibility{PlayerVisibility{}};
};

#endif //PARTICLEEMITTER_H
