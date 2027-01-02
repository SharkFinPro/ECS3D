# Project file reference

The fields of `project.ecs3d`, for writing or editing one by hand or with a tool.

## Units

- Positions, sizes and distances are in world units. 5 world units are 1 meter.
- Angles are in degrees. A rotation `[x, y, z]` turns about x, then y, then z.
- Colors are `[red, green, blue]` from 0 to 1. Sky colors may go higher.
- A uuid is a string such as `"9c7f0e83-4d16-4b52-a09e-27f5b3d81c6a"`. An empty string means none.

## Layout

The file is `{ "formatVersion": 1, "currentSceneUUID": "...", "assets": { ... } }`. `assets` holds these
lists:

| List | Fields of each entry |
|------|----------------------|
| `scenes` | `uuid`, `name`, `objects`, `scripts` (scene scripts) |
| `models`, `textures`, `audio` | `uuid`, `filePath` (relative to the project folder), `name`, `displayName`; a model also `skeleton` (the uuid of a `skeletons` entry; left out to use the one derived from the model) |
| `terrains` | `uuid`, `filePath` (always `terrain/<uuid>`), `displayName` |
| `scripts` | `uuid`, `filePath`, `className`, `displayName` |
| `prefabs` | `uuid`, `name`, `body` (an object in the shape described below), `displayName` |
| `particleEffects` | `uuid`, `name`, `body` (see [Particles](particles.md)), `displayName` |
| `physicsMaterials` | `uuid`, `name`, `body` (`{ "friction", "bounciness" }`: friction 0 to 1000, bounciness 0 to 1), `displayName` |
| `skeletons` | `uuid` (derived from the model), `name` (`<model uuid>/skeleton`), `body` (the model's uuid and its bones), `displayName` |
| `animationClips` | `uuid` (derived from the model and clip name), `name` (`<skeleton uuid>/<clip name>`), `body` (the skeleton's uuid and the samples), `displayName` |
| `ragdolls` | `uuid` (derived from the skeleton's model), `name` (`<model uuid>/ragdoll`), `body` (the skeleton's uuid and its bodies), `displayName` |

The schema of an effect `body` is not listed here. The easiest way to get one is to create the effect in the
editor, save, and copy its `body`.

An object is `{ "uuid", "name", "components", "scripts", "children" }`. All but `children` are required. It
holds one component of each kind and at most one collider. Give every object a `Transform`. Without one it is
neither drawn nor simulated, and its collider is skipped.

A component is `{ "type": "<name>", ... }`. A collider is `{ "type": "Collider", "subType": "<name>", ... }`.
The headings below are those names. A default is the value a new component has in the editor. A file may
have to spell the field out all the same.

## Components

### Transform

Relative to the parent object.

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `position` | 3 numbers | world units | `[0, 0, 0]` | |
| `rotation` | 3 numbers | degrees | `[0, 0, 0]` | |
| `scale` | 3 numbers | factor | `[1, 1, 1]` | The built-in models span -1 to 1, so for them this is a half size. |

### RigidBody

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `velocity` | 3 numbers | world units per tick | `[0, 0, 0]` | Of the center of mass. A tick is 1/50 s. |
| `angularVelocity` | 3 numbers | degrees per second | `[0, 0, 0]` | About the world axes. |
| `mass` | number | kg | `10` | |
| `friction` | number | coefficient | `0.5` | |
| `doGravity` | bool | | `true` | |
| `gravity` | number | m/s^2 along y | `-9.81` | In meters, unlike positions. |
| `linearDamping` | number | per second | `0` | The velocity is scaled by `e^(-linearDamping)` each second. 0 or more. |
| `angularDamping` | number | per second | `0.5` | The same for spin. |
| `lockedMovement` | [bool, bool, bool] | x, y, z | all `false` | World axes physics does not move the body along. |
| `lockedRotation` | [bool, bool, bool] | x, y, z | all `false` | World axes physics does not turn the body about. |
| `centerOfMass` | 3 numbers | object space | `[0, 0, 0]` | Where the weight acts and what the body turns about. Turns and scales with the object, like a collider's `position`. |
| `kinematic` | bool | | `false` | Moved only by its velocities or by writing its transform. Carries and pushes other bodies as if infinitely heavy; `mass`, gravity, damping, locks and `centerOfMass` mean nothing to it. |

### ConstantMotion

Moves the object by time alone while the scene runs, for wheels, fans and platforms. Its pose is not sent each
tick, though a running scene still sends a small empty state delta every tick.
An object with a `RigidBody` is moved only if the body is `kinematic`, and then carries other bodies.

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `spin` | 3 numbers | degrees per second | `[0, 0, 0]` | About the object's own axes: the direction is the axis, the length the speed. |
| `velocity` | 3 numbers | units per second | `[0, 0, 0]` | In the parent's space. |
| `period` | number | seconds | `0` | How long before the velocity's travel repeats. 0 never does. |
| `repeat` | string | | `"restart"` | `restart` jumps back to the start, `backAndForth` returns the same way. |

Scripts can change these fields while the scene runs
([`World.tryGetConstantMotion`](your-first-script.md)). The object carries on from where it is and its travel
starts again from there.

A script can still move the object: its travel starts again from wherever the script put it, and a rotation or
scale the script sets leaves the travel alone. Changing any Transform field in
the editor while the scene runs sends all of them, so the travel starts again from the position the editor held.

### ModelRenderer

Nothing is drawn unless `shouldRender` is true and `modelUUID`, `textureUUID` and `specularMapUUID` are all
set.

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `shouldRender` | bool | | `false` | |
| `modelUUID` | uuid | | none | A `models` entry. |
| `textureUUID` | uuid | | none | A `textures` entry. |
| `specularMapUUID` | uuid | | none | A `textures` entry. |
| `reflectivity` | number | 0 to 1 | `0` | Ray tracing only. |
| `refractivity` | number | 0 to 1 | `0` | Ray tracing only. |
| `indexOfRefraction` | number | 1 to 3 | `1` | Ray tracing only. |
| `twoSided` | bool | | `false` | Draws both faces, for single sheets such as leaves or flags. |
| `alphaCutoff` | number | 0 to 1 | `0` | Cuts out texels with less alpha. `0` is off. |
| `textureOffset` | 2 numbers | texture repeats | `[0, 0]` | Added after the scale. |
| `textureScale` | 2 numbers | factor | `[1, 1]` | Above 1 repeats the image. |
| `textureScrollSpeed` | 2 numbers | repeats per second | `[0, 0]` | Each view scrolls by its own clock. |
| `hiddenFromOwnCamera` | bool | | `false` | See [Hiding drawings from players](editor-basics.md#hiding-drawings-from-players). |
| `visibleToPlayers` | whole number | 64-bit mask | `18446744073709551615` | Bit n shows it to player slot n. |

### LightRenderer

The light is at the object's position.

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `lightType` | string | | `"point"` | `point`, `spot` or `directional`. |
| `color` | 3 numbers | color | `[1, 1, 1]` | |
| `direction` | 3 numbers | world direction | `[0, -1, 0]` | Spot and directional. The object's rotation does not turn it. |
| `ambient` | number | linear factor | `0` | Fills every surface in range, whichever way it faces. Small values show a lot. |
| `diffuse` | number | linear factor | `1` | Light on surfaces that face it. |
| `specular` | number | linear factor | `0.75` | Highlights. |
| `coneAngle` | number | degrees, half angle | `30` | Spot only, 1 to 89. |
| `range` | number | world units | `10` | 0 is unbounded with no falloff, which a file without it gets. Above 0 and below 0.5 becomes 0.5. |
| `shadowDistance` | number | world units | `100` | Directional only, 1 to 1000. |
| `castsShadows` | bool | | `true` | |
| `shadowSoftness` | number | shadow map texels | `1` | 0 to 64. |

### Camera

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `direction` | 3 numbers | local direction | `[0, 0, -1]` | Turned by the object's rotation. |
| `fov` | number | degrees, vertical | `45` | 1 to 179. |
| `nearPlane` | number | world units | `0.1` | |
| `farPlane` | number | world units | `1000` | Beyond `nearPlane`. |
| `active` | bool | | `true` | |

### Every collider

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `isTrigger` | bool | | `false` | A terrain or static mesh cannot be one. |
| `layer` | whole number | 0 to 31 | `0` | |
| `mask` | whole number | bit per layer | `4294967295` | Two colliders meet when each mask has the other's layer. |
| `renderCollider` | bool | | `false` | Draws the outline. |

A collider's `position` is an offset in the object's local space: the object's scale and rotation apply to it.

A `rotation` on a `Box`, `Capsule`, `Cylinder`, `ConvexMesh` or `StaticMesh` is added to the object's per axis. Under a
parent it is composed with the object's orientation instead.

### Box

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `position` | 3 numbers | local units | `[0, 0, 0]` | |
| `rotation` | 3 numbers | degrees | `[0, 0, 0]` | |
| `scale` | 3 numbers | half sizes | `[1, 1, 1]` | Multiplied by the object's scale. `[1, 1, 1]` is a box 2 units wide. |
| `bounciness` | number | 0 to 1 | `0` | Share of the approach speed a contact keeps. A pair takes the larger. |
| `material` | uuid | | none | A `physicsMaterials` entry. It replaces `bounciness` and the body's `friction` at this collider's contacts. |

### Sphere

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `position` | 3 numbers | local units | `[0, 0, 0]` | |
| `radius` | number | world units | `1` | Multiplied by the object's largest scale. |
| `bounciness` | number | 0 to 1 | `0` | Share of the approach speed a contact keeps. A pair takes the larger. |
| `material` | uuid | | none | A `physicsMaterials` entry. It replaces `bounciness` and the body's `friction` at this collider's contacts. |

### Capsule

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `position` | 3 numbers | local units | `[0, 0, 0]` | |
| `rotation` | 3 numbers | degrees | `[0, 0, 0]` | The capsule stands along y. |
| `radius` | number | world units | `0.5` | Multiplied by the larger of the x and z scales. |
| `height` | number | world units | `2` | Full height with both caps, multiplied by the y scale. |
| `bounciness` | number | 0 to 1 | `0` | Share of the approach speed a contact keeps. A pair takes the larger. |
| `material` | uuid | | none | A `physicsMaterials` entry. It replaces `bounciness` and the body's `friction` at this collider's contacts. |

### Cylinder

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `position` | 3 numbers | local units | `[0, 0, 0]` | |
| `rotation` | 3 numbers | degrees | `[0, 0, 0]` | The cylinder stands along y. |
| `radius` | number | world units | `0.5` | Multiplied by the larger of the x and z scales. |
| `height` | number | world units | `1` | Full height, multiplied by the y scale. |
| `bounciness` | number | 0 to 1 | `0` | Share of the approach speed a contact keeps. A pair takes the larger. |
| `material` | uuid | | none | A `physicsMaterials` entry. It replaces `bounciness` and the body's `friction` at this collider's contacts. |

### ConvexMesh

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `position` | 3 numbers | local units | `[0, 0, 0]` | |
| `rotation` | 3 numbers | degrees | `[0, 0, 0]` | |
| `scale` | 3 numbers | factor | `[1, 1, 1]` | Applied to the vertices, then the object's scale. |
| `vertices` | numbers | local units | a cube from -1 to 1 | x, y, z of each vertex in turn. 4 to 256 vertices. |
| `indices` | whole numbers | | the cube's | Three per triangle, at most 1524. The hull must be closed and convex. |
| `sourceModel` | uuid | | none | The model the hull was built from. |
| `bounciness` | number | 0 to 1 | `0` | Share of the approach speed a contact keeps. A pair takes the larger. |
| `material` | uuid | | none | A `physicsMaterials` entry. It replaces `bounciness` and the body's `friction` at this collider's contacts. |

Triangles are counter-clockwise seen from outside, which is not checked on load. A mesh outside the vertex or
index limits makes the project fail to load.

### StaticMesh

The triangles of a model, for objects that never move: a rigid body on the same object is ignored. Bodies
collide with the front of each triangle. Raycasts and shape casts meet the front of its triangles; overlaps find it
from either side.

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `position` | 3 numbers | local units | `[0, 0, 0]` | |
| `rotation` | 3 numbers | degrees | `[0, 0, 0]` | |
| `scale` | 3 numbers | factor | `[1, 1, 1]` | Applied to the mesh, then the object's scale. |
| `vertexCount` | whole number | | `0` | At most 200000. |
| `triangleCount` | whole number | | `0` | At most 200000. |
| `mesh` | string | | `""` | Base64 of little-endian data: x, y, z of each vertex as 32-bit floats, then three 32-bit unsigned vertex indices per triangle. |
| `sourceModel` | uuid | | none | The model the mesh was built from. |
| `bounciness` | number | 0 to 1 | `0` | Share of the approach speed a contact keeps. A pair takes the larger. |
| `material` | uuid | | none | A `physicsMaterials` entry. It replaces `bounciness` and the body's `friction` at this collider's contacts. |

A triangle's front is the side it is counter-clockwise from. With `vertexCount` 0, `triangleCount` 0 and an empty
`mesh` there is no mesh. A mesh that does not match its counts, names a vertex it does not have or holds a
non-finite number makes the project fail to load.

### Terrain

A terrain takes the object's position and rotation and ignores its scale.

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `terrainUUID` | uuid | | none | A `terrains` entry. |
| `collisionEnabled` | bool | | `true` | |
| `castShadows` | bool | | `true` | |
| `openSides` | whole number | bit per side | `0` | 0 to 15: -x is 1, +x is 2, -z is 4, +z is 8. |

### Script

Goes in an object's `scripts` list, or a scene's.

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `className` | string | | | The C# class. |
| `fields` | array | | `[]` | `{ "name", "type", "value" }`, where `type` is `float`, `int`, `bool`, `string`, `vector2`, `vector3`, `enum`, `struct` or `list`. A `vector2` value is `[x, y]` and an `enum` value is the member's name. A `struct` has `fields`, an array of `{ "name", "type" }`, and its value is an object of those members. A `list` has `element`, a `{ "type" }` (with `fields` for a struct), and its value is an array of at most 1024. |

### PlayerController

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `playerSlot` | whole number | | `0` | The player whose input the object's scripts read. |

### HingeJoint

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `connectedObject` | uuid | | none | None hinges to a fixed point in the world. |
| `anchor` | 3 numbers | local units | `[0, 0, 0]` | Follows the object's position, rotation and scale. |
| `axis` | 3 numbers | local direction | `[1, 0, 0]` | Turned by the rotation, stored normalized. |
| `collideConnected` | bool | | `false` | |
| `bearingDamping` | number | per second | `0` | |
| `limitsEnabled` | bool | | `false` | |
| `lowerLimit` | number | degrees | `-45` | -180 to 180, from the starting pose. |
| `upperLimit` | number | degrees | `45` | -180 to 180. |

### FixedJoint

There is no solver for it yet, so it has no effect.

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `connectedObject` | uuid | | none | |
| `collideConnected` | bool | | `false` | |

### ParticleEmitter

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `effect` | uuid | | none | A `particleEffects` entry. |
| `playOnStart` | bool | | `true` | |
| `speed` | number | factor | `1` | Playback rate, 0 to 10. |
| `destroyWhenFinished` | bool | | `false` | |
| `restartSequence` | whole number | | `0` | A counter the engine raises to restart. Leave it 0. |
| `hiddenFromOwnCamera` | bool | | `false` | See [Hiding drawings from players](editor-basics.md#hiding-drawings-from-players). |
| `visibleToPlayers` | whole number | 64-bit mask | `18446744073709551615` | Bit n shows it to player slot n. |

### Animator

Plays a clip on the object's model, which needs a skeleton, while the scene runs.

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `clip` | uuid | | none | An `animationClips` entry. |
| `playOnStart` | bool | | `true` | |
| `speed` | number | factor | `1` | -10 to 10. Negative plays backward. |
| `loop` | bool | | `true` | |
| `layers` | array | | `[]` | At most 3 layers over the clip above. Not played yet. |

A layer has `maskBone` (a bone name: that bone and those below it; default `""`, every bone), `weight` (0 to 1,
default `1`) and `syncToBase` (bool, default `false`: follow the phase and loop of the clip above).

### AudioSource

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `clip` | uuid | | none | An `audio` entry. |
| `group` | string | | `"effects"` | `music`, `effects`, `voice` or `ambience`. |
| `loop` | bool | | `false` | |
| `volume` | number | 0 to 1 | `1` | |
| `pitch` | number | factor | `1` | 0.1 to 4. |
| `spatial` | bool | | `true` | Positioned at the object. |
| `minDistance` | number | world units | `5` | Full volume within it. 0.05 to 50000. |
| `maxDistance` | number | world units | `250` | At least `minDistance`. 0.05 to 50000. |
| `playOnStart` | bool | | `true` | |
| `restartSequence` | whole number | | `0` | As for `ParticleEmitter`. |

### AudioListener

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `active` | bool | | `true` | |

### PostProcessing

Tone mapping, exposure and bloom a scene sets over the player's own settings.

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `isVolume` | bool | | `false` | `false` applies everywhere. |
| `volumeSize` | 3 numbers | world units at scale 1 | `[10, 10, 10]` | Full edge lengths of the box, along the object's rotated axes, multiplied by its world scale. 0 to 1000000. |
| `blendDistance` | number | world units | `1` | Soft border outside the box, 0 to 1000000. |
| `priority` | integer | | `0` | Higher goes over lower. |
| `toneMap` | string | | `"clamp"` | `"clamp"`, `"reinhard"`, `"acesFitted"` or `"khronosPbrNeutral"`. |
| `autoExposure` | bool | | `false` | |
| `exposureEv` | number | EV | `0` | -10 to 10. Added to the automatic exposure when that is on. |
| `bloom` | bool | | `false` | |
| `bloomIntensity` | number | | `0.05` | 0 to 1. |
| `bloomThreshold` | number | | `1` | 0 to 10. |

### Environment

The sky and fog of a scene, taken from the first object that has one.

| Field | Type | Unit | Default | Notes |
|-------|------|------|---------|-------|
| `zenithColor` | 3 numbers | color | about `[0.12, 0.49, 0.78]` | |
| `horizonColor` | 3 numbers | color | about `[0.9, 0.95, 1]` | |
| `groundColor` | 3 numbers | color | about `[0.12, 0.49, 0.78]` | |
| `horizonFalloff` | number | exponent | `6` | 0.01 to 1000. |
| `discDirection` | 3 numbers | world direction | `[0, 1, 0]` | Toward the sun or moon disc. |
| `discColor` | 3 numbers | color | `[1, 1, 1]` | |
| `discRadius` | number | degrees | `0` | 0 to 90. 0 is no disc. |
| `discGlow` | number | factor | `0` | 0 to 10. |
| `discGlowFalloff` | number | exponent | `200` | 1 to 10000. |
| `starIntensity` | number | factor | `0` | 0 to 1000. 0 is no stars. |
| `starDensity` | number | 0 to 1 | `0.05` | |
| `fogColor` | 3 numbers | color | `[1, 1, 1]` | 0 to 1, unlike the sky colors. |
| `fogDensity` | number | per world unit | `0` | 0 to 10. 0 is no fog. |
| `fogHeightFalloff` | number | per world unit | `0.02` | How fast it thins above the base height. 0 to 10. |
| `fogBaseHeight` | number | world units | `0` | |
| `fogAnisotropy` | number | -0.9 to 0.9 | `0.3` | Positive glows toward the sun. |
| `fogMaxDistance` | number | world units | `1000` | At least 1. |
| `fogAmbient` | number | factor | `1` | Sky light in the fog. 0 to 100. |
