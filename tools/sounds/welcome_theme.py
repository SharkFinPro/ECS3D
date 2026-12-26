"""The background music of the Welcome scene: 32 bars of 4/4 in D major at 80 beats per minute."""

import numpy as np

import synth

BEAT = 0.75
BARS = 32
SECONDS = BARS * 4 * BEAT

# Chord name -> bass note, piano arpeggio from low to high, held string notes. All are MIDI note numbers.
CHORDS = {
    "Dadd9": (38, (50, 57, 62, 64, 66), (54, 57, 62, 64)),
    "A/C#": (37, (49, 57, 61, 64, 69), (52, 57, 61, 64)),
    "Bm7": (35, (47, 54, 59, 62, 66), (54, 57, 59, 62)),
    "F#m7": (42, (54, 57, 61, 64, 66), (52, 57, 61, 64)),
    "Gmaj7": (43, (43, 50, 59, 62, 66), (55, 59, 62, 66)),
    "D/F#": (42, (42, 50, 57, 62, 66), (54, 57, 62, 66)),
    "Em7": (40, (40, 47, 55, 59, 62), (55, 59, 62, 64)),
    "Asus4": (45, (45, 52, 57, 62, 64), (52, 57, 62, 64)),
    "A": (45, (45, 52, 57, 61, 64), (52, 57, 61, 64)),
    "A6": (45, (45, 52, 57, 61, 66), (57, 61, 64, 66)),
    "Bm9": (35, (47, 54, 61, 62, 66), (57, 61, 62, 66)),
    "Em9": (40, (40, 47, 55, 59, 66), (55, 59, 62, 66)),
    "Gmaj9": (43, (43, 50, 57, 59, 66), (57, 59, 62, 66)),
    "A7sus4": (45, (45, 52, 55, 62, 64), (55, 57, 62, 64)),
}

THEME = ("Dadd9", "A/C#", "Bm7", "F#m7", "Gmaj7", "D/F#", "Em7", "Asus4 A")
LIFT = ("Gmaj7", "A6", "F#m7", "Bm9", "Em9", "F#m7", "Gmaj9", "A7sus4")
CLOSE = ("Dadd9", "A/C#", "Bm7", "F#m7", "Gmaj7", "D/F#", "Em9", "Asus4")
HARMONY = THEME + THEME + LIFT + CLOSE

# (beats from the start of its section, length in beats, note)
THEME_MELODY = (
    (0, 1.5, 78), (1.5, .5, 76), (2, 1, 74), (3, 1, 69), (4, 3, 76), (7, 1, 69),
    (8, 1.5, 74), (9.5, .5, 76), (10, 1, 78), (11, 1, 81), (12, 1, 78), (13, 3, 76),
    (16, 1.5, 74), (17.5, .5, 71), (18, 1, 74), (19, 1, 79), (20, 2.5, 78), (22.5, .5, 76), (23, 1, 74),
    (24, 1.5, 76), (25.5, .5, 74), (26, 1, 71), (27, 1, 74), (28, 2, 74), (30, 2, 73),
)
LIFT_MELODY = (
    (0, 2, 83), (2, 1, 81), (3, 1, 79), (4, 1.5, 81), (5.5, .5, 78), (6, 2, 76),
    (8, 2, 81), (10, 1, 78), (11, 1, 76), (12, 1.5, 78), (13.5, .5, 76), (14, 2, 74),
    (16, 2, 79), (18, 1, 78), (19, 1, 76), (20, 1.5, 78), (21.5, .5, 76), (22, 2, 73),
    (24, 1, 74), (25, 1, 76), (26, 1, 78), (27, 1, 81), (28, 2, 79), (30, 2, 76),
)
CLOSE_MELODY = (
    (0, 1.5, 78), (1.5, .5, 76), (2, 1, 74), (3, 1, 69), (4, 4, 76), (8, 1.5, 74), (9.5, .5, 76), (10, 2, 78),
    (12, 3, 76), (15, 1, 73), (16, 1, 74), (17, 1, 71), (18, 2, 74), (20, 3, 69), (23, 1, 66),
    (24, 1, 67), (25, 1, 69), (26, 1, 71), (27, 1, 74), (28, 4, 76),
)
CELLO = (59, 62, 61, 57, 61, 64, 62, 59, 59, 64, 61, 57, 62, 66, 64, 62)

# How much of each part is heard in each bar.
STRING_SWELL = np.interp(np.arange(BARS), (0, 7, 8, 15, 18, 22, 24, 31), (.25, .6, .5, .75, 1., 1., .6, .3))
RHYTHM_SWELL = np.interp(np.arange(BARS), (0, 7, 8, 15, 16, 23, 24, 27, 28), (0, 0, .55, .7, 1., 1., .5, .2, 0))


def chords_of(bar):
    """The chords of a bar with the beat each starts on and its length."""
    names = HARMONY[bar].split()
    length = 4 // len(names)
    return [(CHORDS[name], index * length, length) for index, name in enumerate(names)]


