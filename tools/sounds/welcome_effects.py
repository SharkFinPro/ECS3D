"""The sounds of the Welcome scene's landmarks. All loop without a seam and stay on D and A, to suit the music."""

import numpy as np

import synth

# One turn of the middle spinner ring, at 60 degrees per second. The other two rings turn at half and one and a half
# times that, which the scene matches with the pitch of the same sound.
RING_TURN_SECONDS = 6
MOON_ORBIT_SECONDS = 20


def loop_clock(seconds):
    """The sample times of a loop and its progress in turns from 0 to 1."""
    turns = np.arange(seconds * synth.RATE) / (seconds * synth.RATE)
    return turns * seconds, turns


def swell(turns, cycles, phase=0.0):
    """A smooth rise and fall from 0 to 1, a whole number of times per loop."""
    return 0.5 - 0.5 * np.cos(2 * np.pi * (cycles * turns + phase))


def bowl(turns, seconds, note, cycles, phase):
    """A singing bowl: modes in close pairs, whose slow beating makes it shimmer, swelling with each turn."""
    t = turns * seconds
    out = np.zeros(len(turns))
    for ratio, level in ((1.0, 1.0), (2.76, 0.16), (5.2, 0.03)):
        # Whole cycles per loop, so the tone meets itself at the seam.
        cycle = round(synth.hertz(note) * ratio * seconds)
        out += level * (np.sin(2 * np.pi * cycle / seconds * t) + 0.6 * np.sin(2 * np.pi * (cycle + 5) / seconds * t))

    return out * swell(turns, cycles, phase) ** 1.5


def planet_hum():
    """A vast, slowly breathing choir of low tones."""
    rng = np.random.default_rng(101)
    _, turns = loop_clock(16)
    count = len(turns)

    def voices(root, brightness):
        return [(root * n, 1.0 / n ** brightness) for n in range(1, 7)]

    low = synth.pad_cloud(rng, count, voices(synth.hertz(38), 1.5), 0.0012)
    fifth = synth.pad_cloud(rng, count, voices(synth.hertz(45), 1.6), 0.0012)
    octave = synth.pad_cloud(rng, count, voices(synth.hertz(50), 1.5), 0.0010)
    air = synth.pad_cloud(rng, count, [(synth.hertz(n), 1.0) for n in (74, 81, 86)], 0.0004)
    mix = (0.8 * low + 0.6 * fifth * (0.35 + 0.65 * swell(turns, 1)) + 0.5 * octave * (0.3 + 0.7 * swell(turns, 2, 0.3))
           + 0.10 * air * swell(turns, 3, 0.6))
    return synth.mastered(mix, synth.decibels(-6.0))


def moon_chimes():
    """Sparse glass bells, one orbit long, so the ear can follow the Moon around the Earth."""
    rng = np.random.default_rng(102)
    out = np.zeros(MOON_ORBIT_SECONDS * synth.RATE)
    phrase = ((0.0, 74), (0.45, 81), (3.1, 78), (5.4, 69), (5.9, 76), (8.6, 74), (10.9, 81), (11.3, 86), (13.8, 76),
              (16.2, 69), (16.6, 74), (18.3, 78))
    for start, note in phrase:
        synth.add_wrapped(out, start + rng.uniform(0.0, 0.06), rng.uniform(0.55, 1.0) * synth.glass(note))

    return synth.mastered(out, synth.decibels(-6.0))


def ring_hum():
    """A singing hoop: the root swells as it turns toward the ear, and the fifth as it turns away."""
    _, turns = loop_clock(RING_TURN_SECONDS)
    tones = ((57, 1, 0.0, 1.0), (64, 1, 0.5, 0.6), (69, 2, 0.25, 0.25))
    out = sum(g * bowl(turns, RING_TURN_SECONDS, note, cycles, phase) for note, cycles, phase, g in tones)
    return synth.mastered(out, synth.decibels(-6.0))


def portal_swirl():
    """A magic gateway: a softly pulsing chord under glass arpeggios that spiral upward."""
    rng = np.random.default_rng(104)
    _, turns = loop_clock(RING_TURN_SECONDS)
    chord = synth.pad_cloud(rng, len(turns), [(synth.hertz(n), g) for n, g in
                                              ((50, 1.0), (57, 0.8), (62, 0.6), (69, 0.3))], 0.0012)
    out = 0.28 * chord * (0.6 + 0.4 * swell(turns, 3))
    for spiral, scale in enumerate(((62, 64, 69, 71, 74, 76, 81, 83, 86), (57, 62, 64, 69, 74, 76, 78, 81, 88))):
        for step, note in enumerate(scale):
            level = 0.34 * np.sin(np.pi * (step + 1) / (len(scale) + 1)) * rng.uniform(0.8, 1.0)
            bell = synth.struck_modes(note, 1.8, ((1.0, 0.5, 0.5), (2.0, 0.12, 0.3), (2.76, 0.06, 0.12)), 0.006)
            synth.add_wrapped(out, 3.0 * spiral + 0.17 * step + rng.uniform(0.0, 0.02), level * bell)

    return synth.mastered(out, synth.decibels(-6.0))


def watcher_scan():
    """The Watcher's machinery: a low, even purr and a soft two-note scan every other second."""
    t, turns = loop_clock(4)
    purr = sum(g * np.sin(2 * np.pi * f * t + 0.3 * np.sin(2 * np.pi * 2 * turns)) for f, g in
               ((73.5, 0.5), (147.0, 0.4), (220.0, 0.14), (294.0, 0.06)))
    out = 0.13 * purr * (0.8 + 0.2 * swell(turns, 12))
    for start, notes in ((0.3, (69, 74)), (2.3, (69, 76))):
        for step, note in enumerate(notes):
            ping = synth.struck_modes(note, 1.2, ((1.0, 0.5, 0.22), (2.0, 0.12, 0.12), (3.0, 0.05, 0.06)), 0.012)
            for echo in range(3):
                synth.add_wrapped(out, start + 0.13 * step + 0.31 * echo, 0.5 * 0.35 ** echo * ping)

    return synth.mastered(out, synth.decibels(-6.0))


EFFECTS = {
    "planet_hum": planet_hum,
    "moon_chimes": moon_chimes,
    "ring_hum": ring_hum,
    "portal_swirl": portal_swirl,
    "watcher_scan": watcher_scan,
}


def rendered(name):
    """The samples of one effect by name."""
    return EFFECTS[name]()
