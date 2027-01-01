# Animation

The root `AGENTS.md` links here. Read this note before changing the rigged test models or adding skeletal animation,
and update it in the same change when that behavior moves.

## What exists

The engine has no skeletal animation. A model imports as one mesh with its node transforms baked into the vertices;
the node hierarchy, skins and clips are discarded.

`source/tests/assets/animation/` holds five generated rigged `.glb` files of one character, for tests that need a
skeleton or a clip:

| File | Fixture for |
|------|-------------|
| `mannequin.glb` | rigid parts on bone nodes, with several clips |
| `mannequin_coat.glb` | a bone whose mesh has a second primitive |
| `mannequin_skinned.glb` | a skinned mesh with joints and weights |
| `mannequin_parts.glb` | bones and meshes without clips or a skin |
| `mannequin_clips.glb` | bones and a clip without meshes |

[tools/shapes/README.md](../../tools/shapes/README.md#rigged-test-models) describes the conventions and how to
regenerate them. `source/tests/RiggedModelAssetsTest.cpp` checks the committed files.
