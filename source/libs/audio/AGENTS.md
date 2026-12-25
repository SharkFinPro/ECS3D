# AGENTS.md - ECS3DAudio

The design is in [docs/architecture/audio.md](../../../docs/architecture/audio.md).

- **miniaudio stays private.** No public header includes it or names its types. `AudioVoice.h` is internal.
- `MiniaudioImpl.cpp` is the only file that defines `MINIAUDIO_IMPLEMENTATION`. miniaudio options are target compile
  definitions, never a `#define` in one file, since struct layouts depend on them.
- **The audio thread only mixes.** Create, change and free voices on the caller's thread; register no miniaudio
  callback that allocates, frees, logs or calls back into the engine.
- **No `ECS3DData` dependency.** Loading by asset uuid and driving voices from components belong to a layer above.
- Tests use `AudioOutput::none` and `renderFrames`, so they never need a sound device.