class Part:
    """One instrument group's notes, mixed dry into a near and a distant stereo layer."""

    def __init__(self, seed):
        """Starts with silence. Each part has its own random stream, so changing one leaves the others alone."""
        self.rng = np.random.default_rng((20261225, seed))
        self.close = np.zeros((round(SECONDS * synth.RATE), 2))
        self.far = np.zeros_like(self.close)

    def place(self, target, beat, sound, pan=0.0, loose=0.008):
        """Mixes a sound in with a player's slight unevenness."""
        stereo = sound if sound.ndim == 2 else synth.panned(sound, pan)
        synth.add_wrapped(target, beat * BEAT + self.rng.normal(0.0, loose), stereo)

    def piano(self, beat, note, velocity, beats, gain=1.0):
        """A piano note, low ones to the left as the player hears them."""
        velocity = float(np.clip(velocity * self.rng.normal(1.0, 0.07), 0.05, 1.0))
        sound = gain * synth.felt_piano(self.rng, note, velocity, beats * BEAT)
        self.place(self.close, beat, sound, (note - 64) / 60)

    def accompaniment(self):
        """The rolling left hand, a bar of eighth notes per chord cycle, pedaled to the end of each chord."""
        for bar in range(BARS):
            strength = 0.36 + 0.14 * STRING_SWELL[bar]
            for (_, arpeggio, _), offset, length in chords_of(bar):
                for step in range(length * 2):
                    # The last bar broadens to quarter notes, then stops, so the loop breathes before it returns.
                    if bar == BARS - 1 and (step % 2 or step > 4):
                        continue

                    index = (0, 1, 2, 3, 4, 3, 2, 1)[step]
                    accent = 1.2 if step == 0 else 0.92 + 0.08 * (step % 4 == 0)
                    self.piano(bar * 4 + offset + step / 2, arpeggio[index], strength * accent, length - step / 2)

    def melody(self):
        """The tune on piano, doubled by violins in the lift and answered by a cello."""
        for bar, notes, velocity in ((8, THEME_MELODY, .66), (16, LIFT_MELODY, .78), (24, CLOSE_MELODY, .56)):
            for beat, length, note in notes:
                self.piano(bar * 4 + beat, note, velocity, length + 0.6, 2.1)
                if bar == 16:
                    violins = synth.bowed(self.rng, note, length * BEAT, 5, 6.0, 0.16, 0.5)
                    self.place(self.far, bar * 4 + beat, 0.15 * violins)

        for index, note in enumerate(CELLO):
            cello = synth.bowed(self.rng, note, 2 * BEAT, 2, 9.0, 0.25, 0.6, 0.3)
            self.place(self.far, 64 + index * 2, 0.19 * cello)

    def strings(self):
        """Held chords that swell toward the lift."""
        for bar in range(BARS):
            for (_, _, held), offset, length in chords_of(bar):
                for note in held:
                    section = synth.bowed(self.rng, note, length * BEAT, 6, 4.5, 0.9 if length > 2 else 0.4, 1.3)
                    self.place(self.far, bar * 4 + offset, 0.19 * STRING_SWELL[bar] * section, loose=0.03)

    def sparkle(self):
        """Celesta touches: chord tones two octaves up, on beats the tune leaves open."""
        for bar in list(range(2, 8)) + list(range(16, 24)) + [25, 27, 29, 30]:
            arpeggio = chords_of(bar)[0][0][1]
            for beat, index in ((1.5, 2), (2.0, 4), (3.5, 3)):
                if self.rng.random() < 0.72:
                    level = 0.16 * self.rng.uniform(0.7, 1.1)
                    self.place(self.far, bar * 4 + beat, level * synth.celesta(arpeggio[index] + 24), 0.45)

    def rhythm(self):
        """Bass, a felt frame drum and wood taps, all kept under the piano."""
        for bar in np.flatnonzero(RHYTHM_SWELL):
            swell = RHYTHM_SWELL[bar]
            for (bass, _, _), offset, length in chords_of(bar):
                self.place(self.close, bar * 4 + offset,
                           synth.upright_bass(self.rng, bass, 0.4 + 0.12 * swell, (length - 0.6) * BEAT))
                if length == 4:
                    self.place(self.close, bar * 4 + 2.5, synth.upright_bass(self.rng, bass, 0.28 * swell, BEAT))

            for beat, level in ((0, 0.24), (2.5, 0.13)):
                self.place(self.close, bar * 4 + beat, level * swell * synth.soft_drum())

            for beat, level in ((1, 0.05), (3, 0.06), (3.5, 0.025)):
                self.place(self.far, bar * 4 + beat, level * swell * synth.wood_tap(), 0.25)

        # A harp run opens the theme and the lift.
        for bar, run in ((8, (57, 62, 64, 66, 69, 74)), (16, (55, 59, 62, 66, 69, 71, 74, 78))):
            for step, note in enumerate(run):
                harp = synth.felt_piano(self.rng, note, 0.42 + 0.03 * step, 1.6)
                self.place(self.far, bar * 4 - (len(run) - step) * 0.17, 0.5 * harp, -0.3 + 0.08 * step)


PARTS = ("accompaniment", "melody", "strings", "sparkle", "rhythm")


def performed(name):
    """The near and distant layers of one part."""
    part = Part(PARTS.index(name))
    getattr(part, name)()
    return part.close, part.far


def welcome_theme(workers):
    """The finished stereo loop: every part, rendered in parallel, in one hall."""
    layers = list(workers.map(performed, PARTS))
    close, far = (sum(layer[side] for layer in layers) for side in (0, 1))
    response = synth.hall(np.random.default_rng(len(PARTS)))
    mix = synth.in_room(close, response, 0.30) + synth.in_room(far, response, 0.75)
    return synth.mastered(synth.shape_spectrum(mix, synth.band(32.0, 13500.0)), synth.decibels(-6.0))
