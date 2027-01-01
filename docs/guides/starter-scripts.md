# Starter Scripts

ECS3D ships 23 ready-made C# scripts in `source/libs/scripting/UserScripts/Starters/`. Drop one on an object
(or add it to a scene) and it does something visible with no edits. Read them as examples, copy them, or use
them as they are.

It assumes you have read [Your first script](your-first-script.md) and
[Scene scripts and events](scene-scripts-and-events.md).

## How to read this page

- **Object script** means the class derives from `ScriptBase` and goes on an object. **Scene script** means it
  derives from `SceneScript` and goes in the Scene Scripts panel.
- The field tables use the exact label the Inspector shows (the text in `[ExposeToEditor("...")]`).
- Speeds and velocities are in meters per second (5 world units per meter), and spins in degrees per second. The
  engine works per tick, and it converts.
- Per-tick logic runs in `fixedUpdate(float dt)`, so behavior is the same on every machine.
- Objects are referred to by name, and prefabs, textures and particle effects by uuid (universally unique identifier) string.
- A script that cannot find a named object logs one warning, does nothing, and looks again about once a second.
- Several scripts move an object's position or rotation directly. On an object that also has a `RigidBody` that is
  not kinematic, most of them log one warning that physics and the script will fight. The notes below say which
  cooperate. A kinematic `RigidBody` suits them all, and carries and pushes other bodies as they move it.

Showcase use lists the planned sample scenes that use each script: the Welcome scene, the Physics Playground
sample, the Coin Rush sample and the built-in project's Particles scene.

## Motion

### Spinner

Object script. Turns its object about an axis. On an object without a `RigidBody` it composes the rotation
itself; on one with a `RigidBody` it sets the angular velocity instead, so physics stays in charge. The axis
is in the world for a root object and in the parent's frame for a child.

| Label | Type | Default |
|-------|------|---------|
| Axis | vector | (0, 1, 0) |
| Degrees Per Second | float | 45 |

Events: none. Showcase use: used by Welcome (the Earth and the Spinner Rings) and Coin Rush (the coin
prefabs).

### Bobber

Object script. Moves its object back and forth along an axis on a sine wave around the position it had at
start. Positions are local, so a child bobs in its parent's frame. Warns on an object with a `RigidBody` that is not kinematic.

| Label | Type | Default |
|-------|------|---------|
| Axis | vector | (0, 1, 0) |
| Amplitude | float | 0.5 |
| Frequency Hz | float | 0.25 |
| Phase Degrees | float | 0 |

Events: none. Showcase use: used by Welcome (the three accent lights) and Coin Rush (the coin prefabs).

### Orbiter

Object script. Circles a fixed point or a named object, following it if it moves, and can turn to face its
direction of travel. Around a named object it orbits in the world, even as a child. Around the fixed Center it
orbits in its parent's frame: Center, Radius and Axis are then local, which for a root object is the world.
While a named center is missing the object holds still. Warns on an object with a `RigidBody` that is not kinematic.

| Label | Type | Default |
|-------|------|---------|
| Center Object | string (object name) | empty |
| Center | vector | (0, 0, 0) |
| Radius | float | 5 |
| Period Seconds | float | 10 |
| Axis | vector | (0, 1, 0) |
| Start Angle | float (degrees) | 0 |
| Face Travel | bool | false |

Center is used when Center Object is empty. A Period Seconds of 0 or less leaves the object at its start
angle. Events: none. Showcase use: used by Welcome (the Moon around the Earth).

### LookAtTarget

Object script. Turns so its forward direction (-Z) faces a named object or a player's body, at a capped turn
rate. Use it on a root object: a child's aim is in its parent's frame. Warns on an object with a `RigidBody` that is not kinematic.

| Label | Type | Default |
|-------|------|---------|
| Target | string (object name) | empty |
| Target Player Slot | int | -1 |
| Turn Speed | float (degrees per second) | 180 |
| Yaw Only | bool | true |

A Target Player Slot of 0 or more targets that player's body and wins over Target. A Turn Speed of 0 snaps
straight to the target. Yaw Only keeps the object level and turns about the vertical axis only.

Events: none. Showcase use: used by Welcome (the Watcher, which tracks the player).

