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


def in_open_air(rng, sound, seconds, wet):
    """A mono loop with a soft echo of its surroundings, which seats a synthetic tone in a place."""
    stereo = np.column_stack([sound, sound])
    return synth.in_room(stereo, synth.hall(rng, seconds), wet).mean(axis=1)


def bowl(turns, seconds, note, cycles, phase):
    """A singing bowl: modes in close pairs, whose slow beating makes it shimmer, swelling with each turn."""
    t = turns * seconds
    out = np.zeros(len(turns))
    for ratio, level in ((1.0, 1.0), (2.76, 0.30), (5.2, 0.12), (8.3, 0.04)):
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
        return [(root * n, 1.0 / n ** brightness) for n in range(1, 9)]

    low = synth.pad_cloud(rng, count, voices(synth.hertz(38), 0.7), 0.0012)
    fifth = synth.pad_cloud(rng, count, voices(synth.hertz(45), 0.9), 0.0012)
    octave = synth.pad_cloud(rng, count, voices(synth.hertz(50), 1.0), 0.0010)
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

    return synth.mastered(in_open_air(rng, out, 2.4, 0.5), synth.decibels(-6.0))


def ring_hum():
    """A singing hoop: the root swells as it turns toward the ear, and the fifth as it turns away."""
    rng = np.random.default_rng(103)
    _, turns = loop_clock(RING_TURN_SECONDS)
    tones = ((57, 1, 0.0, 1.0), (64, 1, 0.5, 0.6), (69, 2, 0.25, 0.25))
    out = sum(g * bowl(turns, RING_TURN_SECONDS, note, cycles, phase) for note, cycles, phase, g in tones)
    return synth.mastered(in_open_air(rng, out, 1.6, 0.5), synth.decibels(-6.0))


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

    return synth.mastered(in_open_air(rng, out, 1.6, 0.5), synth.decibels(-6.0))


def machine_hum(rng, seconds, note, brightness, unevenness):
    """A turning motor: a buzzing tone whose speed is never quite even, heard through its metal case."""
    t, turns = loop_clock(seconds)
    # Slow wander and quick jitter that both return to where they began.
    wander = sum(rng.normal(0.0, 1.0) / k ** 0.6 * np.sin(2 * np.pi * (k * turns + rng.random())) for k in range(1, 60))
    base = 2 * np.pi * round(synth.hertz(note) * seconds) / seconds * t + unevenness * wander
    # Small motors radiate little of their lowest tone.
    tone = sum((0.3 if n == 1 else 1.0) * np.sin(n * base + rng.uniform(0.0, 6.0)) * rng.uniform(0.5, 1.0) / n ** 0.6
               / (1.0 + (n / brightness) ** 2)
               for n in range(1, 36))
    case = synth.ringing_body(rng, ((235, .10, .03), (345, .10, .02), (520, .08, .015), (910, .06, .01)), 0.2, 1200.0)
    return synth.through_body(tone, case) * (1.0 + 0.05 * wander)


def watcher_scan():
    """The Watcher's machinery: a small, uneven motor and a soft two-note scan that echoes off the plaza."""
    rng = np.random.default_rng(105)
    out = 0.05 * machine_hum(rng, 4, 45, 5.0, 0.35)
    for start, notes in ((0.3, (69, 74)), (2.3, (69, 76))):
        for step, note in enumerate(notes):
            synth.add_wrapped(out, start + 0.16 * step, 0.30 * synth.glockenspiel(note))

    return synth.mastered(in_open_air(rng, out, 1.4, 0.6), synth.decibels(-6.0))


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
