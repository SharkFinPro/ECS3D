"""Writes the default assets into source/apps/server/defaultAssets/ and the rigged test models."""
import sys

sys.dont_write_bytecode = True

import os  # noqa: E402

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import library  # noqa: E402
import mannequin  # noqa: E402
import particle_textures  # noqa: E402
import primitives  # noqa: E402
import textures  # noqa: E402
from glb import write_glb  # noqa: E402

ROOT = os.path.abspath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))
ASSETS = os.path.join(ROOT, "source", "apps", "server", "defaultAssets")
RIGGED = os.path.join(ROOT, "source", "tests", "assets", "animation")

MODELS = {
    "capsule": primitives.capsule,
    "ramp": primitives.ramp,
    "missing_model": primitives.missing_cube,
    "plane_tile": primitives.plane_tile,
    "torus": primitives.torus,
    "d4": library.d4,
    "d8": library.d8,
    "d12": library.d12,
    "d20": library.d20,
    "hex_prism": library.hex_prism,
    "drum": library.drum,
    "gem": library.gem,
    "boulder": library.boulder,
}


def main():
    models = os.path.join(ASSETS, "models")
    tex = os.path.join(ASSETS, "textures")
    os.makedirs(models, exist_ok=True)
    os.makedirs(tex, exist_ok=True)
    os.makedirs(RIGGED, exist_ok=True)

    for name, build in MODELS.items():
        write_glb(os.path.join(models, name + ".glb"), name, *build())

    textures.grid_checker(os.path.join(tex, "grid_checker.png"))
    textures.checker(os.path.join(tex, "checker_orange.png"), textures.CHECKER_ORANGE)
    textures.checker(os.path.join(tex, "checker_blue.png"), textures.CHECKER_BLUE)
    textures.checker(os.path.join(tex, "missing_texture.png"), textures.CHECKER_MISSING)
    for name, color in textures.PALETTE.items():
        textures.solid(os.path.join(tex, "palette_%s.png" % name), color)
    for name, shade_alpha in particle_textures.SPRITES.items():
        particle_textures.write_sprite(os.path.join(tex, name + ".png"), shade_alpha)
    for name, (columns, rows, frame_pixel) in particle_textures.FLIPBOOKS.items():
        particle_textures.write_flipbook(os.path.join(tex, name + ".png"), columns, rows, frame_pixel)
    mannequin.write_models(RIGGED)


if __name__ == "__main__":
    main()
