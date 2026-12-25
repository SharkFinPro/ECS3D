# AGENTS.md - ECS3DAudio

The design is in [docs/architecture/audio.md](../../../docs/architecture/audio.md).

- **miniaudio stays private.** No public header includes it or names its types. `AudioVoice.h` is internal.
- `MiniaudioImpl.cpp` is the only file that defines `MINIAUDIO_IMPLEMENTATION`. miniaudio options are target compile
  definitions, never a `#define` in one file, since struct layouts depend on them.
- **The audio thread only mixes.** Create, change and free voices on the caller's thread; register no miniaudio
  callback that allocates, frees, logs or calls back into the engine.
- `AudioSystem` and the listener choice read `ECS3DData`; `AudioEngine`, clips and voices stay free of it. Loading files
  by asset path belongs to the caller. The server does not link this library.
- Tests use `AudioOutput::none` and `renderFrames`, so they never need a sound device.