### Follower

Object script. Moves toward a named object or a player's body and stops inside a distance of it. With a
`RigidBody` that is not kinematic it steers the body's velocity the way the player script does, so it collides and
can be pushed; otherwise it steps its position. Use it on a root object: positions are read in the world and moved
in the parent's frame.

| Label | Type | Default |
|-------|------|---------|
| Target | string (object name) | empty |
| Target Player Slot | int | -1 |
| Speed | float (meters per second) | 0.8 |
| Stop Distance | float | 2 |
| Ignore Height | bool | true |

A Target Player Slot of 0 or more wins over Target. Ignore Height measures and moves on the ground plane
only, and on a body leaves the vertical velocity to physics.

Events: none. Showcase use: used by Welcome (Buddy, who trots after the player).

### PingPongMover

The speeds of PingPongMover and the other position movers are positional, in world units per second, unlike the
meters-per-second velocity fields of the body scripts.

Object script. Moves between its start position and start plus an offset (both in the parent's frame),
pausing at each end with a timer, and can carry bodies standing on top of it. With a kinematic `RigidBody`,
physics carries them; without a `RigidBody` of its own the script does. A collider on a child with no body of its
own, moved against a kinematic parent, carries nothing by physics. Warns on an object with a body that is not kinematic.

| Label | Type | Default |
|-------|------|---------|
| Offset | vector | (0, 4, 0) |
| Speed | float (units per second along the offset) | 2 |
| Pause Seconds | float | 1 |
| Ease | bool | true |
| Carry Riders | bool | true |

Ease applies smoothstep to each leg; a leg takes the same time either way. Carry Riders tracks colliders in
contact (collision enter and exit) whose position is above the platform's top and carries the body each
belongs to: the object itself or its nearest ancestor with a `RigidBody`, root or child, once however many of
its colliders touch. A body moves by the distance the platform's own path step takes it in the world every
tick; a moving parent, or the snap back after something else moved the platform, is not added. A body that is
a child of the platform or of another carried body moves with it, and only once. Carrying moves position, not
velocity, so a player can still walk along a moving platform. Turn it off for a platform that should shove
players instead.

Events: none. Showcase use: used by Welcome (the Lift and the Ferry) and Coin Rush (the lifts and pushers).

## Physics and interaction

### BouncePad

Object script. On a collision enter with a body that has a `RigidBody`, sets that body's velocity along a
direction to a fixed speed. It replaces the speed along that direction rather than adding to it, so every
bounce reaches the same height. Objects without a `RigidBody` (static geometry) are ignored. The colliding
object itself must carry the `RigidBody`; a child collider of a compound body is not bounced.

| Label | Type | Default |
|-------|------|---------|
| Strength | float (meters per second) | 2.4 |
| Direction | vector | (0, 1, 0) |
| Cooldown | float (seconds) | 0.2 |

Cooldown is per other body, in fixed time. Events: none. Showcase use: used by Welcome (the Bounce Pad) and
Physics Playground (the bounce pads station, strengths 1.6, 2.8 and 4).

### Spawner

Object script. Every interval it spawns a prefab at its position plus a random point in a horizontal disc.
It keeps at most Max Alive of its spawns and destroys the oldest first when it would exceed that. Objects
that something else destroyed are forgotten. A Max Alive below 1 spawns nothing and warns. Interval and Seed
are read at start; the other fields apply live.

| Label | Type | Default |
|-------|------|---------|
| Prefab | prefab slot (uuid string) | the default project's Sphere prefab |
| Interval | float (seconds) | 1 |
| Max Alive | int | 10 |
| Offset Radius | float | 2 |
| Height Offset | float | 0 |
| Initial Velocity | vector (meters per second) | (0, 0, 0) |
| Spawn On Start | bool | true |
| Seed | int | 0 |

Initial Velocity is applied to a spawn that has a `RigidBody`. A Seed of 0 picks a different sequence each
run; any other value repeats the same offsets. Events: none. Showcase use: used by Welcome (the ball, capsule
and dice spawners), Physics Playground (friction slopes, bounce pads, ramp race and shape rain) and Coin
Rush (coins, big coins and boulders).

### Lifetime

Object script. Destroys its object after a number of seconds of running time; paused time does not count.
Seconds is read at start.

| Label | Type | Default |
|-------|------|---------|
| Seconds | float | 5 |

Events: none. Showcase use: not used by the planned scenes; it is meant for your own spawned prefabs.

### Explosion

Object script. On a fresh press of a key (by any player), or every so often on a timer, finds bodies with a
`RigidBody` within a radius and gives each a velocity change away from the center. The push falls off
linearly to zero at the edge and is tilted upward. The script's own object and trigger colliders are skipped, and it
logs how many bodies it hit.

| Label | Type | Default |
|-------|------|---------|
| Key | string | E |
| Radius | float | 7 |
| Strength | float (meters per second at the center) | 3.6 |
| Upward Bias | float | 0.3 |
| Cooldown | float (seconds) | 1.5 |
| Fire Every | float (seconds) | 0 |
| Effect | particle effect slot (uuid string) | empty |

Key accepts a letter A to Z, a digit 0 to 9, or a script key name such as Space, Escape, Enter, Tab,
Backspace, LeftShift, LeftControl, LeftAlt, Left, Up or F1 (not case sensitive); an unknown name logs one
warning and leaves the key unbound. A Fire Every of 0 turns the timer off. Cooldown applies to both triggers.
Effect names a particle effect asset that plays at the center on each blast;
leave it empty for none. A uuid that is not a particle effect makes the script log one warning, and the server
logs "No particle effect for" that uuid on every blast.

Events: none. Showcase use: used by Physics Playground (the explosion pit) and the built-in project's Particles
scene (the Blast Pad, with the Debris effect).

### ContactEffect

Object script. Goes on a static floor, ramp or terrain (an object with a collider and no `RigidBody`). It plays a
particle effect where a body with a `RigidBody` lands on it, and leaves a trail of the effect behind a body that
slides or rolls along it. A landing is a body touching the object after it has been away from it for Landing After
seconds (the first touch always counts), so bounces and the contact flicker of a resting body raise nothing. While a
body stays in contact and moves faster than Min Trail Speed, one effect plays for every Trail Spacing meters it
travels. The effect appears at the contact point. A contact with a trigger, on either side, has no contact point, so a
ray is cast straight down from the body instead: when the ray hits the host itself, the hit point is used, and when it
hits some other object, or nothing within 20 units, the body's own position is used.

| Label | Type | Default |
|-------|------|---------|
| Effect | particle effect slot (uuid string) | empty |
| Landing After | float (seconds) | 0.3 |
| Trail Spacing | float (meters) | 0.2 |
| Min Trail Speed | float (meters per second) | 0.8 |
| Max Per Second | float | 20 |
| Destroy After | float (seconds) | 3 |

Effect names the particle effect to play; leave it empty to do nothing. A Trail Spacing of 0 or less turns trails
off, and landings still play. A body slower than Min Trail Speed leaves no trail, and the distance it creeps does not
add up. A player raises no effect at all, landing or trail, because a first-person camera sits inside its own
landing puff. Max Per Second caps the effects this script raises over all bodies, so a pile of hundreds of bodies
cannot flood the server with spawns; the cap is per script, so each of the three hosts in Ramps has its own. A
rate below 1 works too (0.5 allows one effect every two seconds), and 0 or less turns the script off. A trail that
finds the cap empty waits and
plays as soon as it refills. Destroy After destroys a spawned effect after that many seconds if it still exists, so
a looping effect cannot pile up; 0 never destroys, and a one-shot effect has finished by then. A uuid that is not a
particle effect makes the script log one warning. A hot reload during play drops the script's pending timers, so
looping effects spawned just before it stay until the scene stops.

Events: none. Showcase use: the built-in project's Ramps, Tower Collapse, Falling Balls and Terrain Basin scenes (the
Kicked Dust effect where bodies land and slide) and the Particles scene's Dust Slide, where a spawner drops blocks
down a ramp, and its Ground, where bodies thrown by the blast pads kick up dust.

