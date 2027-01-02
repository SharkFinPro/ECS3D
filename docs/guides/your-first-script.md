# Your First Script

Gameplay in ECS3D is written in C#. A script is a class that derives from `ScriptBase` and is attached to an
object. The server runs it, so it affects every connected view. This guide builds a pickup that bobs up and
down and reports when a player touches it.

## Where scripts live

The server compiles every `.cs` file under `scripts/UserScripts` next to its executable, including
subfolders, into one assembly. In a source build that folder is `bin/scripts/UserScripts`. The repository's
own copy is `source/libs/scripting/UserScripts`, and each build copies it over the `bin` folder.

- To start a script, use Assets, then New Script in the editor (or the plus button in the Assets panel). It
  writes `<Name>.cs` into `scripts/UserScripts` with empty lifecycle methods and registers it as an asset.
- A script is found by its simple class name, so two classes with the same name anywhere in the folder are
  a compile error. Put each class in a file and give it a unique name.
- The class must be `public`, not `abstract`, and derive from `ScriptBase`.
- New Script writes into the editor's own `scripts/UserScripts`. That is the server's folder when the editor
  started its own server (the default). With `--host` to a separate server, place the file in that server's
  scripts folder instead.
- A new script is only compiled while the scene is running. After saving one, press Play, wait for
  "Reload successful." in the Console, then press Stop. Its fields now appear in the Inspector, and the next
  Play runs it from the start. On that first run the class logs "could not be instantiated" until the reload.
- A new script you want to keep belongs in `source/libs/scripting/UserScripts` as well. A build copies that
  folder over `bin`, which overwrites a file of the same name there.

## The lifecycle

Override any of these on your class. All are `public override`.

| Method | When it runs |
|--------|--------------|
| `start()` | Once, when the scene starts running |
| `fixedUpdate(float dt)` | Every fixed simulation tick. `dt` is the tick length in seconds |
| `variableUpdate()` | Every tick, before `fixedUpdate`. Input is read here |
| `stop()` | When the scene stops |
| `onCollisionEnter(string otherUuid)` or `(Collision collision)` | The tick a contact begins |
| `onCollisionStay(string otherUuid)` or `(Collision collision)` | Every tick a contact continues |
| `onCollisionExit(string otherUuid)` | The tick a contact ends |
| `onTriggerEnter`, `onTriggerStay`, `onTriggerExit(string otherUuid)` | The same for a contact with a trigger |
| `onAnimationFinished(string clipName)` | A clip that does not loop reached its end on this object's Animator |

`otherUuid` is the unique identifier of the other object. Scripts run only while the scene is Running.

### Collisions and triggers

A collider marked as a trigger does not push anything. A contact with one raises the trigger events, on both objects.
Unless you override them they call the `onCollision*(string)` methods, so a script that only has those hears about
both kinds. Switching a collider between trigger and solid while something is touching it gives an exit, then an enter,
also to a script with only the `onCollision*(string)` methods.

Override the `Collision` form of enter or stay to learn where and how hard. It is called for solid contacts only, so
override one form, not both. `collision.point` is where the surfaces touch and `points` all the places, in world units.
`normal` points away from the other object. `relativeSpeed` is how fast the two closed, in meters per second, and
`impulse` is what the contact gave this object, in newton-seconds. On an enter both cover the whole hit, and the
bodies have already been stopped or have bounced; on a stay they are this tick's (divide the impulse by `dt` for
newtons). A light body under a heavier one takes only a share of the impulse, so its velocity changes by less. An
object at rest reads a speed of about 0.2 on its stays while awake, which is what gravity adds each tick, and 0 once
it falls asleep. `hasContact` is false when nothing was measured. For damage from a hit:

```csharp
public override void onCollisionEnter(Collision collision)
{
    if (collision.relativeSpeed > 8.0f)
    {
        Log.info($"Hit at {collision.point} for {(collision.relativeSpeed - 8.0f) * 10.0f:0} damage.");
    }
}
```

## What a script can use

Every `ScriptBase` has these members:

