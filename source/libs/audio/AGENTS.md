# AGENTS.md - ECS3DAudio

The design is in [docs/architecture/audio.md](../../../docs/architecture/audio.md).

- **miniaudio stays private.** No public header includes it or names its types.
- `MiniaudioImpl.cpp` is the only file that defines `MINIAUDIO_IMPLEMENTATION`. miniaudio options are target compile
  definitions, never a `#define` in one file, since struct layouts depend on them.
- **No `ECS3DData` dependency.** Loading by asset uuid belongs to a layer above.
