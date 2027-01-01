# Animation

The root `AGENTS.md` links here. Read this note before changing a skeleton, a clip, a bone transform or the rigged test
models, and update it in the same change when that behavior moves.

## What exists

Skeletal animation is so far plain data in `source/libs/data/animation/`, headless and without JSON or wire form.
**Nothing in the engine plays a clip yet.** A model imports as one mesh with its node transforms baked into the
vertices; the file's node hierarchy, skins and clips are discarded.

| Piece | Home | What it is |
|-------|------|------------|
| `BoneTransform`, `Pose` | `BoneTransform.h` | a rotation, translation and uniform scale; a pose is one local transform per bone |
| `Bone`, `Skeleton` | `Skeleton.{h,cpp}` | the named bones, their parents and their rest transforms |
| `AnimationClip`, `BoneTrack`, `clipProblem` | `AnimationClip.{h,cpp}` | the samples over time, and the test of whether they can be used |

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
