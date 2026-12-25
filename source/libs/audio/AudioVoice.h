#ifndef AUDIOVOICE_H
#define AUDIOVOICE_H

#include "AudioClip.h"
#include "VoiceParams.h"

#include <miniaudio.h>

// One playing instance of a clip. Private to this library. Created, changed and destroyed on the caller's thread,
// while the mixer advances its playback state. miniaudio points into the object, so it never moves.
class AudioVoice {
public:
  explicit AudioVoice(AudioClipHandle clip);

  ~AudioVoice();

  AudioVoice(const AudioVoice&) = delete;
  AudioVoice& operator=(const AudioVoice&) = delete;

  [[nodiscard]] bool start(ma_engine& engine, const VoiceParams& params);

  void apply(const VoiceParams& params);

  void setPaused(bool paused);

  [[nodiscard]] bool isPlaying() const;

  [[nodiscard]] bool isFinished() const;

private:
  AudioClipHandle m_clip;
  ma_audio_buffer_ref m_buffer{};
  ma_sound m_sound{};
  bool m_hasBuffer = false;
  bool m_hasSound = false;
  bool m_paused = false;
};

#endif  // AUDIOVOICE_H
