# Animation

The root `AGENTS.md` links here. Read this note before changing a skeleton, a clip, a bone transform or the playback
state, and update it in the same change when that behavior moves.

## What exists

Skeletal animation is so far plain data in `source/libs/data/animation/`, headless and without JSON form.
**Nothing in the engine plays a clip yet.**

| Piece | Home | What it is |
|-------|------|------------|
| `BoneTransform`, `Pose` | `BoneTransform.h` | a rotation, translation and uniform scale; a pose is one local transform per bone |
| `Bone`, `Skeleton` | `Skeleton.{h,cpp}` | the named bones, their parents and their rest transforms |
| `AnimationClip`, `BoneTrack`, `clipProblem` | `AnimationClip.{h,cpp}` | the samples over time, and the test of whether they can be used |
| `AnimationState`, `phaseAt`, `finishedAt`, `glidePhase` | `AnimationPlayback.{h,cpp}` | what an object plays, where in the clip that is, and its wire form |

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

## Playback state

`AnimationState` is what an object plays: the clip (nil for the rest pose), the server tick and phase (0..1 of the
clip) the state began at, a speed in clip seconds per second (negative plays backward) and whether it loops. The pose
follows from the state and a tick, so every side computes the same one.

- `sequence` is raised when a clip is played or stopped, so that playing the same clip again is seen.
- `blendSeconds` is the cross-fade time when `sequence` is new, and otherwise the time to glide to the new phase.
  `glidePhase` goes the shorter way round a looping clip, forward on a tie.
- A tick before the start tick reads as the start tick. A looping phase is always below 1. **A clip that does not loop
  holds the end it plays toward**: its last pose, or its first with a negative speed (1e-6 short of it counts).
  `finishedAt` asks `phaseAt`, so that the two cannot disagree.
- The packed form starts with a layer count, always 1, so that a later version can carry several layers.
  `unpackAnimationState` throws `RefusedPayload` for another count or a value out of bounds.
