#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#endif

#include "AudioVoice.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace {
  constexpr float distanceError = 1.0f / 1024.0f;
  constexpr float minDistanceGap = 1.0e-6f;
}

AudioVoice::AudioVoice(AudioClipHandle clip)
  : m_clip(std::move(clip))
{}

AudioVoice::~AudioVoice()
{
  // Uninitializing the sound waits for the mixer to let go of it, so the buffer can follow.
  if (m_hasSound)
  {
    ma_sound_uninit(&m_sound);
  }

  if (m_hasBuffer)
  {
    ma_audio_buffer_ref_uninit(&m_buffer);
  }
}

bool AudioVoice::start(ma_engine& engine, const VoiceParams& params)
{
  m_hasBuffer = ma_audio_buffer_ref_init(ma_format_f32, m_clip->channelCount(), m_clip->samples(),
                                         m_clip->frameCount(), &m_buffer) == MA_SUCCESS;
  if (!m_hasBuffer)
  {
    return false;
  }

  // The init leaves the rate 0, which miniaudio takes to be the engine's rate.
  m_buffer.sampleRate = m_clip->sampleRate();

  m_hasSound = ma_sound_init_from_data_source(&engine, &m_buffer, 0, nullptr, &m_sound) == MA_SUCCESS;
  if (!m_hasSound)
  {
    return false;
  }

  ma_sound_set_attenuation_model(&m_sound, ma_attenuation_model_linear);
  ma_sound_set_rolloff(&m_sound, 1.0f);
  // Positions arrive in steps, which doppler would turn into pitch jumps.
  ma_sound_set_doppler_factor(&m_sound, 0.0f);
  apply(params);

  return ma_sound_start(&m_sound) == MA_SUCCESS;
}

void AudioVoice::apply(const VoiceParams& params)
{
  ma_sound_set_volume(&m_sound, params.gain);
  ma_sound_set_pitch(&m_sound, params.pitch);
  ma_sound_set_looping(&m_sound, params.looping);
  ma_sound_set_spatialization_enabled(&m_sound, params.spatial);
  ma_sound_set_position(&m_sound, params.position.x, params.position.y, params.position.z);
  // miniaudio measures distance with an approximate square root, so the mix reaches silence slightly early to be
  // silent at maxDistance. It also stops attenuating altogether when the two distances are equal, and its device
  // thread flushes denormals, so the gap between them has to be a normal number.
  const float maxDistance = std::max({ params.maxDistance * (1.0f - distanceError),
    params.minDistance + minDistanceGap,
    std::nextafter(params.minDistance, std::numeric_limits<float>::infinity()) });

  // The mixer plays at full gain while min >= max, so the order of the two writes keeps min below max in between.
  if (maxDistance > ma_sound_get_min_distance(&m_sound))
  {
    ma_sound_set_max_distance(&m_sound, maxDistance);
    ma_sound_set_min_distance(&m_sound, params.minDistance);
  }
  else
  {
    ma_sound_set_min_distance(&m_sound, params.minDistance);
    ma_sound_set_max_distance(&m_sound, maxDistance);
  }
}

void AudioVoice::setPaused(const bool paused)
{
  m_paused = paused;

  if (paused)
  {
    ma_sound_stop(&m_sound);
  }
  else
  {
    ma_sound_start(&m_sound);
  }
}

bool AudioVoice::isPlaying() const
{
  return !m_paused && !isFinished() && ma_sound_is_playing(&m_sound);
}

bool AudioVoice::isFinished() const
{
  // A looping sound only reaches its end if looping was turned on too late, and then it stays silent.
  return ma_sound_at_end(&m_sound);
}
