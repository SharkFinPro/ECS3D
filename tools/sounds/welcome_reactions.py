"""The sounds of what moves, gets hit or comes and goes with the sun in the Welcome scene."""

import numpy as np

import synth
from welcome_effects import in_open_air, loop_clock, machine_hum, swell


def finished(sound):
    """Every sound here at the same peak level."""
    return synth.mastered(sound, synth.decibels(-6.0))


def rolling(rng, seconds, turns_per_loop, body, softness, bumps_per_second):
    """A body rolling on a hard floor: a dense stream of uneven bumps that ring it, its load shifting as it turns."""
    # The surface is rough at every scale, so most bumps are tiny and a few are large. The material softens them all.
    _, turns = loop_clock(seconds)
    bumps = np.zeros(len(turns))
    where = rng.integers(0, len(turns), seconds * bumps_per_second)
    np.add.at(bumps, where, rng.lognormal(0.0, 1.0, len(where)) * rng.choice((-1.0, 1.0), len(where)))
    # The same rough spots come round on every turn.
    spots = np.zeros(len(turns))
    for spot, size in zip(rng.random(5), rng.uniform(3.0, 9.0, 5)):
        for turn in range(turns_per_loop):
            at = (turn + spot + rng.normal(0.0, 0.012)) / turns_per_loop
            spots[int(at % 1.0 * len(turns))] += size * rng.uniform(0.6, 1.2)

    load = 0.62 + 0.38 * swell(turns, turns_per_loop, rng.random())
    pace = 1.0 + 0.18 * np.sin(2 * np.pi * turns) + 0.12 * np.sin(2 * np.pi * (2 * turns + 0.3))
    contact = synth.shape_spectrum(bumps * load * pace + spots, lambda f: 1.0 / (1.0 + (f / softness) ** 3))
    return synth.shape_spectrum(synth.through_body(contact, body), synth.band(90.0, 1100.0))


def cart_roll():
    """Wooden cart wheels: a rumble with a knock at each worn spot, and the loose load answering."""
    rng = np.random.default_rng(201)
    modes = ((118, .12, .045), (196, .16, .034), (305, .16, .026), (470, .13, .018), (760, .09, .011))
    box = synth.ringing_body(rng, modes, 0.25, 1200.0)
    out = finished(rolling(rng, 4, 5, box, 620.0, 420))
    for start in np.sort(rng.uniform(0.0, 4.0, 9)):
        wood = ((1.0, .5, .03), (1.7, .35, .022), (2.9, .2, .012), (4.6, .1, .007))
        knock = rng.uniform(0.03, 0.12) * synth.struck_modes(57 + rng.uniform(-3, 3), 0.25, wood, 0.001)
        synth.add_wrapped(out, start, knock)

    return finished(out)


def ball_roll():
    """A solid ball rolling over a hard floor: a close rumble that rises and falls with each turn."""
    rng = np.random.default_rng(202)
    modes = ((165, .12, .020), (278, .16, .016), (436, .15, .012), (690, .09, .008))
    ball = synth.ringing_body(rng, modes, 0.12, 1000.0)
    return finished(rolling(rng, 4, 7, ball, 520.0, 700))


def lift_motor():
    """A modern electric platform gliding on its rail: a low, round hum with a faint, smooth whir above it."""
    rng = np.random.default_rng(203)
    hum = machine_hum(rng, 4, 45, 1.2)
    whir = machine_hum(rng, 4, 69, 0.5) + 0.5 * machine_hum(rng, 4, 76, 0.4)
    return finished(in_open_air(rng, hum + 0.10 * whir, 1.2, 0.4))


def pad_bounce():
    """Something landing on a taut rubber skin that throws it back, over a tuned wooden bar. The pitch is D5."""
    bar = synth.struck_modes(74, 0.9, ((1.0, 0.6, 0.10), (3.93, 0.20, 0.04), (9.4, 0.08, 0.012)), 0.002)
    t = np.arange(len(bar)) / synth.RATE
    stretch = 2 * np.pi * np.cumsum(146.8 * (1.0 + 0.45 * np.exp(-t / 0.045))) / synth.RATE
    skin = sum(g * np.sin(m * stretch) * np.exp(-t / d) for m, g, d in
               ((1.0, .55, .075), (1.59, .32, .05), (2.14, .22, .036), (2.65, .14, .026), (3.5, .08, .018)))
    return finished(0.6 * bar + skin * np.minimum(t / 0.002, 1.0) * np.minimum((0.9 - t) / 0.05, 1.0))


