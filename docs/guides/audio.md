# Audio

This guide covers sound: importing it, playing it from an object or a script, where it is heard from and how loud.
It assumes the editor is running (see [Editor basics](editor-basics.md)).

## Import a sound

ECS3D plays `.wav`, `.flac` and `.mp3` files. Ogg is not supported. In a saved project, use Import Audio in the
Assets menu, or drop the files on the window; see [Saving and opening](editor-basics.md#saving-and-opening). The
sound appears in the Assets panel, and selecting it shows its UUID (universally unique identifier), which scripts
use to name it. There is no preview: you hear a sound by playing the scene.

The Coin Rush sample has both kinds of sound: a looping source and a chime its coins play from a script.
For spatial sound, start the built-in project: its Welcome scene has music, sounds on its landmarks that grow louder
as you walk toward them, and sounds that follow what moves, what gets hit and the time of day (see
[Sound](starter-scripts.md#sound) in the starter scripts).

## Play a sound from an object

Select an object, choose Add Component and pick Audio Source. Its section in the Inspector has:

| Field | What it does | Default |
|-------|--------------|---------|
| Clip | The sound. Drag one from the Assets panel onto the slot, or clear it. | none |
| Group | Music, Effects, Ambience (birds, crickets, wind and other surroundings) or Voice: which of the player's volume sliders applies. | Effects |
| Play On Start | Whether the sound plays when the scene starts. | on |
| Playing | Whether it is set to play now. Read-only here; Play On Start and scripts drive it. | |
| Loop | Start over at the end. | off |
| Volume | 0 to 1. | 1 |
| Pitch | 0.1 to 4. It changes the speed with the pitch. | 1 |
| Spatial | Position the sound at the object, so it pans and fades with distance. Off plays it the same everywhere, as suits music. | on |
| Min Distance | For a spatial sound: full volume up to here. | 5 |
| Max Distance | For a spatial sound: silent from here on. It is never below Min Distance. | 250 |

Distances are in world units, 5 per meter, so the defaults are 1 meter and 50 meters. The volume falls off in a
straight line between them.

Sound plays only while the scene runs. Pause holds it, and Stop silences it. A minimized window is silent, and its
sounds carry on where they were when it is restored.

## Where you hear it

An Audio Listener component sets the ears on an object, using its Transform. It has one field, Active. Each player
hears from the first of these that exists:

1. An active listener on the player's own object, meaning the object with their Player Controller or one below it.
2. An active listener on an object that belongs to no player.
3. The camera they are looking through, which in the editor is the viewport camera.

A listener faces along its object's forward axis. On an object with a Camera, it faces as the camera does. Most
games need no listener at all.

## Sounds from scripts

`World.playSound` plays a sound once at a position, without an object:

```csharp
bool World.playSound(string clipUuid, Vector3 position, float volume = 1f,
                     AudioGroup group = AudioGroup.Effects)
```

Every player hears it, fading over the default distances above. It cannot be moved or stopped. It returns false
and plays nothing when the scene is not running, the uuid is not a sound, a number is not finite or too many sounds
were played this tick.

To choose how far it carries and how high it sounds, give all of the arguments:

```csharp
bool World.playSound(string clipUuid, Vector3 position, float volume, AudioGroup group,
                     float minDistance, float maxDistance, float pitch)

// Full volume within 2 meters, silent from 20, a little higher than the file.
World.playSound(m_click, transform.getWorldPosition(), 1f, AudioGroup.Effects, 10f, 100f, 1.2f);
```

The three work as an Audio Source's Min Distance, Max Distance and Pitch do, and default to the same values.
Distances are in world units. A value outside the source's range is moved into it: a distance to 0.05 to 50000 units,
a pitch to 0.1 to 4, and a max distance below the min up to the min.

For a sound only one player should hear, such as a pickup chime, use `World.playSoundFor`. It takes that player's
slot (`PlayerController.getPlayerSlot()`) ahead of the same arguments, with or without the last three:

```csharp
bool World.playSoundFor(int playerSlot, string clipUuid, Vector3 position, float volume = 1f,
                        AudioGroup group = AudioGroup.Effects)
```

A slot nobody holds hears nothing. A slot outside 0 to 255 returns false.

A player's computer reads a sound's file the first time it is needed, and `World.playSound` waits only half a second
for it. To be sure the first play is heard, load the sound ahead of time, for example in a script's `start()`:

```csharp
bool World.preloadSound(string clipUuid)
```

Every player loads the file and keeps it while the scene runs, including a player who joins later. It returns false
when the uuid is not a sound, the scene is not running or 64 different sounds are already preloaded. A sound played
right after the call, before the file has loaded, can still be dropped.

To control a sound on an object, get its source with
`World.tryGetAudioSource(uuid, out AudioSource audioSource)`. It has `play()`, `stop()` and `restart()`, and a
getter and setter for each field, with `setClip(string)` and `getClipUUID()` for the clip.
`World.tryGetAudioListener` does the same for a listener's Active field.

Put `[AudioReference]` beside `[ExposeToEditor]` on a string field and the Inspector offers a slot that takes only
sounds. The field holds the sound's UUID as text.

Three [starter scripts](starter-scripts.md#sound) drive a source without code of your own: MotionSound follows how
fast the object moves, ImpactSound plays on hits, and DayNightSound fades with the sun.

This script turns a radio on and off when a player touches it, with a click. Give the object a Box Collider with Is
Trigger ticked and no Rigid Body, and an Audio Source with Loop on and Play On Start off. Then drag a sound from
the Assets panel onto the Click slot.

```csharp
using ScriptBridge;

public class Radio : ScriptBase
{
    [ExposeToEditor("Click")]
    [AudioReference]
    private string m_click = "";

    public override void onCollisionEnter(string otherUuid)
    {
        if (!World.tryGetPlayerController(otherUuid, out _)
            || !World.tryGetAudioSource(EntityId, out AudioSource radio))
        {
            return;
        }

        if (radio.getPlaying())
        {
            radio.stop();
        }
        else
        {
            radio.play();
        }

        if (m_click.Length > 0)
        {
            World.playSound(m_click, transform.getWorldPosition());
        }
    }
}
```

A source that does not loop still reads as playing after its sound has ended, so `play()` then changes nothing.
Call `restart()` to hear it again. `restart()` alone does not start a stopped source, so call `play()` as well when
it may be stopped.

## Volumes

Each player sets their own Master, Music, Effects, Ambience and Voice volumes; they are not saved in the project. A sound
plays at its own volume times its group's times the master.

- In the client, press F2 (see [Multiplayer](multiplayer.md)).
- In the editor, open Window, then Settings, then Sound (see [Settings](editor-basics.md#settings)).

## In multiplayer

The server plays nothing and sends no sound files. It tells each client what should be playing, and the client
reads the file itself. A project's own imported sounds are therefore not heard by a player who joins without the
project's files; built-in sounds, such as Coin Rush's, come with every install. A player who joins late hears a source
that is still set to play, including a one-shot that has already ended.

## Limits

- At most 64 sounds play at once, counting sources and `World.playSound`. Past that the least audible are left out:
  quiet or far ones first. A looping source comes back when there is room.
- At most 32 `World.playSound` and `World.playSoundFor` calls in one tick; the rest are dropped.
- A file loads the first time it is needed. A source starts when it is ready, but `World.playSound` waits only half
  a second, so the first play of a long clip may be dropped even though the call returned true. Preload it with
  `World.preloadSound` to avoid that.
