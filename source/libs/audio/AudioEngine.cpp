#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#endif

#include "AudioEngine.h"
#include "AudioVoice.h"
#include "StaApartment.h"
#include <Log.h>
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace {
  struct Slot {
    std::unique_ptr<AudioVoice> voice;
    std::uint32_t generation = 1;
  };

  bool isFinite(const glm::vec3& value)
  {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
  }

  // Scaled by the largest component first so that no length overflows or underflows. Zero and non-finite vectors
  // come out non-finite.
  glm::vec3 unitVector(const glm::vec3& value)
  {
    const glm::vec3 size = glm::abs(value);
    return glm::normalize(value / std::max({ size.x, size.y, size.z }));
  }

  void orientListener(ma_engine& engine, const glm::vec3& forward, const glm::vec3& up)
  {
    const glm::vec3 unitForward = unitVector(forward);
    const glm::vec3 unitUp = unitVector(up);

    if (!isFinite(unitForward) || !isFinite(unitUp) || glm::length(glm::cross(unitForward, unitUp)) <= 1.0e-4f)
    {
      return;
    }

    ma_engine_listener_set_direction(&engine, 0, unitForward.x, unitForward.y, unitForward.z);

    // miniaudio writes the up without synchronizing with the mixer, so it is only written when it changes.
    const ma_vec3f current = ma_engine_listener_get_world_up(&engine, 0);
    if (current.x != unitUp.x || current.y != unitUp.y || current.z != unitUp.z)
    {
      ma_engine_listener_set_world_up(&engine, 0, unitUp.x, unitUp.y, unitUp.z);
    }
  }

  ma_engine_config engineConfig(const AudioEngineConfig& config, const bool useDevice)
  {
    ma_engine_config result = ma_engine_config_init();

    if (!useDevice)
    {
      result.noDevice = MA_TRUE;
      result.sampleRate = std::clamp<std::uint32_t>(config.sampleRate, 8000, 384000);
      result.channels = std::clamp<std::uint32_t>(config.channelCount, 1, 8);
    }

    return result;
  }
}

struct AudioEngine::Impl {
  std::optional<StaApartment> apartment;
  ma_engine engine{};
  bool ready = false;
  bool device = false;
  std::vector<Slot> slots;
  std::vector<std::uint32_t> freeSlots;

  bool open(const AudioEngineConfig& config, const bool useDevice)
  {
    const ma_engine_config maConfig = engineConfig(config, useDevice);
    ready = ma_engine_init(&maConfig, &engine) == MA_SUCCESS;
    device = ready && useDevice;
    return ready;
  }

  [[nodiscard]] AudioVoice* find(const VoiceId id) const
  {
    if (id.index >= slots.size() || slots[id.index].generation != id.generation)
    {
      return nullptr;
    }

    return slots[id.index].voice.get();
  }

  void release(const std::uint32_t index)
  {
    slots[index].voice.reset();
    // Generation 0 is the dead id, so a wrap skips it.
    slots[index].generation = std::max(slots[index].generation + 1, 1u);
    freeSlots.push_back(index);
  }

  // The voice if it is still going, after freeing it when it has ended.
  AudioVoice* live(const VoiceId id)
  {
    AudioVoice* voice = find(id);

    if (voice && voice->isFinished())
    {
      release(id.index);
      return nullptr;
    }

    return voice;
  }

  VoiceId store(std::unique_ptr<AudioVoice> voice)
  {
    if (freeSlots.empty())
    {
      freeSlots.push_back(static_cast<std::uint32_t>(slots.size()));
      slots.emplace_back();
    }

    const std::uint32_t index = freeSlots.back();
    freeSlots.pop_back();
    slots[index].voice = std::move(voice);

    return { index, slots[index].generation };
  }
};

AudioEngine::AudioEngine(const AudioEngineConfig& config)
  : m_impl(std::make_unique<Impl>())
{
  if (config.output == AudioOutput::device)
  {
    m_impl->apartment.emplace();

    if (m_impl->open(config, true))
    {
      return;
    }

    Log::warn(LogCategory::engine, "Could not open an audio device, so there is no sound");
  }

  if (!m_impl->open(config, false))
  {
    Log::error(LogCategory::engine, "Could not start the audio engine");
  }
}

AudioEngine::~AudioEngine()
{
  m_impl->slots.clear();

  if (m_impl->ready)
  {
    ma_engine_uninit(&m_impl->engine);
  }
}

bool AudioEngine::hasDevice() const
{
  return m_impl->device;
}

std::uint32_t AudioEngine::sampleRate() const
{
  return m_impl->ready ? ma_engine_get_sample_rate(&m_impl->engine) : 0;
}

std::uint32_t AudioEngine::channelCount() const
{
  return m_impl->ready ? ma_engine_get_channels(&m_impl->engine) : 0;
}

AudioClipHandle AudioEngine::loadClip(const std::filesystem::path& path) const
{
  return loadAudioClip(path);
}

VoiceId AudioEngine::play(const AudioClipHandle& clip, const VoiceParams& params)
{
  collectFinished();

  if (!m_impl->ready || !clip)
  {
    return {};
  }

  auto voice = std::make_unique<AudioVoice>(clip);
  if (!voice->start(m_impl->engine, sanitizeVoiceParams(params)))
  {
    Log::warn(LogCategory::engine, "Could not play an audio clip");
    return {};
  }

  return m_impl->store(std::move(voice));
}

void AudioEngine::stop(const VoiceId id)
{
  if (m_impl->find(id))
  {
    m_impl->release(id.index);
  }
}

void AudioEngine::setPaused(const VoiceId id, const bool paused)
{
  if (AudioVoice* voice = m_impl->live(id))
  {
    voice->setPaused(paused);
  }
}

void AudioEngine::update(const VoiceId id, const VoiceParams& params)
{
  if (AudioVoice* voice = m_impl->live(id))
  {
    voice->apply(sanitizeVoiceParams(params));
  }
}

bool AudioEngine::isPlaying(const VoiceId id) const
{
  const AudioVoice* voice = m_impl->find(id);
  return voice && voice->isPlaying();
}

void AudioEngine::collectFinished()
{
  for (std::uint32_t index = 0; index < m_impl->slots.size(); ++index)
  {
    if (m_impl->slots[index].voice && m_impl->slots[index].voice->isFinished())
    {
      m_impl->release(index);
    }
  }
}

std::size_t AudioEngine::voiceCount() const
{
  return m_impl->slots.size() - m_impl->freeSlots.size();
}

void AudioEngine::setListener(const glm::vec3& position, const glm::vec3& forward, const glm::vec3& up)
{
  if (!m_impl->ready)
  {
    return;
  }

  if (isFinite(position))
  {
    const glm::vec3 clamped = glm::clamp(position, -audioLimits::maxCoordinate, audioLimits::maxCoordinate);
    ma_engine_listener_set_position(&m_impl->engine, 0, clamped.x, clamped.y, clamped.z);
  }

  orientListener(m_impl->engine, forward, up);
}

void AudioEngine::setMasterVolume(const float volume)
{
  if (m_impl->ready && std::isfinite(volume))
  {
    ma_engine_set_volume(&m_impl->engine, std::clamp(volume, 0.0f, 1.0f));
  }
}

void AudioEngine::renderFrames(const std::span<float> interleaved)
{
  std::ranges::fill(interleaved, 0.0f);

  if (m_impl->ready && !m_impl->device)
  {
    ma_engine_read_pcm_frames(&m_impl->engine, interleaved.data(),
                              interleaved.size() / ma_engine_get_channels(&m_impl->engine), nullptr);
  }
}
