#ifndef AUDIOENGINE_H
#define AUDIOENGINE_H

#include "AudioClip.h"
#include "VoiceParams.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>

#include <glm/vec3.hpp>

enum class AudioOutput {
  device,
  none
};

struct AudioEngineConfig {
  AudioOutput output = AudioOutput::device;
  // Used only without a device; a device brings its own.
  std::uint32_t sampleRate = 48000;
  std::uint32_t channelCount = 2;
};

// Names one voice. A default id names none, and an id stays dead once its voice has ended.
struct VoiceId {
  std::uint32_t index = 0;
  std::uint32_t generation = 0;

  [[nodiscard]] explicit operator bool() const { return generation != 0; }

  [[nodiscard]] bool operator==(const VoiceId&) const = default;
};

// Call every member from one thread. Only the mixer runs on the audio thread, and it frees and allocates no voice.
class AudioEngine {
public:
  explicit AudioEngine(const AudioEngineConfig& config = {});

  virtual ~AudioEngine();

  AudioEngine(const AudioEngine&) = delete;
  AudioEngine& operator=(const AudioEngine&) = delete;

  [[nodiscard]] bool hasDevice() const;

  [[nodiscard]] std::uint32_t sampleRate() const;

  [[nodiscard]] std::uint32_t channelCount() const;

  [[nodiscard]] AudioClipHandle loadClip(const std::filesystem::path& path) const;

  // The voice holds the clip until it ends. Returns a dead id for a null clip. Virtual so that a test can refuse,
  // which no clip makes miniaudio do.
  virtual VoiceId play(const AudioClipHandle& clip, const VoiceParams& params = {});

  void stop(VoiceId id);

  void setPaused(VoiceId id, bool paused);

  void update(VoiceId id, const VoiceParams& params);

  // False for a paused, finished or stopped voice.
  [[nodiscard]] bool isPlaying(VoiceId id) const;

  // Frees the voices that have ended. play does this too.
  void collectFinished();

  // Voices not yet freed, paused and uncollected finished ones included.
  [[nodiscard]] std::size_t voiceCount() const;

  // A non-finite position is ignored. forward and up are ignored together when either is non-finite or zero, or the
  // two are parallel.
  void setListener(const glm::vec3& position, const glm::vec3& forward, const glm::vec3& up);

  // Clamped to [0, 1]; a non-finite value is ignored.
  void setMasterVolume(float volume);

  // Pulls the next mixed frames, interleaved by channel. With a device open the mix belongs to it, and this only
  // zeroes the output.
  void renderFrames(std::span<float> interleaved);

private:
  struct Impl;

  std::unique_ptr<Impl> m_impl;
};

#endif  // AUDIOENGINE_H