### Collectible

Object script. Touching a player publishes a collected event, plays its sound to that player, then the pickup destroys
itself. Give its collider the trigger flag so players pass through it. Objects without a `PlayerController` are
ignored, and it publishes only once. Sound is a slot for an audio asset, heard only by the collector at the pickup's
position (see [Audio](audio.md)); empty plays none.

| Label | Type | Default |
|-------|------|---------|
| Value | int | 1 |
| Event Name | string | collected |
| Sound | audio slot (uuid string) | empty |

Publishes: `collected` (or the name in Event Name) with a `CollectedEvent`. Showcase use: used by Coin Rush
(the coin prefabs).

### LaserPointer

Object script. Each tick casts a ray from its object along a direction, turned by the object's rotation and
ignoring the object itself and any trigger colliders. It moves a marker object, root or child, to the hit
point and hides the marker on a miss. When the hit object changes it logs the new object's name (or
"nothing").

| Label | Type | Default |
|-------|------|---------|
| Direction | vector (local to the object) | (0, 0, -1) |
| Max Distance | float | 50 |
| Marker | string (object name) | empty |
| Log Changes | bool | true |

The marker needs a `ModelRenderer` for hiding to work; with no Marker the script still logs changes. Events:
none. Showcase use: used by Welcome (the Watcher, with a marker on whatever it looks at).

