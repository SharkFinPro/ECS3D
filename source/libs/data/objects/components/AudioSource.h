#ifndef AUDIOSOURCE_H
#define AUDIOSOURCE_H

#include "AudioGroup.h"
#include "Component.h"
#include "WorldUnits.h"
#include <cstdint>
#include <uuid.h>

// A sound on the owner. This is data only: nothing here plays it.
class AudioSource final : public Component {
public:
  static constexpr float minVolume = 0.0f;
  static constexpr float maxVolume = 1.0f;
  static constexpr float minPitch = 0.1f;
  static constexpr float maxPitch = 4.0f;
  static constexpr float defaultPitch = 1.0f;

  // Distances are in world units. The lower limit (1 cm) keeps a distance rolloff from dividing by zero.
  static constexpr float shortestDistance = 0.01f * worldUnitsPerMeter;
  static constexpr float longestDistance = 10000.0f * worldUnitsPerMeter;
  static constexpr float defaultMinDistance = 1.0f * worldUnitsPerMeter;
  static constexpr float defaultMaxDistance = 50.0f * worldUnitsPerMeter;

  AudioSource();

  // Nil: no sound.
  [[nodiscard]] uuids::uuid getClip() const;
  void setClip(const uuids::uuid& clip);

  // A value outside the enum is ignored.
  [[nodiscard]] AudioGroup getGroup() const;
  void setGroup(AudioGroup group);

  [[nodiscard]] bool getLoop() const;
  void setLoop(bool loop);

  // Clamped to [minVolume, maxVolume].
  [[nodiscard]] float getVolume() const;
  void setVolume(float volume);

  // Clamped to [minPitch, maxPitch].
  [[nodiscard]] float getPitch() const;
  void setPitch(float pitch);

  // Whether the sound is positioned at the owner.
  [[nodiscard]] bool getSpatial() const;
  void setSpatial(bool spatial);

  // Both are clamped to [shortestDistance, longestDistance]. The max reads and saves as at least the min, so the
  // order the two are set in does not matter; the wire carries it as set.
  [[nodiscard]] float getMinDistance() const;
  void setMinDistance(float minDistance);

  [[nodiscard]] float getMaxDistance() const;
  void setMaxDistance(float maxDistance);

  // The max as set, which may lie below the min.
  [[nodiscard]] float getStoredMaxDistance() const;

  // Whether the sound plays when the scene starts. While stopped, the setter also sets the authored `playing`,
  // so start() seeds the live value like any field.
  [[nodiscard]] bool getPlayOnStart() const;
  void setPlayOnStart(bool playOnStart);

  // Runtime state: on the wire but not in the file, like ParticleEmitter's.
  [[nodiscard]] bool getPlaying() const;
  void setPlaying(bool playing);

  // Bumped by restart(); a player restarts the sound whenever it sees the value change.
  [[nodiscard]] std::uint32_t getRestartSequence() const;
  void setRestartSequence(std::uint32_t restartSequence);
  void restart();

  [[nodiscard]] nlohmann::json serialize() override;

  void loadFromJSON(const nlohmann::json& componentData) override;

  void pack(net::Message& message) const override;

  void unpack(net::MessageReader& messageReader) override;

private:
  ComponentVariable<uuids::uuid> m_clip{uuids::uuid{}};
  ComponentVariable<AudioGroup> m_group{AudioGroup::effects};
  ComponentVariable<bool> m_loop{false};
  ComponentVariable<float> m_volume{maxVolume};
  ComponentVariable<float> m_pitch{defaultPitch};
  ComponentVariable<bool> m_spatial{true};
  ComponentVariable<float> m_minDistance{defaultMinDistance};
  ComponentVariable<float> m_maxDistance{defaultMaxDistance};
  ComponentVariable<bool> m_playOnStart{true};
  ComponentVariable<bool> m_playing{true};
  ComponentVariable<std::uint32_t> m_restartSequence{0};
};

#endif //AUDIOSOURCE_H
