# Animation

The root `AGENTS.md` links here. Read this note before changing anything in `source/libs/data/animation/` or the
rigged test models, and update it in the same change when that behavior moves.

## What exists

Skeletal animation is so far data and math in `source/libs/data/animation/`, headless, the
[asset records](#asset-records) that hold skeletons, clips, ragdolls and blend spaces, the [`Animator`](#animator)
component, [ragdoll definitions](#ragdolls) and [blend spaces](#blend-spaces).
[Importing a model](#importing-a-model) makes those records. A view [draws](#drawing) a model that has a skeleton as a
rig, posed by what its `Animator` says ([playing a state in a view](#playing-a-state-in-a-view)); any other model is
one mesh with its node transforms baked into the vertices. The [server](#server) starts the clips.

| Piece | Home | What it is |
|-------|------|------------|
| `Animator` | `../objects/components/Animator.{h,cpp}` | the component that says what an object plays |
| `AnimationState`, `phaseAt`, `finishedAt`, `phaseStep`, `movePhase` | `AnimationPlayback.{h,cpp}` | what an object plays, where in the clip that is, and its wire form |
| `BoneTransform`, `Pose` | `BoneTransform.h` | a rotation, translation and uniform scale; a pose is one local transform per bone |
| `Bone`, `Skeleton` | `Skeleton.{h,cpp}` | the named bones, their parents and their rest transforms |
| `skeletonToJSON`, `clipFromJSON` and their kin | `AnimationCodec.{h,cpp}` | the JSON bodies of a skeleton and a clip |
| `AnimationClip`, `BoneTrack`, `clipProblem` | `AnimationClip.{h,cpp}` | the samples over time, and the test of whether they can be used |
| `ClipBinding`, `samplePose`, `blendPoses`, `resolveModelPose` | `PoseMath.{h,cpp}` | sampling, blending and placing bones in model space |
| `bonesMatch`, `bonesMissing` | `SkeletonMatch.{h,cpp}` | whether two skeletons are the same rig, and what a clip moves that one lacks |
| `RagdollDefinition`, `ragdollProblem`, `bindRagdoll` | `Ragdoll.{h,cpp}` | a character's [ragdoll](#ragdolls), whether it can be used, and where it sits on a skeleton |
| `ragdollToJSON`, `ragdollFromJSON` | `RagdollCodec.{h,cpp}` | the JSON body of a ragdoll |
| `starterRagdoll` | `RagdollStarter.{h,cpp}` | a ragdoll to adjust, made from a skeleton alone |
| `BlendSpace`, `blendSpaceProblem`, `sampleBlendSpace` | `BlendSpace.{h,cpp}` | clips placed along [one number](#blend-spaces) |
| `blendSpaceToJSON`, `blendSpaceFromJSON` | `BlendSpaceCodec.{h,cpp}` | the JSON body of a blend space |
| `AnimationSystem` | `../../sim/AnimationSystem.{h,cpp}` | the server's [running](#server) of the Animators |
| `convertRig`, `rigBoneNames` | `../../render/RigImport.{h,cpp}` | a model file's rig as a skeleton and clips |
| `AnimationTimeline` | `../../render/AnimationTimeline.h` | which state of an object shows at a tick |
| `AnimationTransition` | `../../render/AnimationTransition.{h,cpp}` | the cross-fade and glide from one state to the next |
| `RigPlayback`, `ClipBindings`, `matchRigSkeleton` | `../../render/AnimationPose.{h,cpp}` | the pose a rigged model is drawn in |

## Playback state

`AnimationState` is what an object plays: the clip (nil for the rest pose), the server tick and phase (0..1 of the
clip) the state began at, a speed in clip seconds per second (negative plays backward) and whether it loops. The pose
follows from the state and a tick, so every side computes the same one.

- `sequence` is raised when a clip is played or stopped, so that playing the same clip again is seen.
- `blendSeconds` is the cross-fade time when `sequence` is new, and otherwise the time to glide to the new phase.
  A glide goes the shorter way round a looping clip, forward on a tie (`phaseStep`).
- A tick before the start tick reads as the start tick. A looping phase is always below 1. **A clip that does not loop
  holds the end it plays toward**: its last pose, or its first with a negative speed (1e-6 short of it counts).
  `finishedAt` asks `phaseAt`, so that the two cannot disagree.
- The packed form starts with a layer count, always 1, so that a later version can carry several layers.
  `unpackAnimationState` throws `RefusedPayload` for another count or a value out of bounds.

## Animator

The component holds what plays when a scene starts (`clip`, `playOnStart`, `speed` of -10 to 10 and `loop`) and an
`AnimationState`. The state goes on the wire and never into the file. The authored setters do not touch it. Each
method below rewrites the state from the server's current tick and sets `startTick` to it:

| Method | `sequence` | `startPhase` | `blendSeconds` | Also sets |
|--------|------------|--------------|----------------|-----------|
| `resetForStart` | 0 | 1 for a negative authored speed, else 0 | 0 | the authored `speed` and `loop`, and `clip` if `playOnStart` |
| `play` | raised | as given | as given | `clip` |
| `stop` | raised | 0 | as given | a nil `clip` |
| `setSpeed` | kept | the phase at this tick before the change | 0 | `speed` |
| `setPhase` | kept | as given | the glide time | |
| `setLoop` | kept | the phase at this tick before the change (see below) | 0 | the state's `loop` |

- `play` and `stop` keep the state's speed and loop. `sequence` wraps.
- When `setLoop` turns looping off on a lap boundary, a new lap begins in the direction of play: at 0 forward and at 1
  backward.
- **A fade or glide time that is not sent yet is kept.** Only the last state before a send goes out, and several
  ticks may pass first. Until then `setSpeed`, `setPhase` and `setLoop` keep the fade time of `play` or `stop`.
  `setSpeed` and `setLoop` keep the glide time of `setPhase` too, and a later `setPhase` replaces that. The server
  marks a state sent when it packs its recorded component edit (`markStateSent`). `pack` alone does not, and a
  received, reset, resumed, duplicated or carried state counts as sent.
- **An editor's edit changes only the authored fields on the server**, since the editor's copy of the state can be
  old and an undo carries none. The server broadcasts its own component (`applyEditorComponentEdit`).
- Bad input never makes a state the wire refuses. Speeds and phases are clamped, and a negative or non-finite time
  is 0. A non-finite speed or phase does nothing, except in `play`, where the phase is 0 so that the clip plays.
- `unpack` refuses an authored speed out of range rather than clamping it, because the drift checksum hashes the
  packed bytes.

## Playing a state in a view

A view draws transforms a little in the past (`TransformInterpolator::shownTick`), and clips follow the same tick.

- **A state waits for its `startTick`** (`AnimationTimeline`). The first one a view sees shows at once, and from
  several that arrived before it, only the newest counts. `Animator::takeArrivedStates` keeps those between two
  frames, so that none is missed. One that a resume moved shows with the first tick after the pause instead.
- **Paused, or before the first delta, the pose holds.** **Stopped, every rig is at rest**, unless the frame carries
  a `ClipPreview`: then it shows that clip at the given phase, not looped, and no Animator is read or written. A nil
  clip, or one the registry lacks, is the rest pose too. The editor's Animator preview
  ([editor.md](editor.md)) gives one object's rig such a frame (`frameFor`). A view that joins while the scene is
  paused has no tick yet and shows the state at its start until the scene runs again, so until then it can differ from
  a view that was there before.
- **A pose is built in four steps, in order:** sample the clip, fade and glide, solve, resolve to model space.
  Solving passes the pose through so far; a glide is part of the phase that is sampled.
- **A new clip cross-fades** over `blendSeconds` (`AnimationTransition`), eased, from the clip before, which plays on.
  A new clip during a fade starts instead from the pose at its start tick, which is kept and stands still. A kept pose
  of another skeleton than the one drawn is not used. A nil clip is the rest pose, so `stop` fades to rest.
- **A new phase in the same clip glides** over `blendSeconds`: the difference from the phase shown shrinks linearly
  while the state's own phase goes on. With 0 seconds the phase is taken at once, except that the phase the state was
  already at is a change of speed, which leaves a running glide as it was.
- **Fades and glides are counted from the new state's `startTick`**, so they do not depend on the frame rate. A state
  that a resume moved moves what is under way along. `AnimationTimeline` takes a state for one only if it differs from
  the one before in a later start alone, the view has drawn a pause since the last one, and the ticks jumped: a script
  can send the same state on every tick.
- **A model's bones are matched to the skeleton by name** (`rigBoneNames`), since models that share one may order them
  differently. A bone the skeleton lacks keeps its own rest on its parent.
- A pose that is not finite is not taken, since the renderer throws for one.

## Server

`AnimationSystem` (`../../source/libs/sim/AnimationSystem.{h,cpp}`) runs a scene's Animators on the server. It
reads only the state and the clip's duration and name, and evaluates no pose.

- **Starting:** every Animator that has not started gets `resetForStart`, before the scripts start and on each
  tick. `BindingContext::takeSpawned` does the same for spawned ones, so a spawn message carries their state.
  `Animator::startIfNeeded` does it once, and [every script call](#scripts) does it first, so an earlier `play`
  holds.
- **Copies:** duplicating a running object carries over whether it has started and reported its end.
- **Pause:** a resume moves every `startTick` by the time paused (`Animator::resume`), so no phase jumps. While
  paused, the tick scripts' handlers and spawns use is the one the pause began (`ServerApp::setScriptTick`), so
  what they set or start is as of then.
- **Finishing:** a clip that does not loop raises one event per `sequence`, which calls `onAnimationFinished` on
  the object's scripts. An event is dropped when, before its turn, the object goes or its Animator plays or stops
  (`AnimationSystem::stillFinished`). A clip that is not registered never finishes and does not count as playing.
  There is one event per play: a finished clip resumed with `setLoop(true)` and then `setLoop(false)` raises no second
  one.
- **Clock:** views read the server's tick from state deltas. A running scene's delta is sent even when empty
  while a clip plays or a fade or glide runs, when a state is new (every one is on a run's first step), and for half
  a second after. A fade or glide is counted to its end even when a later state replaces it, except one that a
  handler outside a step (a player joining, an object spawned) replaces before the next step.

## Scripts

`World.tryGetAnimator(uuid, out Animator)` reaches an object's Animator
(`../../source/libs/scripting/bindings/AnimatorBindings.{h,cpp}`). The methods change the running state, never the
authored fields, at the server's tick.

- Every call but `tryGetAnimator` starts a component that has not started, and records it for the views.
- In an unstarted `ObjectManager` (a stopped scene, a scene script preview) nothing starts or changes, so Play uses
  the authored values: getters answer what a start would give (`Animator::startState`), `isFinished` false, setters do
  nothing, `play` and `playClip` return false.
- `play(name)` takes a clip of the skeleton of the object's `ModelRenderer` model by the name it was imported with,
  not one given to the asset in the editor (`clipNamed`; a skeleton has one clip of a name). `playClip(uuid)` takes
  any clip record, without asking about the skeleton. Both return false and change nothing when there is none.
- Without a start phase a clip begins at 0, or at 1 under a negative speed. So a clip that does not loop, played and
  then turned backward, is at its beginning and finishes at once: set the speed first.
- A script may call these every tick. `setSpeed` leaves out a change under 2% of the speed playing, which can rest
  that far from what was asked; the Animator keeps the asked speed (`requestSpeed`) for `getSpeed`, so a ramp adds
  up. `setPhase` ignores a change under 1/500 of the clip (the shorter way round a loop), or at speed 0 only an
  unchanged phase. `stop` does nothing without a clip.
- `getPhase` and `isFinished` answer for the server's tick: only views fade and glide. A handler's `play` while the
  scene is paused counts from the resume.

## Drawing

`ECS3DRender` draws through `GpuAssetCache`, whose `RigAssetCache` is the rig half, and `RenderSystem`.

- **A model is a rig when it has a skeleton record** (`RiggedModelKinds`). Records come and go at run time, so each
  model is asked again when the registry changes. A cached object of a model that changed kind keeps drawing, in its
  last pose, until its replacement is ready, and a file read as the other kind is dropped and read again.
- **The rig's file is read again** as `vke::readRiggedModelFile` reads it for import, skins cut into rigid parts, and
  loaded as a `vke::RiggedModel`. The flattened model of `getModel` is still what the inspector, previews and collider
  builds use. A rig that fails to load draws the placeholder, and is listed as a failed asset while the model is a rig.
- **One `vke::RiggedObject` and `RigPlayback` per owner.** A swap between models keeps the playback, and the old rig
  plays on until the new one replaces it.
- **The time is the app's `AnimationFrame`** (`setAnimationFrame`): stopped, or the tick transforms are shown at.
- Rigs cannot go into an `ObjectBatch`: each is posed on the renderer's workers and submitted on its own every frame
  with `renderRiggedObject`, which also serves picking and, with `renderRiggedOutline`, the selection outline.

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

## Ragdolls

A `RagdollDefinition` describes a character's ragdoll as data: which bones become bodies, the shape and mass of each,
and the joint that holds it to the body above, with that joint's limits. **Nothing simulates one yet**, and of the
joint kinds only a hinge has a solver (`HingeJoint`'s).

- A body names its bone, and the skeleton says which body is above it: the one on the nearest ancestor bone that has
  one. Bodies may be listed in any order.
- A body whose bone the skeleton lacks is ignored and is no body's parent, since re-importing a skeleton must not
  invalidate authored work.
- **A joint's angle 0 is the skeleton's rest pose**, whereas a `HingeJoint`'s is the pose it is first solved in.
- `ragdollProblem` checks every shape size whatever the kind, so that switching the kind never makes a definition
  unusable.
- `starterRagdoll` reads only the rest pose, so no mesh and no bone name changes its result. No body goes on:
  - a helper: a subtree whose every bone sits on its parent or on an earlier bone outside it (the targets of inverse
    kinematics), or a leaf on the line between its parent and a sibling (a twist bone)
  - a bone short beside the whole skeleton (fingers)
  - the bones above a tree's first branch (a root on the floor), unless what hangs below reaches less than half as far
    as they are long (the links of a robot arm before its jaws)
- A bone gets a capsule to the next body below it, a box around several, or a sphere. Every joint is a ball with the
  same limits, and half of the mass is shared evenly, half by volume. A tail of many links that are each short beside a
  larger character gets no body.

## Blend spaces

A `BlendSpace` lets one number pick between clips of a skeleton, such as walking to running by speed. It holds the
skeleton and 2 to 16 entries, each a clip and a value, with the values strictly rising. **Nothing plays one yet.**

- `sampleBlendSpace` gives the two entries around a parameter and the weight of the upper one. On an entry, or
  outside the range, both are that one entry, so a caller samples one clip. A parameter that is not finite counts as
  the lowest value. It allocates nothing.

## Reading a model's rig

`convertRig` turns the bones, clips and warnings that the renderer's `vke::readRiggedModelFile` read into a `Skeleton`
and its clips. It is in `ECS3DRenderCore` and needs only the renderer's `RigBones.h`, which has no Vulkan in it, so tests
build the input by hand.

- **Bones keep the file's order.** A repeated bone or clip name gets `_2`, `_3` and so on, never a name the file has,
  and bytes that are not UTF-8 are replaced. Match a file's bones to a skeleton through `rigBoneNames`.
- A clip without a name becomes `clip`, and a name is cut to what fits a record's key.
- A bone the clip does not move gets no track. A channel that never changes is one sample, also where it differs from
  the rest.
- Bones that cannot make a `Skeleton`, such as a mirrored one with its negative scale, throw. A clip that
  `clipProblem` refuses is left out. The reader's warnings come first, then one for each rename and dropped clip.
- `bonesMatch` takes bones in any order and allows rounding in their rest transforms.

## Asset records

A skeleton, a clip, a ragdoll and a blend space are body-carrying assets (`AssetType::Skeleton`,
`AssetType::AnimationClip`, `AssetType::Ragdoll`, `AssetType::BlendSpace`), with their code in
`source/libs/data/assets/AnimationAssets.{h,cpp}`.

- **Ids are derived** for all but a blend space: a name-based (version 5) uuid with the model's uuid as namespace and
  the name `skeleton`, `clip:<clip name>` or `ragdoll`, so the same model and clip name always give the same record.
- **The registry key** (`AssetRecord::path`, `name` in a project) is `<model uuid>/skeleton`,
  `<skeleton uuid>/<clip name>` or `<model uuid>/ragdoll`. A clip name may hold `/`.
- **A skeleton has one ragdoll** (`ragdollForSkeleton`), so every object and model that uses the skeleton shares it.
  Its model is the one in the skeleton's body, and it is not keyed under the skeleton, where a clip named `ragdoll`
  would take the key. Importing a model or clips leaves it alone. No import makes one; the editor does on request
  ([editor.md](editor.md#ragdoll-editing)).
- **A blend space is named by its author**, like a particle effect: its uuid is random and its key is that free name.
  A skeleton may have several (`blendSpacesForSkeleton`, and `blendSpaceNamed` for one by name).
- **Bodies** are the codec's JSON ([File format](#file-format)) plus `"model"` for a skeleton and `"skeleton"` for a
  clip or a ragdoll.
- **A model may name its skeleton** (`AssetRecord::skeleton`, the optional `"skeleton"` of a model), so that several
  models share one. Nil, the default, means the skeleton derived from the model. `skeletonForModel` reads a named one
  first and gives nothing when no skeleton record has it, without falling back. Only code sets it so far, through the
  `setModelSkeleton` message ([replication.md](replication.md#asset-mutations)).
- **A skeleton, clip or ragdoll record is refused** (`animationRecordProblem`) when its body or codec fails, the owner
  uuid is missing or nil, a clip has no name, the skeleton of a clip or ragdoll is not registered, or its uuid or key
  is not the derived one. A ragdoll body whose bone the skeleton lacks is not refused, and the project checker warns
  of it. So is a clip name too long for an `addAsset` (the key is at most `maxAssetNameLength` bytes). The registry,
  the add from an editor and the project checker all ask it. A skeleton whose model has no record is fine.
- **A blend space record is refused** only for a nil uuid, an empty or too long name or a body its codec refuses. It
  does not need its skeleton or clips to be registered, since importing a model again can remove a clip, and that must not drop
  authored work on the next save. The project checker warns of a skeleton or clip that is not there, and of a clip of
  another skeleton.
- So a clip or ragdoll must be registered after its skeleton: a project load and a snapshot take skeletons first.
- **The registry keeps what it parsed** (`AssetRegistry::skeleton`, `animationClip`, `ragdoll` and `blendSpace`),
  so reading one parses nothing.
- **Deleting takes the rig along** (`assetsRemovedWith`): a skeleton takes its clips, ragdoll and blend spaces, and a
  model takes its named and its derived skeleton, each with those, unless another model uses it. The editor sends one
  `removeAsset` per asset, the picked one last, as one undo step ([undo-redo.md](undo-redo.md#grouped-entries)). The
  registry and the server remove only the asset a message names. Clips and ragdolls left without their skeleton are
  refused, and so dropped, on the next load and by a view that takes a snapshot meanwhile. Blend spaces are kept.
- A script's `string` field marked `[AnimationClipReference]` is drawn as a clip slot.

`edits/RigEdits.{h,cpp}` plans what a model file's skeleton and clips change, and applies the plan as one undo step.

- **Importing a file again** keeps the uuids and display names: for a model with its own skeleton, `planRigImport`
  replaces a changed record, removes a clip the file no longer has and gives no op for an unchanged one.
- **With a shared skeleton** no skeleton record is made: the model names it, and only the clips it lacks by name are
  added, under the skeleton's own model id. None of the skeleton's clips is changed or removed.
- **A clip from another file** (a shared import, or `planClipImport`) carries `"separate": true` in its body, so that
  importing the skeleton's own model again keeps it. That file having a clip of the name takes it over.
- A changed skeleton that other models name gives a warning. A record body over `maxRigBodyBytes` is not planned,
  since an edit server drops a connection that sends a message over 64 MiB.
- Limits: that cap is per record, and all bodies together still have to fit one snapshot message (64 MiB). Undoing an
  import removes the skeleton even when another editor has since attached clips, a ragdoll or models to it.

## Importing a model

The editor reads a `.glb` or `.gltf` file it imports on the renderer's job pool (`readRig`,
`../../source/libs/editor/RigReading.cpp`, turned as the flattened model is loaded). The headless `RigImportFlow.h`
plans the result, so the model, its skeleton and its clips are one undo step. Other model formats, `.fbx` included,
import without a rig.

- **What is imported:** the rig of a file with animations or a skin, as a skeleton and its clips. Any other file gets
  only its model record. A file of clips without a mesh gets the record and a warning.
- **Sharing is asked** about when a model without a skeleton brings a rig whose bones match skeletons of the project
  (`bonesMatch`): the model names the one picked and adds only the clips it lacks, or keeps its own. Questions queue,
  and one whose skeletons are all deleted meanwhile falls away. A model that has been removed is not asked about.
- **"Import as rig"** on a `.glb` or `.gltf` model without a skeleton reads the project's file as a rig, static parts
  included, then adds or shares as above. A file without a mesh, or one that cannot be read, changes nothing.
- **"Import clips..."** on a skeleton reads a file that is not copied into the project and adds its clips
  (`planClipImport`). A file without clips is refused, and so is one whose clips move bones the skeleton lacks.
- **The model record waits** for the read. A read that fails, or a rig that cannot be converted or planned, still adds
  the model and says why. Opening or creating another project drops pending reads, and so does a server that stops
  being editable. Save As keeps them. A model that had a record and is removed meanwhile is not added again.
- **A pending import counts as unsaved**, so closing or replacing the project asks first. An import that finishes after
  Play was pressed is recorded in the play history, so its undo step is discarded at Stop.
- **Importing again** finds the record by its path and keeps its uuid. A model that has a skeleton is read as a rig
  whatever the file holds, so it stays one. A shared skeleton is kept while the file's bones still match it, and
  otherwise the model gets its own, with a warning. Importing a model that shares a skeleton again adds only the clips
  the skeleton lacks, and changes and removes none. Of two imports of one path, only the newer is published.
- **Not kept:** the mesh is still flattened, so the file's rigid parts and skin weights are not stored.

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

The skeleton, clip, ragdoll and blend space bodies carry `"version": 1`:

```
{"version": 1, "bones": [{"name", "parent", "rotation": [x, y, z, w], "translation": [x, y, z], "scale"}]}
{"version": 1, "name", "duration", "sampleRate", "tracks": [{"bone", "rotations", "translations", "scales"}]}
{"version": 1, "bodies": [{"bone", "mass",
  "shape": {"kind", "center": [x, y, z], "rotation": [x, y, z, w], "halfExtents": [x, y, z], "radius", "height"},
  "joint": {"kind", "axis": [x, y, z], "lowerLimit", "upperLimit", "swingLimit", "damping"}}]}
{"version": 1, "skeleton": "<uuid>", "entries": [{"clip": "<uuid>", "value": 1.5}]}
```

- Every key of a bone, a ragdoll and a blend space is required. A channel without samples is left out of its track.
- A shape's kind is `capsule`, `box` or `sphere`, and a joint's is `ball`, `hinge` or `fixed`.
- A channel is one base64 string of a little-endian array, per sample: a rotation is four int16 (x, y, z, w; each
  component clamped to -1..1 and times 32767), a translation three float32 and a scale one float32.
- A rotation that would be read more than 1e-3 off unit length is written normalized, so that the reader takes it.
- **Rotations are not normalized on reading**, so that writing a clip that was read gives the same text. The sampler
  normalizes them anyway.
- The readers return nothing, and say why, for a malformed body rather than throwing: another version, a missing key,
  a wrong type, a number outside the float range, bad base64, a part of a sample, the int16 value -32768 (never
  written), an unknown kind, and whatever `Skeleton::create`, `clipProblem`, `ragdollProblem` or `blendSpaceProblem`
  refuses. Unknown keys are ignored.