### DragLauncher

Object script for a player's body (the object needs a `PlayerController`). Pressing the left mouse button casts the
ray under that player's cursor, ignoring the player's own object and any trigger colliders. If it hits an object
with a `RigidBody`, that object is grabbed. While the button is held, the pull is where the cursor ray is at the
grab depth (its distance from the camera at the press), relative to the grab point, which follows the object.
Walking or turning while holding does not change the pull by itself. Releasing sets the grabbed body's velocity to
the pull, reversed and multiplied by Strength, so a longer pull is a faster launch, up to Max Speed. A pull shorter
than Min Drag launches nothing. The grab is dropped if the object disappears or the window loses focus. A button
already held when the script starts is not a press.

| Label | Type | Default |
|-------|------|---------|
| Strength | float (meters per second per unit of pull) | 0.8 |
| Max Speed | float (meters per second) | 6 |
| Max Distance | float | 100 |
| Min Drag | float | 0.1 |
| Log Launches | bool | true |

The launch replaces the body's velocity. When played in the editor, a Ctrl+click or gizmo drag on a body is
also forwarded as input and can grab it. Events: none. Showcase use: used by Physics Playground (Player 0).

### PickUp

Object script for a player's body. A key picks up the nearest rigid body in reach, carries it as a child of this
object and drops it on the next press. While carried, the body has no gravity and its collider is a trigger. Both
are restored when it is let go: on the drop, when something else moves it, or when the script is removed or
reloaded or the scene stops. After a script error the body stays carried until a removal, reload or scene stop.
Destroying the carrying object destroys what it carries, unless its children are kept.

It leaves alone other players' bodies, objects with a parent or children (so no compound bodies) and objects with a
hinge or fixed joint. Do not let it pick up a body that others are joined to: it cannot tell.

A floor or wall between this object and the hold point pulls the carried body closer, by a distance judged from the
body's scale. In a tight spot it can end up inside this object, and physics pushes them apart on the drop.

