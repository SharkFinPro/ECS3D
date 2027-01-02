# Timelines

The root `AGENTS.md` links here. Read this note before changing anything in `source/libs/data/timeline/`, and update
it in the same change when that behavior moves.

## What exists

Timelines are so far data and math, headless: the tracks and their rules in `TimelineTracks.{h,cpp}` and the JSON in
`TimelineCodec.{h,cpp}`. **Nothing in the engine holds or plays a timeline yet.**

A `TimelineClip` is a duration and a list of tracks:

| Track | Keys hold | What it means |
|-------|-----------|---------------|
| `FieldTrack` | a value and an ease | one field of one component of an object, over time |
| `CameraTrack` | an object | which camera shows from that time on |
| `SoundTrack` | a clip and a volume | a sound started at that time |
| `EventTrack` | a name | an event raised at that time |

A nil object on a field or sound track means the object that owns the timeline.

## JSON

```json
{ "duration": 5.0,
  "tracks": [
    { "kind": "field", "object": "<uuid, or empty for the owner>", "component": "LightRenderer", "field": "diffuse",
      "keys": [ { "time": 0.0, "value": 0.2, "ease": "linear" } ] },
    { "kind": "camera", "keys": [ { "time": 0.0, "object": "<uuid>" } ] },
    { "kind": "sound", "object": "", "keys": [ { "time": 1.0, "clip": "<audio uuid>", "volume": 1.0 } ] },
    { "kind": "event", "keys": [ { "time": 2.0, "name": "doorOpen" } ] } ] }
```

- `component` is a component's registry key, or `Script:<ClassName>`. `field` is a top-level `serialize()` key, or
  the exposed field's name for a script. Neither is checked against the scene here.
- A `value` is a number, an array of 2 to 4 numbers, a bool or a string.
- `ease` is `step`, `linear` or `smooth` (3t^2 - 2t^3); missing means `linear`. A missing `volume` is 1, and a missing
  track `object` is the owner.
- Unknown keys are ignored. Anything else that is malformed, and anything `timelineProblem` refuses, gives no clip;
  the problem names the track and key, counted from 0.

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
