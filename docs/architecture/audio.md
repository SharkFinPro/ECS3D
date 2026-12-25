# Audio

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

`ECS3DAudio` (`source/libs/audio`) is a small wrapper over miniaudio that loads sound files. It depends on
`ECS3DLog`, glm and miniaudio, and nothing else in the engine. No app uses it yet, and the server is headless, so
it does not link it.

## Why miniaudio

miniaudio is a single header with backends for Windows, macOS, Linux, iOS and Android, loads the system audio
libraries at run time, and includes WAV, FLAC and MP3 decoders, a mixer and a spatializer. It is public domain or
MIT No Attribution (MIT-0) at the user's choice, so it costs nothing at any revenue and needs no credit. It is fetched
or installed as [build.md](build.md#dependencies-and-vcpkg) describes; only its header is used.

## Clips

`loadAudioClip` decodes a whole WAV, FLAC or MP3 file into float samples at the file's channel count and sample rate.
It returns null for a missing, empty or undecodable file, and for one that decodes to more than
`maxAudioClipSamples` (512 MB of samples). Every load decodes again, so caching belongs to the caller.

## Voice parameters and distance

`sanitizeVoiceParams` (`VoiceParams.h`) states how out-of-range and non-finite parameters are treated.

The distance gain (`audioAttenuation`, `AudioAttenuation.h`) is linear: full at or inside `minDistance`, zero at or
beyond `maxDistance`.