| Label | Type | Default |
|-------|------|---------|
| Pick Up Key | string (key name) | E |
| Reach | float (world units) | 4 |
| Hold Offset | vector (this object's frame) | (0, 0.5, -2) |

Events: none. Showcase use: none.

### ColorOnHit

Object script. Swaps its `ModelRenderer` texture on the first contact and restores the original texture when
the last contact ends. It counts contacts, so overlapping hits do not revert early. It warns if the object has
no `ModelRenderer`. The change replicates to every client.

| Label | Type | Default |
|-------|------|---------|
| Hit Texture | texture slot (uuid string) | the palette_red texture |
| Revert On Exit | bool | true |
| Players Only | bool | false |

Events: none. Showcase use: used by Welcome (the Bounce Pad) and Physics Playground (the bounce pads).

## Game flow

These are all scene scripts. They talk to each other and to object scripts through the events listed in
[Events](#events).

### ScoreKeeper

Scene script. Adds each collected event's value to that player's score. On every change it logs a leaderboard
line such as `Scores: P0 4, P1 2` and publishes a score-changed event. Reaching a positive Target Score once
publishes a match-won event and logs the winner. On round over it logs the round's winner (or a tie) and,
when Reset On Round Over is on, sets every score to zero and publishes each zero. A player who leaves is
dropped without a score-changed event. Other scripts can read a score with `getScore(slot)`.

| Label | Type | Default |
|-------|------|---------|
| Event Name | string | collected |
| Target Score | int | 0 |
| Reset On Round Over | bool | true |

A Target Score of 0 or less means the match has no target. Event Name is read at start.

Subscribes to: the Event Name event (`CollectedEvent`) and `roundOver` (`RoundOverEvent`). Publishes:
`scoreChanged` and `matchWon`. Showcase use: used by Coin Rush.

### PlayerSpawnManager

Scene script. Gives every joining player a body. If a body already holds that player's slot (a placed
player), it adopts it; otherwise it spawns the player prefab at the next spawn point, names it `Player <slot>`
and sets the new body's slot in the same tick so the spawn replicates correctly. A spawned body is destroyed
when its player leaves; an adopted one is left alone. Spawn points are the objects whose names start with the
prefix, sorted by name. A join takes the point with the fewest live players, and each player already on it
lifts the newcomer 3 units. With no spawn points it spawns at the origin and warns once.

Each tick, a body below the Respawn Below Y height is moved back to its home with zero velocity. A spawned
body destroyed by something else is respawned after 2 seconds. A prefab that cannot be spawned logs a warning
and drops that player.

A script reload keeps every player's body. A tick after the script is created again (or added to a running
scene), it takes over the body holding each connected player's slot, or one named `Player <slot>`, and gives a
body to any player without one. A body named `Player <slot>` then counts as spawned, so it is destroyed when its
player leaves, even if you placed it. Each body's home becomes the spawn point nearest to it.

| Label | Type | Default |
|-------|------|---------|
| Player Prefab | prefab slot (uuid string) | the default project's Player prefab |
| Spawn Point Prefix | string | SpawnPoint |
| Spawn Height | float | 1 |
| Respawn Below Y | float | -20 |
| Tint Players | bool | false |

Tint Players sets the body's texture by slot: red, blue, green, orange, repeating from slot 4.

Publishes: `playerSpawned`. Showcase use: used by Welcome, Physics Playground (the hub) and Coin Rush, and by
the First-Person template.

### RoundTimer

Scene script. Counts a round down once a second, logs at 60, 30 and 10 seconds and each of the last five,
and publishes a tick each second. At zero it publishes round over. With Auto Restart on, it waits out the
intermission, starts the next round and publishes round started. A Round Seconds of 0 or less runs no round
and warns. With Start On Load off, call the script's `beginRound()` yourself to start a round.

| Label | Type | Default |
|-------|------|---------|
| Round Seconds | int | 90 |
| Intermission Seconds | float | 5 |
| Auto Restart | bool | true |
| Start On Load | bool | true |

The first round publishes no round-started event, because other scripts may not have started yet.

Publishes: `roundTick`, `roundOver` and `roundStarted`. Showcase use: used by Coin Rush.

### DayNightCycle

Scene script. Moves a named light along an east-west arc (in the X and Y plane unless tilted) around a center,
one full cycle per period. The color blends from night to dusk to day with the light's height, ambient and
diffuse scale with it (so the scene is never fully dark), and a spot or directional light is pointed at the
arc's center (for a directional sun, that is the way its light travels). A directional sun's diffuse follows
its height alone, from a fifth at the horizon to full overhead, and is off below the horizon, so it never
lights the scene from underneath. Day Ambient, Night Ambient and these shares are brightness as a white surface
shows it; the script converts them to the linear factors the light takes. It
warns if the light has no `LightRenderer` (its position and sky still change) or has a `RigidBody` that is not kinematic. On stop it
puts the light's diffuse back.

To see a time of day without playing the scene, tick Preview under DayNightCycle in the editor's Scripts panel and drag
Time (0 is sunrise, 0.25 noon, 0.75 midnight). The viewport shows the light, sky and fog for that time and follows the
script's fields as you edit them. See [the viewport](editor-basics.md#the-viewport) for what a preview does not move.

