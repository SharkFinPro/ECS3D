"""The sounds of what moves, gets hit or comes and goes with the sun in the Welcome scene."""

import numpy as np

import synth
from welcome_effects import loop_clock, swell


def finished(sound):
    """Every sound here at the same peak level."""
    return synth.mastered(sound, synth.decibels(-6.0))


def tumble(rng, seconds, taps_per_second, voices, unevenness):
    """Rolling as the ear knows it: a run of soft knocks that ring the object, never a steady hiss."""
    out = np.zeros(seconds * synth.RATE)
    count = seconds * taps_per_second
    for index in range(count):
        note, modes = voices[index % len(voices)]
        start = (index + rng.uniform(-unevenness, unevenness)) / taps_per_second
        accent = 1.0 if index % len(voices) == 0 else rng.uniform(0.35, 0.7)
        synth.add_wrapped(out, start % seconds, accent * synth.struck_modes(note, 0.5, modes, 0.004))

    return out


def cart_roll():
    """Wooden wheels turning: hollow knocks from the cart's body, with a small axle tick on each turn."""
    rng = np.random.default_rng(201)
    body = ((1.0, 0.6, 0.09), (1.58, 0.35, 0.06), (2.71, 0.12, 0.03))
    tick = ((1.0, 0.16, 0.03), (2.3, 0.05, 0.015))
    knocks = tumble(rng, 4, 9, ((45, body), (50, body), (43, body)), 0.18)
    return finished(knocks + tumble(rng, 4, 3, ((74, tick),), 0.05))


def ball_roll():
    """A hollow ball pattering over the floor."""
    rng = np.random.default_rng(202)
    shell = ((1.0, 0.6, 0.11), (2.1, 0.12, 0.05))
    return finished(tumble(rng, 3, 8, ((50, shell), (57, shell), (54, shell), (57, shell)), 0.10))


def lift_motor():
    """A smooth electric platform drive, humming on D and A."""
    t, turns = loop_clock(4)
    hum = sum(g * np.sin(2 * np.pi * f * t + 0.25 * np.sin(2 * np.pi * 3 * turns)) for f, g in
              ((73.5, 0.5), (147.0, 0.45), (220.0, 0.25), (294.0, 0.12), (440.0, 0.04)))
    return finished(hum * (0.85 + 0.15 * swell(turns, 16)))


def pad_bounce():
    """A soft mallet on a rosewood bar over a tuned tube, with a springy start. The pitch is D5."""
    bar = synth.struck_modes(74, 0.9, ((1.0, 0.6, 0.10), (3.93, 0.16, 0.04), (9.4, 0.05, 0.018)), 0.003)
    t = np.arange(len(bar)) / synth.RATE
    spring = np.sin(2 * np.pi * np.cumsum(150.0 + 190.0 * np.exp(-t / 0.03)) / synth.RATE) * np.exp(-t / 0.06)
    return finished(bar + 0.22 * spring * np.minimum(t / 0.003, 1.0))


def block_knock():
    """Two solid toy blocks knocking together."""
    wood = synth.struck_modes(64, 0.35, ((1.0, 0.5, 0.045), (1.62, 0.32, 0.034), (2.83, 0.24, 0.020),
                                         (4.55, 0.12, 0.011)), 0.0008)
    return finished(wood)


def chirp(seconds, start, end, bend):
    """One bird note gliding between two frequencies, arched by bend."""
    t = np.arange(round(seconds * synth.RATE)) / synth.RATE
    x = t / seconds
    frequency = start + (end - start) * x + bend * np.sin(np.pi * x)
    phase = 2 * np.pi * np.cumsum(frequency) / synth.RATE
    return (np.sin(phase) + 0.04 * np.sin(2 * phase)) * np.sin(np.pi * x) ** 1.2


def birdsong():
    """Three small birds taking turns, with long pauses, among trees."""
    rng = np.random.default_rng(205)
    out = np.zeros(24 * synth.RATE)

    def sing(start, notes, loudness):
        for note in notes:
            synth.add_wrapped(out, start, chirp(*note) * loudness * rng.uniform(0.75, 1.0))
            start += note[0] + rng.uniform(0.04, 0.10)

    for start in (0.6, 8.9, 17.2):
        sing(start, [(0.18, 2500, 2850, 180), (0.14, 3100, 2700, 0), (0.28, 2350, 2900, 220)], 0.5)

    for start in (4.4, 13.6, 21.7):
        sing(start, [(0.10, 3400, 2950, 120)] * int(rng.integers(3, 6)), 0.3)

    for start in (6.6, 11.6, 19.6):
        sing(start, [(0.34, 1980, 1980, 40), (0.46, 1650, 1600, 30)], 0.45)

    trees = synth.hall(rng, 1.3)
    return finished(synth.in_room(np.column_stack([out, out]), trees, 0.16).mean(axis=1))


def night_crickets():
    """Two crickets trading short, sweet trills with rests between them."""
    rng = np.random.default_rng(206)
    out = np.zeros(12 * synth.RATE)
    for pitch, trills, strokes, loudness, offset in ((2950, 9, 4, 0.5, 0.2), (3320, 7, 3, 0.28, 0.9)):
        for trill in range(trills):
            start = offset + 12.0 * trill / trills + rng.uniform(-0.07, 0.07)
            for stroke in range(strokes):
                note = chirp(0.045, pitch, pitch * 0.985, 0.0)
                synth.add_wrapped(out, start + 0.062 * stroke, loudness * (0.6 + 0.4 * stroke / strokes) * note)

    return finished(synth.in_room(np.column_stack([out, out]), synth.hall(rng, 1.0), 0.10).mean(axis=1))


REACTIONS = {
    "cart_roll": cart_roll,
    "ball_roll": ball_roll,
    "lift_motor": lift_motor,
    "pad_bounce": pad_bounce,
    "block_knock": block_knock,
    "birdsong": birdsong,
    "night_crickets": night_crickets,
}