- `transform`: position, rotation and scale, each in two spaces, and `move(x, y, z)`. See
  [World and local values](#world-and-local-values).
- `rigidBody`: `getVelocity()`, `setVelocity(...)`, `applyForce(force, position, ForceMode)`, `isFalling()`,
  `getWorldCenterOfMass()` (a force applied there does not turn the body), `setKinematic(bool)`
  and more. Velocities are in meters per second, and the `ForceMode`s say their units: `Force` is newtons,
  `Acceleration` is meters per second squared, `Impulse` is newton-seconds and `VelocityChange` is meters per
  second. A meter is 5 world units. A script written for the older per-tick velocity API (including a project-local
  copy of `PlayerScript.cs`) must drop its manual `dt` and give velocities in meters per second; field values tuned
  in world units per second divide by 5.
- `input`: this script's own player's keys and mouse, resolved through a Player Controller on the same
  object. Keys are the letters (`Key.W`), `DIGIT0` to `DIGIT9`, `SPACE`, `ESCAPE`, `ENTER`, `TAB`, `BACKSPACE`,
  the arrows (`UP`, `DOWN`, `LEFT`, `RIGHT`), `LEFTSHIFT`, `LEFTCONTROL` and `LEFTALT` with their `RIGHT`
  versions, `F1`, `F4` to `F9` and `F12`. F2, F3, F10 and F11 belong to the engine's apps. `input.viewSize()` is
  the size of the player's view in pixels, or zero before it is known. In the editor, a key used in a Ctrl or Alt
  keybind such as Ctrl+S does not reach the game, but the Ctrl or Alt key itself does.
  `setCursorLocked(true)` hides that player's cursor so `mouseDelta()` turns without end. Escape, lost focus
  and open menus free it, and no mouse movement arrives while it is free. The wish belongs to the object that asked:
  it lasts until that object sets it back, is destroyed, or the scene stops, even if the script is removed.
- `camera`: this object's Camera component.
- `EntityId`: the object's uuid, a string.

Vectors are `System.Numerics.Vector3`.

### World and local values

A world value is where the object is in the scene. A local value is the object's own, measured from its parent.
For an object without a parent the two are the same.

- `getWorldPosition()`, `getWorldRotation()`, `getWorldScale()` and `setWorldPosition`, `setWorldRotation`,
  `setWorldScale` work in world values. `getPosition()`, `getRotation()` and `getScale()` are short names for the
  world getters.
- `getLocalPosition()`, `getLocalRotation()`, `getLocalScale()` and `setLocalPosition`, `setLocalRotation`,
  `setLocalScale` work in local values. `move(x, y, z)` adds to the local position.

Each setter takes three numbers or a `Vector3`. Rotations are Euler angles in degrees. Read and write in the same
space: writing back what you just read then changes nothing. A world scale is the parents' scales multiplied
with the object's own, axis by axis. Where a parent's scale is zero on an axis, a world setter leaves that
local value alone.

`setPosition`, `setRotation` and `setScale` still set local values. They are obsolete, and a script that calls
them compiles with a warning in the Console that names the file and line.

### Which way an object faces

`transform.getForward()`, `getRight()` and `getUp()` return unit vectors in world space, and
`getOrientation()` returns the same facing as a `System.Numerics.Quaternion`. Forward is -Z, right is +X and
up is +Y, so an object with no rotation faces -Z. Scale does not change them: a negative scale mirrors how an
object looks, not where it faces. A camera's direction field is separate, so read `camera.getDirection()`
when you mean where the camera looks within its object.

Use these rather than `getWorldRotation()` to find a heading. It returns Euler angles, and several
triples describe the same orientation. On a parented object, or one that physics has turned, a level facing at a
yaw of 135 degrees comes back as (180, 45, 180). The orientation is right, but reading the yaw alone is wrong.

```csharp
Vector3 ahead = transform.getWorldPosition() + transform.getForward() * 10.0f;
```

To reach other objects, use `World`:

- `World.findObjectByName(name)` returns a uuid, or an empty string.
- `World.tryGetTransform(uuid, out transform)` returns false when the object is gone. `tryGetRigidBody`,
  `tryGetCollider` and `tryGetPlayerController` work the same way.
- When you move or read many objects every tick, keep their `Transform` wrappers and call
  `World.getPositions(transforms, positions)`, `World.setWorldPositions(transforms, positions)` or
  `World.setLocalPositions(transforms, positions)`. Each does the whole array in one call and returns how many
  objects it reached. `getPositions` gives world positions. `setWorldPositions` sets them in array order, so list
  a parent before its child. `setPositions` is an obsolete name for `setLocalPositions`. List an object once in a
  batch.
- A `Transform` you kept for an object that is gone does nothing, and logs a warning, until the object is back.
- `World.spawnPrefab(prefabUuid, position)` and `World.destroy(uuid)` change the scene. A destroy removes the
  object and everything parented under it; `World.destroy(uuid, keepChildren: true)` moves the children up a level
  instead. It takes effect at the end of the tick. A spawn returns an empty string while the scene is stopped, for
  example from a constructor before you press Play.
- A spawned prefab's scripts exist as soon as `World.spawnPrefab` returns. Use `World.tryGetScript` on the new
  uuid to set fields and call methods. Their `start()` runs later, on their next tick and before their first
  update, so your values are in place when it does. It has not run yet, so a method you call then cannot rely on
  what `start()` sets up.
- `World.getParent(uuid)`, `World.getChildren(uuid)` and `World.findChild(uuid, name)` read the object tree.
  `World.setParent(uuid, parentUuid)` moves an object under another one (`""` for the scene root) and keeps it where
  it is; pass `false` as a third argument to keep its position relative to the parent instead. It returns false for a
  move that would make a loop, an unknown or destroyed object, or a stopped scene, and stopping the scene undoes it.
  An object with its own rigid body keeps falling and colliding under its new parent. To spawn straight under a
  parent, use `World.spawn` or `World.spawnPrefab` with a position, a rotation and a parent uuid; both are world space.
- `World.spawnEffect(effectUuid, position)` (or with a rotation in degrees as a third argument) plays a particle
  effect once where you say. The object removes itself when the effect has finished, so a looping effect stays until
  you destroy it.
- `World.playSound(clipUuid, position)` (with an optional volume and `AudioGroup`) plays an audio asset once where you
  say. Each player hears it louder the closer they are. No object is made and the sound cannot be stopped. It returns
  false if the uuid is not an audio asset or the scene is stopped. Only players already connected hear it. A play
  server starts its scene before anyone joins, so a sound from a script's `start()` may be heard by nobody. A clip's
  first play may be dropped while it loads; call `World.preloadSound(clipUuid)` ahead of time to avoid that.
- `World.raycast(origin, direction, maxDistance, out hit)` finds the nearest collider along a ray, and
  `World.overlapSphere(center, radius)` lists the objects a sphere touches.
- `World.raycastAll(origin, direction, maxDistance)` lists every collider along a ray, nearest first.
  `World.sphereCast`, `boxCast` and `capsuleCast` sweep a shape along a direction and give the first thing it meets,
  such as `World.sphereCast(center, 0.5f, direction, 10f, out var hit)`. A shape that already overlaps something hits
  at distance 0, with the normal against the direction and the point at the shape's center.
  `World.overlapBox` and `overlapCapsule` list what a box or capsule touches. A box takes half extents, a capsule its
  radius and full height, and rotations are in degrees.
- All of these queries ignore trigger colliders unless you pass `includeTriggers: true`, and take a `layerMask`.
  Inside a script, the plain names (`raycast`, `sphereCast`, `overlapBox` and the rest) also skip your own object.
- A Static Mesh Collider is met by rays and shape casts from the front of its triangles only, and found by overlaps
  from either side.
- `World.tryGetLightRenderer(uuid, out LightRenderer light)` reaches an object's light. The ambient, diffuse and
  specular a script sets are linear factors, not brightness as seen: 0.2 looks about half as bright as 1.
- `World.tryGetPostProcessing(uuid, out PostProcessing post)` reaches an object's Post Processing component, with a
  get and set for each of its settings, such as `post.setExposureEv(-2f)` or `post.setToneMap(ToneMap.AcesFitted)`.
  Numbers are kept inside their ranges. Each tick that changes a value, such as an exposure fade, sends one component
  edit to every player. Stopping the scene restores the saved settings.
- `World.tryGetConstantMotion(uuid, out ConstantMotion motion)` reaches an object's Constant Motion component, to
  start, stop or change it, such as `motion.setSpin(0, 90, 0)` or `motion.setVelocity(Vector3.Zero)`. The object
  carries on from where it is, and its travel starts again from there, so a `BackAndForth` platform changed on
  its way back heads forward again. Stopping the scene restores the saved values.
- `World.tryGetAnimator(uuid, out Animator animator)` reaches an object's Animator. `animator.play("run")` plays a
  clip of the model's skeleton by the name it was imported with, and `stop`, `setSpeed`, `setPhase` and `setLoop`
  change what plays.
  `animator.play("run", 0.2f, animator.getPhase())` keeps the feet in step when changing from a walk. Stopping the
  scene discards what scripts played.

Log with `Log.trace`, `Log.debug`, `Log.info`, `Log.warn` and `Log.error`. The output appears in the
editor's Console with a "[server] " prefix.

Timers are built in. `after(seconds, action)` runs once and `every(seconds, action)` repeats. Both return a
handle with `cancel()`. They count fixed ticks, so they freeze while the scene is paused.

## Exposing fields to the editor

Mark a field with `[ExposeToEditor("Label")]` and it becomes editable in the Inspector. The field can be
private. Supported types are `float`, `int`, `bool`, `string`, `Vector2`, `Vector3` and your own enums, and lists and
small structs of those (see below). Any other type is ignored, a `[Flags]` enum and an enum with no members included.

An enum field draws as a list of its member names, and the name is what is saved. Reordering the members keeps
saved values. If you rename or remove the saved member, the field takes its default and the server logs a warning.

A script also has the exposed fields of its base classes, private ones included. If a base class and a derived
class both expose a field of the same name, only the derived class's field is shown and saved.

Put `[PrefabReference]`, `[ModelReference]`, `[TextureReference]`, `[ParticleEffectReference]`, `[AudioReference]`,
`[PhysicsMaterialReference]` or `[AnimationClipReference]` on a `string` field as well and the Inspector draws a slot
for that kind of asset instead of a text box. Drag a prefab, model, texture, particle effect, sound, physics material
or animation clip from the Assets panel onto it. Right-click the slot and choose Clear to empty it. The field still holds the asset's uuid as text.

Put `[Color]` on a `Vector3` field as well and the Inspector draws a color picker for it instead of three number
boxes. X, Y and Z are red, green and blue, where 1 is full strength. The boxes show 0 to 255.

Put `[ObjectReference]` on a `string` field to pick an object of the scene. The Inspector draws a list of the
objects, and you can also drag one from the Objects panel onto it. The field holds the object's uuid as text, or
`""` for none. When you duplicate or spawn a group of objects, a reference inside the group points at the copy.
This includes objects you select and duplicate together, and references held in a struct or a list. A joint's
connected object follows the same rule.
A prefab saved before you added `[ObjectReference]` to the field does not do this until you save the prefab again.
For example, a door that sinks out of the way while a button is pressed:

```csharp
using System.Numerics;
using ScriptBridge;

public class Button : ScriptBase
{
    public bool isPressed;

    public override void onTriggerEnter(string otherUuid) => isPressed = true;

    public override void onTriggerExit(string otherUuid) => isPressed = false;
}

public class Door : ScriptBase
{
    [ExposeToEditor("Button")]
    [ObjectReference]
    private string m_button = "";

    private Vector3 m_closed;

    public override void start() => m_closed = transform.getLocalPosition();

    public override void fixedUpdate(float dt)
    {
        bool open = World.tryGetScript(m_button, out Button button) && button.isPressed;
        transform.setLocalPosition(open ? m_closed - new Vector3(0.0f, 2.0f, 0.0f) : m_closed);
    }
}
```

### Lists and structs

A `List<T>` or array of the types above draws as a list with Up, Down, Remove and Add buttons. Add copies the last
element. A struct or class marked `[System.Serializable]` draws its public fields as a group, so a list of them can
describe, say, the waves of a spawner:

```csharp
using System.Collections.Generic;
using ScriptBridge;

public class Spawner : ScriptBase
{
    [System.Serializable]
    public struct Wave
    {
        [Range(1, 50)] public int count;
        public float delay;
        [PrefabReference] public string enemy;
    }

    [ExposeToEditor("Waves")]
    private List<Wave> m_waves = new();
}
```

Only public fields of a supported type appear; others are left as they are. A class also needs a parameterless
constructor. Lists cannot hold lists, and a struct cannot hold a list or another struct. A list holds at most 1024
elements. `[Range]`, `[Color]`, the asset attributes and `[ObjectReference]` on a list field apply to its elements.
An edit gives the field a new list, so read `m_waves` when you need it rather than keeping a reference to it.
A list or struct that differs between selected objects shows "(multiple values)" and cannot be edited.

A number, vector or color that has become infinite or NaN shows as text with a Reset button, which sets the bad parts
to 0, or to the nearest end of a `[Range]`.

More attributes describe how the Inspector shows a field:

```csharp
[ExposeToEditor("Speed")]
[Header("Movement")]
[Tooltip("World units per second")]
[Range(0, 20)]
[FormerName("m_velocity")]
private float m_speed = 5.0f;

[ExposeToEditor]
[HideInInspector]
private int m_laps;
```

- `[Range(min, max)]` draws a slider on a `float` or `int` field. It only limits the Inspector: a script or a
  saved file can still hold a value outside it.
- `[Tooltip(text)]` shows the text when you hover over the field. `[Header(text)]` draws a titled line above it.
- `[HideInInspector]` keeps the field out of the Inspector. It is still saved and kept when scripts reload.
- `[FormerName(name)]` is for a renamed field: a value saved under the old name goes to this one. Give the old
  field name, not its label. A field renamed more than once can carry several.

The Inspector widget shows the field's label. In these guides the field name matches its label. Values you
set in the Inspector are saved with the scene and are kept when scripts reload. Other fields reset.

## A worked example

Save this as `BobbingCoin.cs` in `scripts/UserScripts`. It moves its object up and down, and when a player
touches it, logs which player and removes the coin.

```csharp
using System;
using System.Numerics;
using ScriptBridge;

public class BobbingCoin : ScriptBase
{
    [ExposeToEditor("Height")]
    private float Height = 0.5f;

    [ExposeToEditor("Speed")]
    private float Speed = 2.0f;

    private Vector3 m_home;
    private float m_time;
    private bool m_collected;

    public override void start()
    {
        m_home = transform.getLocalPosition();
        m_time = 0.0f;
        m_collected = false;
        Log.info("Coin ready.");
    }

    public override void fixedUpdate(float dt)
    {
        m_time += dt;
        float offset = MathF.Sin(m_time * Speed) * Height;
        transform.setLocalPosition(new Vector3(m_home.X, m_home.Y + offset, m_home.Z));
    }

    public override void onCollisionEnter(string otherUuid)
    {
        if (m_collected || !World.tryGetPlayerController(otherUuid, out PlayerController player))
        {
            return;
        }

        m_collected = true;
        Log.info($"Player {player.getPlayerSlot()} touched the coin.");
        World.destroy(EntityId);
    }
}
```

To try it:

1. Add a Box Collider to the coin object and tick Is Trigger, so players pass through it. Give the
   coin no Rigid Body, because physics would fight the script for its position.
2. Make sure the player object has a collider (any kind), a Rigid Body and a Player Controller. Contact
   events are produced when both objects have colliders and at least one has a Rigid Body.
3. Drag `BobbingCoin` from the Assets panel onto the coin's Inspector. Once the script has been compiled
   (see Where scripts live), Height and Speed appear under its Scripts section.
4. Press Play and walk the player into the coin. Watch the Console for "Player 0 touched the coin."

## Hot reload

While the scene is Running, the server checks the script folder about twice a second. When any file changes
it recompiles everything. Live field values are saved first. A successful reload calls `stop()` on every
live script and then `start()` on fresh instances. Only `[ExposeToEditor]` fields keep their values.
Other fields reset. `BobbingCoin` re-centers on wherever it is at the moment of a reload.
In the Console you see "Change detected - reloading scripts..." then "Reload successful."

Nothing is checked while the scene is Stopped or Paused, so edit a script, press Play, and it compiles.

## When the code does not compile

The Console shows "Compilation failed:" followed by each error with its file and line, then "The previous
scripts keep running." They run unchanged. The server does not retry the same broken files, and tries
again the next time a file changes. A script whose class cannot be created logs one warning and is left
unattached, with its saved field values kept.

If a running script throws an exception, the server logs it with a stack trace naming the file and line, and stops
calling that script. Other scripts keep running. Fix the code and save it, and the next reload gives it a fresh
start.

The editor marks a stopped script with a red line in the Inspector (or the Scripts panel for a scene script) and
lists it under Project Errors, with the method and the first line of the message. At most 64 are marked at once, and
Project Errors says how many more there are. A player's window shows a small line naming the script, or counting them
when several stopped, without the message. The mark goes away when you stop the scene, remove the script or save a fix.

### Keeping a script running after an error

Put `[ContinueAfterException]` on a script class to keep it running instead. Its subclasses get the same behavior.

```csharp
[ContinueAfterException]
public class Spawner : ScriptBase
{
}
```

Only the call that threw is dropped. Whatever it changed before the exception stays changed.

- A `start()` that throws is not run again. The script keeps receiving updates, so anything `start()` had not set up
  yet is still missing.
- A repeating timer whose callback throws keeps repeating. A one-shot timer is not run again. The other timers and
  `fixedUpdate` still run on that tick.
- A constructor that throws still leaves the script unattached.

The first exception from each method is logged at once, with its stack trace. After that the same method of the same
script instance logs at most once every 5 seconds, and says how many exceptions were dropped since the last line.
All of an instance's event handlers count as one method.

Scripts are compiled optimized, so a small helper method can be missing from a stack trace. To step
through one in a debugger, turn on Debug scripts under Window, Settings, Scripts, and restart the editor.
A server started by hand takes `--debug-scripts` instead.

## Next

Scripts can also belong to a whole scene and talk to each other with events. See
[Scene scripts and events](scene-scripts-and-events.md).
