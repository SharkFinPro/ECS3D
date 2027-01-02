# Timelines

The root `AGENTS.md` links here. Read this note before changing anything in `source/libs/data/timeline/`, and update
it in the same change when that behavior moves.

## What exists

Timelines are so far data and math, headless, in `TimelineTracks.{h,cpp}`: the tracks and their rules. **Nothing in
the engine holds or plays a timeline yet.**

A `TimelineClip` is a duration and a list of tracks:

| Track | Keys hold | What it means |
|-------|-----------|---------------|
| `FieldTrack` | a value and an ease | one field of one component of an object, over time |
| `CameraTrack` | an object | which camera shows from that time on |
| `SoundTrack` | a clip and a volume | a sound started at that time |
| `EventTrack` | a name | an event raised at that time |

A nil object on a field or sound track means the object that owns the timeline.

## Rules

`timelineProblem` refuses a non-finite number, a key outside [0, duration], keys of a track not in strictly rising
time, an empty component, field or event name, two value types in one field track, a camera key without an object, a
sound key without a clip, a volume outside [0, 1] and anything over the limits in `TimelineClip`. A track without keys
is fine.

**Sampling** (`sampleTrack`). The first value holds before the first key and the last after the last. A key's ease
shapes the span to the next key. Numbers and vectors blend per component, so rotations in Euler degrees from 0 to 360
make a full turn. Bools and strings step.

**Point keys** (camera, sound, event). `advanceTimeline` returns the new time and the spans passed, and
`forEachPassed` visits the keys in a span. Each key is passed once per pass; one at 0 and one at the duration are both
passed when a loop wraps. Whoever starts playback visits the keys at its first time with `{ time, time, true }`.

**Advancing.** Without looping the time stops at the duration and the timeline is finished. Looping keeps it in
[0, duration). A step longer than a looping clip passes the whole clip once plus the remainder, so a stalled server
does not raise its events many times over. A negative step counts as 0: playback does not run backward.
