# Audio

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

`ECS3DAudio` (`source/libs/audio`) plays sound files with an optional position, the `AudioSource` components of a scene
and the one-shot sounds of its scripts. It depends on `ECS3DData`, `ECS3DLog`, glm and miniaudio. The client and the
editor link it; the server is headless and does not.

## Why miniaudio

miniaudio is a single header with backends for Windows, macOS, Linux, iOS and Android, loads the system audio
libraries at run time, and includes WAV, FLAC and MP3 decoders, a mixer and a spatializer. It is public domain or
MIT No Attribution (MIT-0) at the user's choice, so it costs nothing at any revenue and needs no credit. It is fetched
or installed as [build.md](build.md#dependencies-and-vcpkg) describes; only its header is used.

## Engine, clips and voices

`AudioEngine` opens the default device, or runs without one (`AudioOutput::none`), where `renderFrames` pulls the
mix. When no device can be opened it warns once and carries on without one; the null backend is compiled out
(`MA_NO_NULL`) so that such a machine reports `hasDevice() == false`.

`loadClip` decodes a whole WAV, FLAC or MP3 file into float samples at the file's channel count and sample rate. It
returns null for a missing, empty or undecodable file, and for one that decodes to more than `maxAudioClipSamples`
(512 MB of samples). Every load decodes again; [`AudioClipCache`](#loading-the-clips) keeps them.

`play` starts a voice and returns a `VoiceId`, an index with a generation, so an id of an ended voice does nothing.
A voice shares its clip's samples and keeps the clip alive. An ended voice is freed by `collectFinished`, by the next
`play`, or by the next call that changes it. The number of voices is not limited.

`sanitizeVoiceParams` (`VoiceParams.h`) states how out-of-range and non-finite parameters are treated.

## Distance, panning and handedness

The distance gain is linear: full at or inside `minDistance`, zero at or beyond `maxDistance`.
`audioAttenuation` (`AudioAttenuation.h`) is that formula, for code that has to decide what is audible. The mix uses
miniaudio's linear model, and `AudioVoice` adjusts the `maxDistance` it passes so that the two agree:

- miniaudio stops attenuating when its two distances are equal, and its device thread flushes denormals to zero, so
  the voice keeps `maxDistance` at least 1e-6, or one float step, above `minDistance`. Equal distances then cut the
  sound off just past them, as `audioAttenuation` does.
- miniaudio's distances are approximate, so the voice pulls `maxDistance` in by 0.1%. This is noticeable when the
  two distances are nearly equal compared with their size.

The inverse model is not used because it never reaches zero.

Panning is miniaudio's: at any distance above zero, a spatial sound straight ahead plays at half gain in each
stereo channel, and one fully to a side plays at full gain there and a fifth in the other. A non-spatial voice is
not panned or attenuated. Doppler is off, since positions are set in steps.

The world is glm's right-handed one (+y up), which is also miniaudio's default: right is `cross(forward, up)`. A
listener looking along +z therefore has -x on its right, as the camera does.

## Threads

Call `AudioEngine` from one thread. miniaudio mixes on its own thread, which advances each voice's playback state
(cursor, end flag and node state). It allocates and frees nothing and never calls into the engine. miniaudio does not
synchronize the listener's up vector, so changing it can misplace one block of panning.

Known limit: if the device is lost and the system does not reroute it, voices stop advancing and are not collected.

Without a device, `renderFrames` is the mixer and runs on the caller's thread.

On Windows, miniaudio puts the thread that opens a device in COM's multithreaded apartment, which the editor's file
dialogs are not made for. An engine with a device holds a single-threaded one first (`StaApartment`), so create and
destroy it on the app's main thread.

## Loading the clips

`AudioClipCache` maps the uuid of an `Audio` record to its clip. Its `get` is the lookup
[`AudioSystem`](#playing-the-scene) takes: empty for a uuid that is no `Audio` record, and a null clip while the file is
loading or after it failed. Decoding a long file takes long enough to drop frames, so one worker thread loads them in
request order; results are taken in by `update` on the caller's thread. A path resolves with `resolveAssetPath`: the
project folder's file, else the built-in one, and a path that leaves the project folder is refused.

A failed file is logged once and not tried again until the cache is reset or its record changes. A record that goes,
changes type or names another path drops its clip and its queued load. A load that was running during a reset is
discarded. Destroying the cache drops the queue and waits only for the file being decoded.

Clips are dropped only all at once, by a reset. Nothing evicts them one by one, so memory is the sum of every clip
asked for since the last reset, each up to 512 MB, and a decode in progress takes a few times its clip's size. A clip
a voice is playing lives until the voice ends.

## In the apps

The client and the editor each own an `AudioPlayback`: the engine, the clip cache and the `AudioSystem`, destroyed in
reverse. Once a frame they give it an `AudioFrame` after the camera is set and before rendering, under the `Audio`
profile scope. The scene status is stopped once the connection is lost; the editor reads that
from its `EditorConnectionTracker`, so a later join is heard again. The fallback listener is the view the frame
renders from (`audioListenerFromView`), in the editor the viewport camera. The editor is heard only while the scene
runs: paused holds its voices and stopped has none. A machine without a sound device runs the same and is silent.

A minimized window is silent and its voices are held, as in a paused scene. The renderer can hold the frame loop while
the window is minimized, so the apps pass its state events to `windowStateChanged`, which holds the voices without
waiting for an update.

The clips are reset when the scene identity, the project root or the `GpuAssetCache` reset count changes. The count
advances when the editor replaces an imported file, so the new file is heard the next time the sound starts; a voice
already playing keeps the old one. A reset drops every clip, whichever file changed, so a sound that is playing carries
on while its clip loads again, and one that has yet to start waits for it.

## One-shot sounds

`World.playSound` reaches each view as a `playSound` message ([replication.md](replication.md)). Both apps hand it to
`AudioPlayback::receive`, and `AudioSystem` plays it once, spatial, at the fixed position with the distances and pitch
of its `SoundShape` (`data/OneShotSound.h`). The shape's defaults are an `AudioSource`'s (distances of 1 m and 50 m, in
world units like a source's, and pitch 1), and a script's values are clamped to a source's limits. Its gain is its volume times the group volume, applied every frame, and it shares the voice limit below,
scored as a component is; on an exact tie a one-shot goes first, the older of two ahead. A one-shot that does not fit,
ends, or names no `Audio` record is forgotten.

A sound waits for its clip to load for at most `AudioSystem::maxOneShotWait` (500 ms), counted from the first update
that sees it and not while paused, and is then dropped. A clip's first play may therefore be dropped while it loads.
An update asks for the one-shots' clips before the sources', but a file already being decoded still comes first. At most
`AudioSystem::maxWaitingOneShots` (128) wait without a voice; another drops the oldest of them.

A paused scene holds the voices and starts none. A stopped `sceneStatus` message drops the sounds queued ahead of it and
keeps those behind it, so `AudioPlayback::receive` takes it in message order; the server stops the scene to change it.
An update of a stopped scene drops everything, and one of a different scene what an earlier update had seen.

An update drops the sounds still waiting when the window has been minimized since the previous one, so those that
piled up do not all play on restore. A long frame alone drops nothing.

## Preloading

`World.preloadSound` asks every view to load a clip ahead of the one-shot that needs it. The server keeps the clips
of the running scene, each once and at most `maxPreloadedSounds` (64), and sends them in `preloadSounds` messages
([replication.md](replication.md)). `AudioPlayback` holds that list and asks the cache for each clip once a frame,
so a load starts in the frame the message arrives, and a cache reset or a changed record loads the clip again. The
cache evicts nothing else, so a loaded clip is there for the first play. A stopped `sceneStatus` drops the list;
the clips stay until the next reset. A uuid with no `Audio` record and a file that fails are treated as
`playSound` treats them.

Preloads share the one load queue, behind what that frame's one-shots and sources ask for, so a one-shot of another
clip can still wait behind them.

An `AudioSource`'s clip is not loaded when the scene loads. It is first asked for by an update of a running or
paused scene that finds the source playing, so a source a script starts later, or one in a stopped scene, has not
loaded its clip.

## Volumes

Each user's master, music, effects, ambience and voice volumes (0 to 1, default 1) are preferences, not project data:
`audioSettings` (`settings/AudioSettings.h`) keeps them under `client.audio.*` in `client-settings.json` and
`editor.audio.*` in `settings.json`. `applyAudioVolumes` (`AudioVolumeApply.h`) hands the master to the engine and
the rest to the `AudioSystem`, so a sound plays at master times group. Playing voices take a change without
restarting. The master does not enter the choice of which sounds play; a group volume does, through the gain above.

The editor and the client apply their volumes every frame, so a slider is heard while it is dragged.

## Listener

`chooseAudioListener` (`AudioListenerSelection.h`) takes an active `AudioListener` on an object of this client's player
slot, else one on an object of no player, else the fallback pose the caller passes (the render camera), else nothing.
An object belongs to the slot of its own or its nearest ancestor's `PlayerController`, and another player's listener
is never used. It needs a `Transform`; the first match in object tree order wins. Forward is its world rotation applied
to -z, the engine's forward for an unrotated object, and up the same applied to +y. On an object with a `Camera`,
active or not, both come from that camera's view (`cameraViewOf`) instead, so moving a listener onto the camera does
not change what is heard.

## Playing the scene

`AudioSystem::update` runs once a frame with the scene status and identity (project load id and scene uuid), the
objects, the listener pose and a lookup from clip uuid to clip. The lookup is empty when there is no such sound and
holds a null clip while the sound is loading or after it failed.

- Stopped: no voices. Paused: voices held, none started. A different scene identity stops everything first.
- Running: each object with a `Transform` and a playing `AudioSource` with a sound has a voice. Its parameters
  apply every frame; gain is volume times group volume.
- A new clip or `restartSequence` restarts the sound once, the value at first sight being the baseline. `playing` going
  off stops it, and on again starts from the beginning.
- A one-shot that ended does not replay until one of those happens, turning loop on included.
- A clip that is not loaded yet starts when it arrives, unless the source has stopped meanwhile. A playing voice keeps
  its samples while the clip reloads or is replaced, until it restarts.
- A sound that no longer exists stops its voice, and starts again if it returns. An ended one-shot stays ended.
- A removed object or component stops its voice and is forgotten.
- A clip the engine cannot play counts as ended, so it is not retried until the source restarts.

At most `AudioSystem::maxVoices` (64) play, the most audible: gain, times `audioAttenuation` for a spatial sound. A
playing voice counts as 10% louder so near equals do not swap, and the uuid breaks exact ties. A looping sound that
lost its place starts over when it fits again; a one-shot that lost it counts as ended.

A client that joins late hears once any one-shot whose `playing` is still true, `playOnStart` or not, because it plays
at first sight, as particle effects do.
