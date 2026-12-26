#ifndef AUDIOSYSTEM_H
#define AUDIOSYSTEM_H

#include "AudioEngine.h"
#include "AudioListenerSelection.h"
#include <objects/components/AudioGroup.h>
#include <scenes/SceneManager.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <unordered_map>
#include <vector>
#include <uuid.h>

#include <glm/vec3.hpp>

class AudioSource;
class Object;
class ObjectManager;
class Transform;

// Which loaded scene the objects belong to; a change in either part means a different scene.
struct AudioSceneId {
  uuids::uuid projectLoad;
  uuids::uuid scene;

  [[nodiscard]] bool operator==(const AudioSceneId&) const = default;
};

// Empty when there is no such sound; a null handle while it is loading or after it failed.
using AudioClipLookup = std::function<std::optional<AudioClipHandle>(const uuids::uuid&)>;

// Plays the AudioSources of one scene on the engine, which must outlive it. The rules are in
// docs/architecture/audio.md.
class AudioSystem {
public:
  static constexpr std::size_t maxVoices = 64;

  explicit AudioSystem(AudioEngine& engine);

  ~AudioSystem();

  AudioSystem(const AudioSystem&) = delete;
  AudioSystem& operator=(const AudioSystem&) = delete;

  // Call once a frame. Without a listener pose the last one stays.
  void update(SceneStatus status, const AudioSceneId& scene, const ObjectManager& objectManager,
              const std::optional<AudioListenerPose>& listener, const AudioClipLookup& clips);

  // Holds every voice at once, until an update with a running scene.
  void pause();

  // Clamped to [0, 1]; a non-finite value or an unknown group is ignored. Applies from the next update.
  void setGroupVolume(AudioGroup group, float volume);

private:
  struct Source {
    uuids::uuid clip;
    std::uint32_t restartSequence = 0;
    VoiceId voice;
    // A one-shot that ended or lost its place; only a restart, a clip change or `playing` going off clears it.
    bool finished = false;
    std::uint64_t seenFrame = 0;
  };

  struct Candidate {
    uuids::uuid uuid;
    Source* source = nullptr;
    float score = 0.0f;
    VoiceParams params;
    AudioClipHandle clip;
  };

  void clear();
  void setPaused(bool paused);
  void visit(const Object& object, const AudioClipLookup& clips);
  Source& track(const uuids::uuid& uuid, const AudioSource& component);
  [[nodiscard]] VoiceParams voiceParams(const AudioSource& component, const Transform& transform) const;
  [[nodiscard]] float score(const VoiceParams& params, bool hasVoice) const;
  void stopVoice(Source& source);
  void forgetUnseen();
  void startMostAudible();

  AudioEngine& m_engine;
  std::unordered_map<uuids::uuid, Source> m_sources;
  std::vector<Candidate> m_candidates;
  std::array<float, audioGroupCount> m_groupVolumes{ 1.0f, 1.0f, 1.0f };
  std::optional<AudioSceneId> m_scene;
  glm::vec3 m_listenerPosition{0.0f};
  std::uint64_t m_frame = 0;
  bool m_paused = false;
};

#endif  // AUDIOSYSTEM_H
