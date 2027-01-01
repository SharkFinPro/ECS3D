# tools/shapes

Generator for the built-in default models and textures in `source/apps/server/defaultAssets/`, and for the rigged
test models in `source/tests/assets/animation/`.
Python 3, standard library only.

```
python tools/shapes/generate.py
```

The output is committed, so building the engine never needs Python. Output is deterministic: running the
generator twice with the same Python and zlib build produces identical bytes. Floating-point math (libm) and zlib
can differ across platforms, so a regeneration elsewhere may change the bytes without changing the images.
Re-run it and commit the result whenever a builder changes.

- `glb.py` - one-mesh `.glb` writer (positions, normals, UVs, 16 or 32 bit indices) that refuses a triangle
  wound against its normals. `flat_faces` turns convex polygons into a flat-shaded mesh (one normal per face,
  vertices duplicated per face).
- `primitives.py` - `capsule`, `ramp`, `plane_tile`, `torus`, `missing_cube`.
- `textures.py` - the RGB and RGBA PNG writers, the integer-hash value noise and the grid, checker and solid
  textures.
- `particle_textures.py` - the particle sprites and flipbook sheets (see Particle textures).
- `library.py` - the convex shape library (D4, D8, D12, D20, Hex Prism, Drum, Gem, Boulder): the vertex
  formulas, a brute-force convex hull for small point sets that merges coplanar triangles into polygons, and
  flat-shaded models from them. The Boulder's points come from an explicit 32-bit xorshift with a fixed seed,
  so `DefaultShapes.cpp` reproduces them exactly. The D6 hull uses `cube_1x1x1.glb`.
- `glb_rig.py` - rigged `.glb` writer: a bone hierarchy, meshes on bones, linear clips and one skinned mesh. It
  refuses parents listed after children, non-unit or sign-flipping quaternions, unordered key times and weights that
  do not sum to 1.
- `mannequin.py` - the rigged character and its clips (see Rigged test models).
- `generate.py` - the entry point. A new model adds a builder and an entry to `MODELS`.

## Conventions

These apply to the default shapes. The rigged test models differ.

- Every model spans -1 to 1 on its sized axes, so a scale is a half-extent.
- One mesh per file (the editor's Rebuild hull reads the first mesh), triangles only, explicit normals and
  `TEXCOORD_0`, counter-clockwise front faces.
- Hulls in `source/apps/server/DefaultShapes.cpp` are built from the same formulas as the models.

## Rigged test models

One character of 19 bones built from flat-shaded parts, one per bone, written as five files.

| File | Content |
| --- | --- |
| `mannequin.glb` | rigid parts on the bones' nodes; `idle`, `walk`, `run`, `wave` |
| `mannequin_coat.glb` | the parts plus a coat as a second primitive of the hips' mesh; no clips |
| `mannequin_skinned.glb` | the same body as one skinned mesh; `walk` |
| `mannequin_parts.glb` | the rigid parts; no clips, no skin |
| `mannequin_clips.glb` | the bones and `jump`; no meshes |

- Lengths are in meters, glTF's unit: the character is 1.8 tall with its soles at y = 0. The engine has 5 world units
  to the meter, so an object scale of 5 makes it life-size. +Y is up, it faces +Z, and its left is +X.
- The rest pose is an A-pose: the upper arms are rotated 35 degrees outward, so not every rest rotation is identity.
- Clips are keyed at 30 per second. `walk` and `run` start with the left foot touching down. `idle`, `walk` and `run`
  loop; `wave` and `jump` start and end standing.
- In the skinned mesh a neighboring bone never weighs more than 0.45, so splitting the mesh by each vertex's strongest
  bone gives back the rigid parts.
- The generator raises when a clip does not end where it starts, when `walk` or `run` puts an ankle below its rest
  height or does not start on the left foot, or when a vertex's strongest bone is not its part's bone.

## Palette

| Texture | RGB |
| --- | --- |
| `palette_red` | 220, 50, 47 |
| `palette_green` | 60, 180, 75 |
| `palette_blue` | 50, 110, 220 |
| `palette_yellow` | 250, 205, 40 |
| `palette_orange` | 245, 130, 32 |
| `palette_purple` | 140, 70, 200 |
| `checker_orange` | 255, 150, 50 and 200, 90, 15 |
| `checker_blue` | 70, 130, 230 and 30, 70, 170 |
| `missing_texture` | 255, 0, 255 and 0, 0, 0 |
| `grid_checker` | background 214; thin lines 150; heavy lines (every 4 cells) 90 |

`missing_model.glb` and `missing_texture.png` are the renderer's placeholders for a model or texture that is not
on disk. They are never registered in a project, so they are not listed or selectable as project assets.

## Particle textures

White RGBA with the shape in alpha (some carry light gray shading), so a particle layer's color gradient tints them:
the renderer multiplies the sampled texel by the particle color, and alpha and additive blending both weight the
result by the product alpha. PNGs load as linear 8-bit RGBA. Transparent texels are white so mip filtering leaves no
dark fringe.

| Texture | Size | Use |
| --- | --- | --- |
| `particle_glow` | 128 x 128 | soft radial sprite with a brighter core |
| `particle_spark` | 128 x 128 | bright core with a thin 4-point flare |
| `particle_ring` | 128 x 128 | soft ring, for shockwaves with horizontal facing |
| `particle_leaf` | 128 x 128 | leaf silhouette with a midrib |
| `particle_snowflake` | 128 x 128 | six-armed flake |
| `particle_bubble` | 128 x 128 | faint interior, bright rim and a highlight |
| `particle_smoke_4x4` | 512 x 512 | 16-frame puff that expands and breaks up |
| `particle_flame_4x4` | 512 x 512 | 16-frame flame tongue that flickers and dissipates |
| `particle_twinkle_2x2` | 256 x 256 | 4-frame twinkling star that loops |

Flipbook frame `f` is in row `f / columns` and column `f % columns`, counted from the top left. Each cell is
128 x 128 and its edge texels are transparent, so frames do not bleed into their neighbors. That is a property of the generator, not checked by a test.
Use columns and rows
that match the sheet name (4 x 4, 2 x 2).

## Ground tiles

A floor is one invisible collider plus visible tiles, so the grid reads at 1 unit everywhere.

- The `Ground` object stays at unit scale. Its Box collider's own scale carries the floor's half-extents
  `(W/2, 1, D/2)`, and the object sits at y = -1, so the collider's top is y = 0. A collider's world scale is its
  own scale times the object's, so unit object scale leaves the collider scale as the half-extent.
- Tiles are children of `Ground` at local y = 1 and scale `(10, 1, 10)`. Each is 20 x 20 world units, because
  `plane_tile.glb` spans -1 to 1.
- `plane_tile.glb` has UVs 0 to 2.5 and `grid_checker.png` has 8 x 8 cells, so one tile shows 20 cells over
  20 units: cells are 1 unit. The renderer's sampler repeats UVs outside 0 to 1.
- Texture the tiles with `grid_checker.png` and place them edge to edge at 20-unit steps.