Add an `Environment` component to the light's object and the sky follows too. It eases from the day colors through dusk
to night, and stays lit for a while after the sun has set. A sun disc follows the light and fades out below the horizon,
then a moon rises on the opposite side as the stars come out. The script replaces the sky set on the component while it
runs and puts it back on stop. Without an `Environment` only the light changes.

Fog set on the same `Environment` thickens and thins with the day: the Day, Dusk and Night Fog Multipliers scale its
density, blending as the sky colors do, and a negative value counts as 0. A density of 0 is no fog, whatever the
multipliers say. If it is 0, or the light has no `Environment`, while a multiplier is not at its default, the script
warns that the light `has no fog to scale`; set a Fog Density on its `Environment`. The fog also takes on the sky's color by itself, since the sky and the sun
light it.

The fog can be edited during play. A density you set is what shows at that moment and is scaled from then on, 0 turns
the fog off, and the other fog settings are used as set. While the multiplier in effect is 0.05 or less, a density you
set is scaled by it at once, so at 0 no fog shows until the time of day changes. Stop restores the authored fog. The script reads the density
when it starts, so after a hot reload during play it scales the density it last set; stop and play the scene again to
go back to the authored one.

| Label | Type | Default |
|-------|------|---------|
| Light | string (object name) | Sun |
| Period Seconds | float | 120 |
| Arc Radius | float | 40 |
| Arc Center | vector | (0, 0, 0) |
| Start Time | float (0 to 1) | 0.3 |
| Arc Tilt Degrees | float | 0 |
| Day Color | color vector | (1, 0.96, 0.88) |
| Dusk Color | color vector | (1, 0.5, 0.2) |
| Night Color | color vector | (0.1, 0.15, 0.4) |
| Day Ambient | float | 0.3 |
| Night Ambient | float | 0.06 |
| Day Sky Zenith | color vector | (0.118, 0.49, 0.784) |
| Day Sky Horizon | color vector | (0.902, 0.949, 1) |
| Dusk Sky Zenith | color vector | (0.16, 0.2, 0.42) |
| Dusk Sky Horizon | color vector | (0.98, 0.52, 0.26) |
| Night Sky Zenith | color vector | (0.012, 0.022, 0.065) |
| Night Sky Horizon | color vector | (0.055, 0.095, 0.19) |
| Star Brightness | float (0 for no stars) | 1 |
| Day Fog Multiplier | float | 1 |
| Dusk Fog Multiplier | float | 1.5 |
| Night Fog Multiplier | float | 1.25 |

Start Time is the point in the day: 0 is sunrise in the east (+X), 0.25 noon, 0.5 sunset in the west and
0.75 midnight. Arc Tilt Degrees tilts the arc plane about the X axis toward +Z, which lets a scene put the sun
behind a camera that looks toward -Z so the faces toward the camera are lit; the timing of day, dusk and night
does not change with it.

Events: none. Showcase use: used by Welcome.

## Sound

These object scripts drive the `AudioSource` on their own object (see [Audio](audio.md)); without one each logs one
warning and does nothing. The source's authored volume is the loudest they play it, and its authored pitch is the
base pitch. They read both when they start, so after a hot reload during play they take the values the script last
set; stop and play again. A volume or pitch is replicated only when it changes.

### MotionSound

Object script. Follows how fast the object moves, so a rolling or motor loop is heard only while it moves. Speed is
the change of world position, so it works for physics bodies and scripted movers alike. Give the source Loop and
Play On Start: silence is volume 0, and the source keeps playing.

| Label | Type | Default |
|-------|------|---------|
| Full Speed | float (meters per second) | 1 |
| Min Speed | float (meters per second) | 0.02 |
| Min Pitch | float | 0.85 |
| Max Pitch | float | 1.15 |
| Smooth Seconds | float | 0.15 |

The source is silent at or below Min Speed and at its authored volume from Full Speed up; a Full Speed at or below
Min Speed switches straight between the two. Min Pitch and Max Pitch multiply the base pitch from standstill to full
speed. A Smooth Seconds of 0 follows the speed immediately.

A speed above 50 meters per second is taken to be a teleport or a respawn and ignored.