def block_knock():
    """A solid wooden block struck by another, which settles against it a moment later."""
    rng = np.random.default_rng(204)
    out = np.zeros(round(0.35 * synth.RATE))
    for start, strength in ((0.0, 1.0), (0.052, 0.28), (0.083, 0.10)):
        knock = np.zeros(len(out))
        for ratio, level, decay in ((1.0, .5, .030), (1.47, .36, .026), (2.09, .34, .019), (2.56, .26, .016),
                                    (3.39, .24, .011), (4.94, .18, .007), (7.2, .12, .004)):
            knock += synth.struck_modes(62, 0.35, ((ratio, level * rng.uniform(0.7, 1.2), decay),), 0.0006)

        index = round(start * synth.RATE)
        out[index:] += strength * knock[:len(out) - index]

    return finished(out * np.minimum((len(out) - 1 - np.arange(len(out))) / 800.0, 1.0))


def syllable(rng, seconds, start, end, bend, trill=0.0, trill_rate=0.0):
    """One bird note: a pure whistle that slides, sometimes trilling, and starts more sharply than it ends."""
    t = np.arange(round(seconds * synth.RATE)) / synth.RATE
    x = t / seconds
    waver = np.interp(x, np.linspace(0.0, 1.0, 6), rng.normal(0.0, 0.012, 6))
    frequency = (start + (end - start) * x ** 0.8 + bend * np.sin(np.pi * x)) * (1.0 + waver)
    frequency += trill * np.sin(2 * np.pi * trill_rate * t)
    phase = 2 * np.pi * np.cumsum(frequency) / synth.RATE
    level = np.sin(np.pi * x ** 0.6) ** 1.4 * (1.0 + 0.25 * np.sin(2 * np.pi * trill_rate * t))
    return (np.sin(phase) + 0.05 * np.sin(2 * phase) + 0.02 * np.sin(3 * phase)) * level


def birdsong():
    """A robin's rambling phrases, a tit's two-note call and a far-off dove, among trees."""
    rng = np.random.default_rng(205)
    out = np.zeros(24 * synth.RATE)

    def sing(start, notes, loudness):
        for note in notes:
            synth.add_wrapped(out, start, syllable(rng, *note) * loudness * rng.uniform(0.6, 1.0))
            start += note[0] + rng.uniform(0.03, 0.13)

    for start in (0.5, 5.2, 9.6, 15.1, 19.8):
        phrase = []
        for _ in range(int(rng.integers(5, 9))):
            pitch = rng.uniform(2100.0, 3500.0)
            quick = rng.random() < 0.35
            phrase.append((rng.uniform(0.09, 0.24), pitch, pitch * rng.uniform(0.78, 1.25), rng.uniform(-250.0, 350.0),
                           rng.uniform(80.0, 220.0) if quick else 0.0, rng.uniform(24.0, 38.0) if quick else 0.0))

        sing(start, phrase, 0.42)

    for start in (3.4, 12.7, 13.6, 22.4):
        sing(start, [(0.11, 4300, 4200, 60), (0.17, 3350, 3280, 40)] * 3, 0.16)

    for start in (7.8, 18.0):
        sing(start, [(0.38, 520, 560, 50), (0.62, 610, 540, 40), (0.42, 540, 530, 10), (0.40, 540, 525, 10)], 0.22)

    return finished(in_open_air(rng, out, 1.8, 0.35))


def night_crickets():
    """Field crickets near and far, each keeping its own time, with a rest now and then."""
    rng = np.random.default_rng(206)
    out = np.zeros(12 * synth.RATE)
    for pitch, trills, strokes, loudness in ((3900, 17, 3, 0.5), (4180, 14, 4, 0.22), (3650, 11, 3, 0.13)):
        for trill in range(trills):
            if rng.random() < 0.18:
                continue

            start = 12.0 * (trill + rng.uniform(-0.05, 0.05)) / trills
            strength = loudness * rng.uniform(0.75, 1.0)
            for stroke in range(strokes):
                wing = syllable(rng, 0.030, pitch, pitch * 0.97, 0.0)
                synth.add_wrapped(out, start + 0.041 * stroke, strength * (0.55 + 0.45 * stroke / strokes) * wing)

    return finished(in_open_air(rng, out, 1.2, 0.25))


REACTIONS = {
    "cart_roll": cart_roll,
    "ball_roll": ball_roll,
    "lift_motor": lift_motor,
    "pad_bounce": pad_bounce,
    "block_knock": block_knock,
    "birdsong": birdsong,
    "night_crickets": night_crickets,
}
