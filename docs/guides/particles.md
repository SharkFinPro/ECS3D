# Particles

This guide covers particle effects: fire, smoke, sparks and bursts you build as an asset, put on an object and
play. It assumes the editor is running (see [Editor basics](editor-basics.md)).

To see some first, start the editor with the built-in project (choose Explore the engine in the launcher, or run
`ECS3DEditor` with no `--project`). The project's assets hold 19 sample effects you can select and edit. Every
built-in scene plays an effect only where something in the scene calls for it, so you meet them as you explore:
stardust around the Welcome Earth, twinkles on the floating lights, torches at the Terrain Showcase tunnel and a
campfire in the Terrain Basin cave. Ramps, Tower Collapse, Falling Balls and the Terrain Basin arena kick up dust
where bodies land and slide.

The Particles scene is a gallery with every effect in one view, laid out in rows from the camera. Its first row
holds the original four:

- Fire: a Campfire with flames and embers, lit by an orange point light. The Terrain Basin has one at its north
  cave.
- Smoke: a Chimney that puffs gray smoke upward.
- Sparks: a Spark Fountain that throws bright sparks that fall back under gravity.
- Debris: a one-shot burst. The Blast Pad object runs the Explosion starter script every 3 seconds and spawns
  Debris where it fires, so the blocks and spheres around it are thrown while the debris plays.

The other fifteen use the particle textures or plain soft sprites:

| Effect | Look | Texture | Where it plays |
|--------|------|---------|----------------|
| Torch | flame with a glint of sparks | flame flipbook (4 x 4), spark | the two torches flanking the Terrain Showcase tunnel, Particles |
| Billowing Smoke | slow turning smoke | smoke flipbook (4 x 4) | the Terrain Basin cave campfire, Particles |
| Magic Twinkles | gold, cyan and pink sparkles | twinkle flipbook (2 x 2, 8 frames per second) | the two floating lights in Lights and Players, Particles |
| Stardust | a shell of sparkles around a large object | twinkle flipbook | around the Earth in Welcome, over the floating island in Terrain Showcase (found by exploring), Particles |
| Falling Leaves | autumn leaves drifting down | leaf | Particles |
| Snowfall | snow from a wide box overhead | snowflake | Particles |
| Bubbles | bubbles rising and wobbling | bubble | Particles |
| Blast | a one-shot ring, fireball and sparks | ring, glow, spark | the Shockwave Pad in Particles |
| Fireflies | blinking green and yellow glows | glow | inside the Terrain Showcase tunnel, Particles |
| Fountain | a water jet with spray | none | Particles |
| Rain | fast thin streaks from a wide box | none | Particles |
| Confetti | five colors burst up and flutter down | none | Particles |
| Portal Swirl | purple and cyan sparks in local space | none | the middle spinner ring in Welcome, which it turns with, and the Portal Swirl object in Particles |
| Dust Puffs | brown puffs | none | Particles |
| Kicked Dust | a one-shot cloud of tan dust | none | the ContactEffect starter script plays it where bodies land and slide on the floors and ramps of Ramps, Tower Collapse and Falling Balls, the Terrain Basin arena tile and the Particles scene's Dust Slide and Ground (so bodies thrown by the blast pads kick up dust too) |

They use both blend modes: everything is Alpha except the small glints in Torch, Magic Twinkles and Stardust.
Additive only shows its color over darker backgrounds, and a scene here is a bright day, so the glints are saturated
and dim to stay colored. The sprite textures are white with their shape in the
alpha channel, so a layer's color gradient tints them.

Those assets exist only in memory until you use Save As, which writes them into your project.

## What an effect is

A particle effect is an asset made of layers. A layer is one stream of particles with its own emission, shape,
lifetime, motion, color and look, so fire is one layer for the flames and another for the embers. An effect holds
up to 8 layers. The asset says what the particles do. An object with a Particle Emitter component says where and
when the effect plays.

## Create and edit an effect

- Open the Assets panel and press the `+` button, or right-click in the panel, and choose New Particle Effect.
  Name it, and it is added to the project with one layer.
- Select the effect in the Assets panel. The Inspector lists its layers. Add, Remove, Up and Down manage the list
  and the Name field renames the selected layer.
