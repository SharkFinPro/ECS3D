# Animation

The root `AGENTS.md` links here. Read this note before changing anything in `source/libs/data/animation/` or the
rigged test models, and update it in the same change when that behavior moves.

## What exists

Skeletal animation is so far data and math in `source/libs/data/animation/`, headless.
**Nothing in the engine plays a clip yet.** A model imports as one mesh with its node transforms baked into the
vertices; the file's node hierarchy, skins and clips are discarded.

| Piece | Home | What it is |
|-------|------|------------|
| `BoneTransform`, `Pose` | `BoneTransform.h` | a rotation, translation and uniform scale; a pose is one local transform per bone |
| `Bone`, `Skeleton` | `Skeleton.{h,cpp}` | the named bones, their parents and their rest transforms |
| `skeletonToJSON`, `clipFromJSON` and their kin | `AnimationCodec.{h,cpp}` | the JSON bodies of a skeleton and a clip |
| `AnimationClip`, `BoneTrack`, `clipProblem` | `AnimationClip.{h,cpp}` | the samples over time, and the test of whether they can be used |
| `ClipBinding`, `samplePose`, `blendPoses`, `resolveModelPose` | `PoseMath.{h,cpp}` | sampling, blending and placing bones in model space |

## Transforms

A transform scales, then rotates, then translates, and `compose` applies a parent's to its child's. It is never a
matrix: with a uniform scale, composing and inverting stay closed, with no shear to represent, and a rotation can be
interpolated as it is. `inverse` needs a non-zero scale.

## Skeletons

- **Parents come before their children**, so one forward pass resolves a pose (`resolveModelPose`). Several roots are
  allowed.
- **Names are unique**, because clips bind to bones by name.
- `Skeleton::create` is the only way to make one, so a `Skeleton` always holds these rules, at most
  `Skeleton::maxBones` bones, finite rest values, rest scales above 0 and rest rotations of unit length.

## Clips

- **Sample times are a contract with whatever writes a clip:** sample i is at `i / sampleRate`, except the last, which
  is at `duration`. The last interval is shorter than the others when the duration is not a whole number of samples.
- A channel (rotations, translations or scales of one bone) holds **0, 1 or n samples**: the rest value, a constant, or
  one for every sample time. A scale of 0 is allowed, so that a clip can hide a part.
- A track naming a bone the skeleton lacks is ignored, and a bone without a track keeps its rest transform.

## Sampling

- `bindClip` matches names once per clip and skeleton; `samplePose` then takes the binding made from that clip. It stays
  in range even for a clip `clipProblem` refuses.
- A looping time wraps, also below 0; any other time is clamped to the clip.
- **Stored rotations may be off unit length**, so the sampler normalizes every one it returns. It interpolates them by
  nlerp, the shorter way round.
- **No allocation per sample:** `samplePose`, `blendPoses` and `resolveModelPose` write into a vector the caller keeps,
  which allocates only when it has to grow.

## Rigged test models

`source/tests/assets/animation/` holds five generated rigged `.glb` files of one character, for tests that need a
file with a skeleton or a clip:

| File | Fixture for |
|------|-------------|
| `mannequin.glb` | rigid parts on bone nodes, with several clips |
| `mannequin_coat.glb` | a bone whose mesh has a second primitive |
| `mannequin_skinned.glb` | a skinned mesh with joints and weights |
| `mannequin_parts.glb` | bones and meshes without clips or a skin |
| `mannequin_clips.glb` | bones and a clip without meshes |

[tools/shapes/README.md](../../tools/shapes/README.md#rigged-test-models) describes the conventions and how to
regenerate them. `source/tests/RiggedModelAssetsTest.cpp` checks the committed files.

## File format

Both bodies carry `"version": 1`:

```
{"version": 1, "bones": [{"name", "parent", "rotation": [x, y, z, w], "translation": [x, y, z], "scale"}]}
{"version": 1, "name", "duration", "sampleRate", "tracks": [{"bone", "rotations", "translations", "scales"}]}
```

- Every key of a bone is required. A channel without samples is left out of its track.
- A channel is one base64 string of a little-endian array, per sample: a rotation is four int16 (x, y, z, w; each
  component clamped to -1..1 and times 32767), a translation three float32 and a scale one float32.
- A rotation that would be read more than 1e-3 off unit length is written normalized, so that the reader takes it.
- **Rotations are not normalized on reading**, so that writing a clip that was read gives the same text. The sampler
  normalizes them anyway.
- The readers return nothing, and say why, for a malformed body rather than throwing: another version, a missing key,
  a wrong type, a number outside the float range, bad base64, a part of a sample, the int16 value -32768 (never
  written), and whatever `Skeleton::create` or `clipProblem` refuses. Unknown keys are ignored.
