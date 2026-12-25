#ifndef AUDIOCLIP_H
#define AUDIOCLIP_H

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

// A whole sound file decoded to interleaved float samples at its own sample rate. Immutable, so every voice
// playing it shares it.
class AudioClip {
public:
  AudioClip(std::vector<float> samples, std::uint32_t channelCount, std::uint32_t sampleRate);

  [[nodiscard]] float durationSeconds() const;

  [[nodiscard]] std::uint32_t channelCount() const;

  [[nodiscard]] std::uint32_t sampleRate() const;

  [[nodiscard]] std::size_t frameCount() const;

  [[nodiscard]] const float* samples() const;

private:
  std::vector<float> m_samples;
  std::uint32_t m_channelCount;
  std::uint32_t m_sampleRate;
};

using AudioClipHandle = std::shared_ptr<const AudioClip>;

// 512 MB of float samples: a small compressed file can otherwise expand until memory runs out.
inline constexpr std::size_t maxAudioClipSamples = 512 * 1024 * 1024 / sizeof(float);

// Decodes a WAV, FLAC or MP3 file. Returns null, after logging why, when there is nothing playable at the path or
// it holds more than maxSamples samples across all channels.
[[nodiscard]] AudioClipHandle loadAudioClip(const std::filesystem::path& path,
                                            std::size_t maxSamples = maxAudioClipSamples);

#endif  // AUDIOCLIP_H