- The selected layer's settings sit in sections:
  - Emission: Max Particles, Duration, Looping, Prewarm, Rate (particles per second) and Bursts (a Time and a Count
    each, with Add Burst and Remove Burst).
  - Shape: Point, Sphere, Cone or Box, with Radius, Angle (the cone's half angle), Box Extents, Emit From Surface and
    Random Direction.
  - Particles: ranges for Lifetime, Speed, Size, Rotation and Spin. Each particle picks a value between the two ends.
  - Over Life: a color gradient and Size and Speed curves across a particle's life. Double-click the strip or
    canvas to add a key, drag a key to move it, right-click a key to remove it, and use the Time and Value or Color
    fields under it for exact numbers.
  - Forces: Gravity (a multiple of the world's gravity, negative lifts), Drag, a constant Force, and
    Noise with Noise Freq.
  - Rendering: an optional Texture (without one the layer draws a soft round sprite), flipbook Flip Columns,
    Flip Rows and Flip FPS, Blend (Alpha or Additive), Facing (Camera, Velocity or Horizontal) and Space
    (World or Local).
- Edits go to the server like any other editor edit, and Ctrl+Z undoes them.

Speed, size and radius are in world units (5 per meter), while Gravity is a multiple of the world's gravity, so
Gravity 1 pulls a particle down like a falling body. Values are clamped to sane limits when an effect loads, so a
number typed past a limit lands on the limit. The
limits are 8 layers, 65,536 particles per layer, 8 bursts per layer and 8 keys per curve or gradient.

## Play an effect on an object

Select an object, choose Add Component and pick Particle Emitter. Its section in the Inspector has:

- Effect: drop an effect asset on the slot, or clear it.
- Play On Start: whether the effect plays when the scene starts.
- Playing: whether it plays right now. It is read-only here, because scripts and Play On Start drive it.
- Speed: a playback rate from 0 to 10.
- Destroy When Finished: removes the object once a non-looping effect has run out.

The effect is emitted from the object's position. A layer's Space setting decides whether particles already in
flight move with the object (Local) or stay where they were emitted (World, the default).

## Preview in the editor

- While the scene is stopped, a selected emitter plays in the viewport so you can tune it. A one-shot restarts a
  second after it finishes. With Preview effects on (the default), every emitter that has a looping effect plays
  too. Turn it off in Settings, Viewport, or in the scene toolbar's `...` popup.
- A small overlay at the bottom left of the viewport follows the selected emitter. It has Play or Pause, Restart,
  a Speed slider and a readout of the elapsed seconds and how many particles are alive. These controls are
  local to your editor and are never sent to the server.
- Window, Particle Preview opens a view that shows one effect alone at the origin, with the same controls. It
  shows the selected effect asset, or else the selected emitter's effect. Drag in it to orbit and scroll to zoom.
  The scene's objects, lights and ground grid do not show in it.
- Press play and emitters follow their Playing state. Pausing the scene freezes the particles, and stopping
  discards runtime changes as it does for everything else.

## Scripting

Reach an emitter from a script with `World.tryGetParticleEmitter(uuid, out ParticleEmitter emitter)`. It has
`play()`, `stop()`, `restart()`, `getPlaying()`, `getSpeed()`, `setSpeed(float)`, `getEffectUUID()` and
`setEffect(string)`, which returns false and changes nothing when the uuid is not a particle effect. To draw an
effect for some players only, see [Hiding drawings from players](editor-basics.md#hiding-drawings-from-players).

To play an effect where there is no emitter, call `World.spawnEffect(effectUuid, position)`, with an optional
rotation in degrees as a third argument. It creates an object that plays the effect and returns its uuid, or an
empty string when the uuid is not an effect or the scene is stopped. The server removes the object when a
non-looping effect finishes, so spawn one-shot effects like Debris and destroy the object yourself for a looping one.

Put `[ParticleEffectReference]` beside `[ExposeToEditor]` on a string field and the Inspector offers an effect
slot for it. This script plays a one-shot effect where its object is hit, as ColorOnHit reacts to a hit:

```csharp
using ScriptBridge;

public class SparkOnHit : ScriptBase
{
    [ExposeToEditor("Effect")]
    [ParticleEffectReference]
    private string m_effect = "";

    public override void onCollisionEnter(Collision collision)
    {
        if (m_effect.Length > 0 && collision.hasContact)
        {
            World.spawnEffect(m_effect, collision.point);
        }
    }
}
```

The Explosion and ContactEffect starter scripts have the same Effect field; see [Starter scripts](starter-scripts.md).

## In multiplayer

The server never simulates particles. It replicates only an emitter's control state (the effect, Playing, Speed and
restarts), and each client draws its own particles from the effect asset. Particles are not synchronized, so two
players see the same effect start together but not the same individual sparks. See [Multiplayer](multiplayer.md).
