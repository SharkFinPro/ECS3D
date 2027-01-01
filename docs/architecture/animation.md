# Animation

The root `AGENTS.md` links here. Read this note before changing a skeleton, a clip or a bone transform, and update
it in the same change when that behavior moves.

## What exists

Skeletal animation is so far plain data in `source/libs/data/animation/`, headless, with a JSON form and no wire form.
**Nothing in the engine plays a clip yet.**

| Piece | Home | What it is |
|-------|------|------------|
| `BoneTransform`, `Pose` | `BoneTransform.h` | a rotation, translation and uniform scale; a pose is one local transform per bone |
| `Bone`, `Skeleton` | `Skeleton.{h,cpp}` | the named bones, their parents and their rest transforms |
| `AnimationClip`, `BoneTrack`, `clipProblem` | `AnimationClip.{h,cpp}` | the samples over time, and the test of whether they can be used |
| `skeletonToJSON`, `clipFromJSON` and their kin | `AnimationCodec.{h,cpp}` | the JSON bodies of a skeleton and a clip |

## Transforms

A transform scales, then rotates, then translates, and `compose` applies a parent's to its child's. It is never a
matrix: with a uniform scale, composing and inverting stay closed, with no shear to represent, and a rotation can be
interpolated as it is. `inverse` needs a non-zero scale.

## Skeletons

- **Parents come before their children**, so one forward pass can place every bone. Several roots are allowed.
- **Names are unique**, because clips bind to bones by name.
- `Skeleton::create` is the only way to make one, so a `Skeleton` always holds these rules, at most
  `Skeleton::maxBones` bones, finite rest values, rest scales above 0 and rest rotations of unit length.

## Clips

- **Sample times are a contract with whatever writes a clip:** sample i is at `i / sampleRate`, except the last, which
  is at `duration`. The last interval is shorter than the others when the duration is not a whole number of samples.
- A channel (rotations, translations or scales of one bone) holds **0, 1 or n samples**: the rest value, a constant, or
  one for every sample time. A scale of 0 is allowed, so that a clip can hide a part.
- **Stored rotations may be slightly off unit length**, so whatever reads one normalizes it.

## File format

Both bodies carry `"version": 1`:

```
{"version": 1, "bones": [{"name", "parent", "rotation": [x, y, z, w], "translation": [x, y, z], "scale"}]}
{"version": 1, "name", "duration", "sampleRate", "tracks": [{"bone", "rotations", "translations", "scales"}]}
```

- Every key of a bone is required. A channel without samples is left out of its track.
- A channel is one base64 string of a little-endian array, per sample: a rotation is four int16 (x, y, z, w; each
  component clamped to -1..1 and times 32767), a translation three float32 and a scale one float32.
- A rotation more than 1e-3 off unit length is normalized before it is written, so that the reader does not refuse it.
- **Rotations are not normalized on reading**, so that writing a clip that was read gives the same text. The sampler
  normalizes them anyway.
- The readers return nothing, and say why, for a malformed body rather than throwing: another version, a missing key,
  a wrong type, a number outside the float range, bad base64, a part of a sample, the int16 value -32768 (never
  written), and whatever `Skeleton::create` or `clipProblem` refuses. Unknown keys are ignored.
