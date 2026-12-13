"""Particle sprites and flipbook sheets: white RGBA, shape in alpha, so a layer's color tints them."""
# The renderer multiplies the sampled texel by the particle color, and both blend modes weight the color by the
# product alpha. Frame f of a sheet sits in row f // columns, column f % columns, counted from the top left; the
# sprite's up (+v here) is the top of the image.
import math

from textures import fbm, write_png_rgba

SPRITE_SIZE = 128
CELL = 128


def clamp01(x):
    return 0.0 if x < 0.0 else 1.0 if x > 1.0 else x


def smoothstep(edge0, edge1, x):
    t = clamp01((x - edge0) / (edge1 - edge0))
    return t * t * (3.0 - 2.0 * t)


def segment_distance(px, py, ax, ay, bx, by):
    dx = bx - ax
    dy = by - ay
    t = clamp01(((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy))
    return math.hypot(px - (ax + t * dx), py - (ay + t * dy))


def texel(shade, alpha):
    """Pack a gray shade and an alpha; transparent texels go white so mip filtering leaves no dark fringe."""
    shade = 1.0 - (1.0 - shade) * clamp01(alpha * 4.0)
    value = int(clamp01(shade) * 255.0 + 0.5)
    return (value, value, value, int(clamp01(alpha) * 255.0 + 0.5))


def cell_coords(x, y, cell):
    half = cell / 2.0
    return ((x % cell) + 0.5) / half - 1.0, 1.0 - ((y % cell) + 0.5) / half


def glow(u, v):
    r = math.hypot(u, v)
    falloff = (1.0 - smoothstep(0.0, 1.0, r)) ** 2.2
    core = 0.35 * math.exp(-r * r * 40.0)
    return texel(1.0, min(1.0, falloff + core))


def star_alpha(u, v, scale, rotation, arm_length):
    c = math.cos(rotation)
    s = math.sin(rotation)
    p = u * c + v * s
    q = -u * s + v * c
    reach = arm_length * scale
    core = math.exp(-(p * p + q * q) / (2.0 * (0.11 * scale) ** 2))
    width = 0.018 + 0.012 * scale
    arms = 0.0
    for along, across in ((p, q), (q, p)):
        if abs(along) < reach:
            falloff = (1.0 - abs(along) / reach) ** 2
            arms = max(arms, math.exp(-across * across / (2.0 * width * width)) * falloff)
    return min(1.0, core + arms)


def spark(u, v):
    return texel(1.0, star_alpha(u, v, 1.0, 0.0, 0.96))


def ring(u, v):
    r = math.hypot(u, v)
    band = math.exp(-((r - 0.72) / 0.1) ** 2)
    return texel(1.0, band * (1.0 - smoothstep(0.88, 0.97, r)))


def leaf(u, v):
    angle = math.radians(35.0)
    c = math.cos(angle)
    s = math.sin(angle)
    x = u * c - v * s
    y = u * s + v * c
    t = (x + 0.9) / 1.8
    if t <= 0.0 or t >= 1.0:
        return texel(1.0, 0.0)
    half_width = 0.46 * math.sin(math.pi * t ** 0.85) ** 0.9
    edge = (half_width - abs(y)) * 64.0
    alpha = clamp01(edge / 1.5 + 0.5)
    if half_width > 0.0:
        shade = 0.8 + 0.2 * (1.0 - abs(y) / half_width)
    else:
        shade = 0.8
    shade -= 0.25 * math.exp(-(y * y) / (2.0 * 0.018 ** 2))
    vein = abs(abs(y) - 0.18 * math.sin(math.pi * t)) if half_width > 0.1 else 1.0
    shade -= 0.08 * math.exp(-(vein * vein) / (2.0 * 0.012 ** 2))
    return texel(shade, alpha)


def snowflake(u, v):
    sector = math.pi / 3.0
    theta = math.atan2(v, u)
    folded = abs(((theta + sector / 2.0) % sector) - sector / 2.0)
    r = math.hypot(u, v)
    px = r * math.cos(folded)
    py = r * math.sin(folded)
    distance = segment_distance(px, py, 0.0, 0.0, 0.88, 0.0) - 0.035
    for start, length in ((0.38, 0.24), (0.62, 0.16)):
        bx = start + length * math.cos(sector)
        by = length * math.sin(sector)
        distance = min(distance, segment_distance(px, py, start, 0.0, bx, by) - 0.028)
    distance = min(distance, r - 0.09)
    return texel(1.0, clamp01(0.5 - distance * 64.0 / 1.5))


def bubble(u, v):
    r = math.hypot(u, v)
    inside = 0.07 * (1.0 - smoothstep(0.88, 0.94, r))
    rim = 0.85 * math.exp(-((r - 0.88) / 0.035) ** 2) * (1.0 - smoothstep(0.93, 0.97, r))
    hu = u + 0.38
    hv = v - 0.42
    highlight = 0.95 * math.exp(-(hu * hu / (2.0 * 0.13 ** 2) + hv * hv / (2.0 * 0.07 ** 2)))
    low = 0.35 * math.exp(-(((u - 0.4) ** 2 + (v + 0.48) ** 2) / (2.0 * 0.08 ** 2)))
    alpha = 1.0 - (1.0 - inside) * (1.0 - rim) * (1.0 - highlight) * (1.0 - low)
    return texel(1.0, alpha)


def border_mask(u, v):
    return smoothstep(0.0, 0.08, 1.0 - max(abs(u), abs(v)))


def smoke_frame(u, v, frame, frames=16):
    t = frame / (frames - 1.0)
    r = math.hypot(u, v)
    if r >= 0.97:
        return texel(1.0, 0.0)
    radius = 0.40 + 0.40 * t
    swirl = 0.5 * (0.4 + t)
    wu = (fbm(u * 1.8 + 3.1 + t * 0.9, v * 1.8 + t * 0.5, 11) - 0.5) * swirl
    wv = (fbm(u * 1.8 - 7.3, v * 1.8 + t * 0.9, 12) - 0.5) * swirl
    bu = u + wu
    bv = v + wv
    n = fbm(bu * 3.0 + t * 0.6, bv * 3.0 - t * 0.8, 13)
    depth = radius * (0.8 + 0.45 * n) - math.hypot(bu, bv)
    alpha = smoothstep(0.0, 0.22, depth)
    threshold = 0.55 * t * t * (0.3 + n)
    alpha = clamp01((alpha - threshold) / max(1.0 - threshold, 0.05))
    alpha *= (1.0 - 0.65 * t ** 1.5) * (1.0 - smoothstep(0.7, 0.95, r)) * border_mask(u, v)
    return texel(0.62 + 0.38 * n, alpha)


def flame_frame(u, v, frame, frames=16):
    t = frame / (frames - 1.0)
    if t < 0.25:
        height = 0.35 + 0.55 * (t / 0.25)
    elif t < 0.65:
        height = 0.9 - 0.1 * math.sin((t - 0.25) / 0.4 * 2.0 * math.pi)
    else:
        height = 0.9 - 0.4 * (t - 0.65) / 0.35
    y = (v + 0.85) / 1.7
    if y <= 0.0:
        return texel(1.0, 0.0)
    yn = y / height
    if yn >= 1.0:
        return texel(1.0, 0.0)
    wobble = (fbm(t * 5.0 + 2.0, yn * 1.5, 22, 2) - 0.5) * 0.3
    sway = (0.14 * math.sin(2.0 * math.pi * (t * 2.0) + 1.3) + wobble) * yn ** 2
    flicker = fbm(u * 3.0 + 5.0, v * 3.0 - t * 4.0, 21)
    base = 0.46 * (1.0 - yn) ** 0.9 * (0.35 + 0.65 * smoothstep(0.0, 0.22, yn))
    half_width = base * (0.75 + 0.5 * flicker)
    x = abs(u - sway)
    body = smoothstep(0.0, 0.14, half_width - x)
    core = smoothstep(0.0, 0.12, half_width * 0.45 - x) * (1.0 - yn)
    alpha = body
    if t > 0.65:
        erosion = (t - 0.65) / 0.35
        alpha = clamp01((alpha - erosion * 0.8 * flicker) / max(1.0 - erosion * 0.8 * flicker, 0.05))
        alpha *= 1.0 - 0.5 * erosion
    alpha *= border_mask(u, v)
    return texel(0.7 + 0.3 * core, alpha)


TWINKLE_SCALES = (0.35, 0.8, 1.0, 0.6)


def twinkle_frame(u, v, frame, frames=4):
    scale = TWINKLE_SCALES[frame]
    rotation = math.radians(90.0 / frames * frame)
    return texel(1.0, star_alpha(u, v, scale, rotation, 0.95) * border_mask(u, v))


def write_sprite(path, shade_alpha):
    def pixel(x, y):
        u, v = cell_coords(x, y, SPRITE_SIZE)
        return shade_alpha(u, v)

    write_png_rgba(path, SPRITE_SIZE, SPRITE_SIZE, pixel)


def write_flipbook(path, columns, rows, frame_pixel):
    def pixel(x, y):
        frame = (y // CELL) * columns + (x // CELL)
        u, v = cell_coords(x, y, CELL)
        return frame_pixel(u, v, frame)

    write_png_rgba(path, columns * CELL, rows * CELL, pixel)


SPRITES = {
    "particle_glow": glow,
    "particle_spark": spark,
    "particle_ring": ring,
    "particle_leaf": leaf,
    "particle_snowflake": snowflake,
    "particle_bubble": bubble,
}

FLIPBOOKS = {
    "particle_smoke_4x4": (4, 4, smoke_frame),
    "particle_flame_4x4": (4, 4, flame_frame),
    "particle_twinkle_2x2": (2, 2, twinkle_frame),
}
