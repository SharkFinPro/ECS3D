#ifndef AUDIOSYSTEM_H
#define AUDIOSYSTEM_H

#include "AudioEngine.h"
#include "AudioListenerSelection.h"
#include <OneShotSound.h>
#include <objects/components/AudioGroup.h>
#include <scenes/SceneManager.h>
#include <array>
#include <chrono>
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

// Plays the AudioSources and one-shot sounds of one scene on the engine, which must outlive it. The rules are in
// docs/architecture/audio.md.
class AudioSystem {
public:
  using Clock = std::chrono::steady_clock;

  static constexpr std::size_t maxVoices = 64;
  // A one-shot whose clip has not arrived after this long is dropped; time spent paused does not count.
  static constexpr std::chrono::milliseconds maxOneShotWait{500};
  // The most one-shots that may be without a voice; another drops the oldest of them.
  static constexpr std::size_t maxWaitingOneShots = 128;

  explicit AudioSystem(AudioEngine& engine);

  ~AudioSystem();

  AudioSystem(const AudioSystem&) = delete;
  AudioSystem& operator=(const AudioSystem&) = delete;

  // Queues a sound to play once at its position. An update starts it when its clip has loaded and it wins a voice,
  // unless it is dropped before that.
  void play(const OneShotSound& sound);

  // Stops and forgets every one-shot queued so far; one queued after this is kept.
  void discardOneShots();

  // Forgets the queued one-shots that have no voice yet.
  void discardWaitingOneShots();

  // Call once a frame. Without a listener pose the last one stays.
  void update(SceneStatus status, const AudioSceneId& scene, const ObjectManager& objectManager,
              const std::optional<AudioListenerPose>& listener, const AudioClipLookup& clips,
              Clock::time_point now = Clock::now());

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

  struct OneShot {
    OneShotSound sound;
    std::uint64_t sequence = 0;
    VoiceId voice;
    Clock::duration waited{};
    bool seen = false;
    // Ended, expired or lost its place; it is forgotten at the end of the update.
    bool finished = false;
  };

  struct Candidate {
    // Nil for a one-shot, which `sequence` then orders.
    uuids::uuid uuid;
    std::uint64_t sequence = 0;
    VoiceId* voice = nullptr;
    bool* finished = nullptr;
    float score = 0.0f;
    VoiceParams params;
    AudioClipHandle clip;
  };

  void clearSources();
  void discardOneShotsIf(bool (*matches)(const OneShot&));
  void setPaused(bool paused);
  void visit(const Object& object, const AudioClipLookup& clips);
  void visit(OneShot& shot, const AudioClipLookup& clips, Clock::duration elapsed);
  void age(OneShot& shot, Clock::duration elapsed) const;
  void offer(Candidate candidate);
  void holdVoice(VoiceId& voice, bool& finished);
  Source& track(const uuids::uuid& uuid, const AudioSource& component);
  [[nodiscard]] VoiceParams voiceParams(const AudioSource& component, const Transform& transform) const;
  [[nodiscard]] VoiceParams voiceParams(const OneShotSound& sound) const;
  [[nodiscard]] float groupVolume(AudioGroup group) const;
  [[nodiscard]] float score(const VoiceParams& params, bool hasVoice) const;
  void stopVoice(VoiceId& voice);
  void forgetUnseen();
  void forgetFinishedOneShots();
  void startMostAudible();

  AudioEngine& m_engine;
  std::unordered_map<uuids::uuid, Source> m_sources;
  std::vector<OneShot> m_oneShots;
  std::vector<Candidate> m_candidates;
  std::uint64_t m_lastSequence = 0;
  Clock::time_point m_lastUpdate;
  std::array<float, audioGroupCount> m_groupVolumes = [] {
    std::array<float, audioGroupCount> volumes{};
    volumes.fill(1.0f);
    return volumes;
  }();
  std::optional<AudioSceneId> m_scene;
  glm::vec3 m_listenerPosition{0.0f};
  std::uint64_t m_frame = 0;
  bool m_paused = false;
};

#endif  // AUDIOSYSTEM_H