Events: none. Showcase use: used by Welcome (the Lift, the Ferry, the cart's chassis and Buddy).

### ImpactSound

Object script. Strikes the source when something hits the object hard enough. The hit is measured by the velocity it
took away or gave, gravity aside: the object's own when it has a `RigidBody`, the other body's on a static object.
Touching a trigger is not a hit. A host that is itself a trigger stops nothing, so there the other body's speed
counts. Objects resting against each other are silent. Turn the source's Play On Start off.

A static host samples the bodies around it every tick, which costs one overlap query per tick for each such host. It
watches to 1 meter beyond its Box Collider, or beyond its scale for any other shape; a body not seen there before it
touches is silent.

| Label | Type | Default |
|-------|------|---------|
| Min Speed | float (meters per second) | 0.3 |
| Full Speed | float (meters per second) | 2.5 |
| Cooldown | float (seconds) | 0.08 |
| Semitones | string (comma-separated numbers) | empty |
| Pitch Variation | float (fraction) | 0.04 |
| Ring Seconds | float | 1.5 |

A hit at Full Speed or faster plays at the authored volume, and softer ones are quieter, down to a fifth of it.
Semitones lists offsets from the base pitch, such as `0, 4, 7`; one is picked at random for each strike, never the
same twice in a row. When it is empty, the pitch varies at random by Pitch Variation either way. After Ring Seconds
without a strike the source is stopped, so that a player who joins late does not hear an old strike; make it cover
the clip at the lowest pitch a strike can use, where it lasts longest. A Ring Seconds of 0 or less never stops it.

Events: none. Showcase use: used by Welcome (the Bounce Pad and the Tower Blocks).

### DayNightSound

Object script. Fades the source with the height of a light such as [DayNightCycle](#daynightcycle)'s sun: birds by
day, or crickets by night with At Night on. Give the source Loop and Play On Start. The light must be a directional
or spot light, since its direction tells the height; with a point light the script warns once and stays silent.

| Label | Type | Default |
|-------|------|---------|
| Light | string (object name) | Sun |
| At Night | bool | false |
| Fade Height | float | 0.15 |

The height is the sine of the sun's elevation. The volume fades smoothly from Fade Height below the horizon to Fade
Height above it; 0 or less switches at the horizon. The source is silent until the light is found.

Events: none. Showcase use: used by Welcome (Birds East, Birds West, Crickets and Crickets Far).

## Events

The names and payloads live in `StarterEvents.cs`, so every script agrees on one shape. Subscribe with the
typed overload, for example `subscribe<CollectedEvent>(StarterEvents.Collected, onCollected)`.

| Event name | Constant | Payload | Published by | Subscribed by |
|------------|----------|---------|--------------|---------------|
| `collected` | `Collected` | `CollectedEvent`: `Slot`, `Value`, `CollectorUuid` | Collectible | ScoreKeeper |
| `scoreChanged` | `ScoreChanged` | `ScoreChangedEvent`: `Slot`, `Score` | ScoreKeeper | none of the starters |
| `matchWon` | `MatchWon` | `MatchWonEvent`: `Slot`, `Score` | ScoreKeeper | none of the starters |
| `roundTick` | `RoundTick` | `RoundTickEvent`: `SecondsLeft` | RoundTimer | none of the starters |
| `roundOver` | `RoundOver` | `RoundOverEvent`: `Round` | RoundTimer | ScoreKeeper |
| `roundStarted` | `RoundStarted` | `RoundStartedEvent`: `Round` | RoundTimer | none of the starters |
| `playerSpawned` | `PlayerSpawned` | `PlayerSpawnedEvent`: `Slot`, `Uuid` | PlayerSpawnManager | none of the starters |

Collectible and ScoreKeeper let you change the `collected` name through their Event Name fields; both must
match. The Coin Rush sample adds a score pillar script of its own that listens for `scoreChanged`.

## Helpers

Two files hold shared code and are not scripts you attach.

- `StarterEvents.cs`: the event names and payload classes above.
- `StarterUtils.cs`: named-object lookup that retries at most once a second and warns once, a player-body
  lookup by slot, key-name parsing, and the Euler and quaternion conversions that match the engine's rotation
  convention.
