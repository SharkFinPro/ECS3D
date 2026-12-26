#ifndef AUDIOVOLUMEAPPLY_H
#define AUDIOVOLUMEAPPLY_H

#include "AudioPlayback.h"
#include <AudioSettings.h>

// Header only, so that this library does not depend on ECS3DSettings. The master volume goes to the engine, which
// keeps it out of the choice of which sounds play.
inline void applyAudioVolumes(AudioPlayback& playback, const audioSettings::Volumes& volumes)
{
  playback.engine().setMasterVolume(volumes.master);
  playback.setGroupVolume(AudioGroup::music, volumes.music);
  playback.setGroupVolume(AudioGroup::effects, volumes.effects);
  playback.setGroupVolume(AudioGroup::voice, volumes.voice);
  playback.setGroupVolume(AudioGroup::ambience, volumes.ambience);
}

#endif  // AUDIOVOLUMEAPPLY_H
