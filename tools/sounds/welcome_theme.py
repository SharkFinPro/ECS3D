"""The background music of the Welcome scene: 40 bars of 4/4 in D major at 100 beats per minute."""

import numpy as np

import synth

BEAT = 0.6
BARS = 40
SECONDS = BARS * 4 * BEAT

# Chord name -> guitar bass notes (root, alternate), guitar treble strings, ukulele strings, held string notes, bass
# notes (root, fifth). All are MIDI note numbers, in shapes a hand can hold.
CHORDS = {
    "D": ((50, 45), (57, 62, 66), (69, 62, 66, 69), (57, 62, 66), (38, 45)),
    "D/F#": ((42, 50), (57, 62, 66), (69, 62, 66, 69), (57, 62, 66), (42, 38)),
    "G": ((43, 50), (55, 59, 67), (67, 62, 67, 71), (59, 62, 67), (43, 38)),
    "A": ((45, 52), (57, 61, 64), (69, 61, 64, 69), (57, 61, 64), (45, 40)),
    "Asus4": ((45, 52), (57, 62, 64), (69, 62, 64, 69), (57, 62, 64), (45, 40)),
    "Bm": ((47, 54), (59, 62, 66), (66, 62, 66, 71), (59, 62, 66), (35, 42)),
}

INTRO = ("D", "G", "D", "Asus4 A")
VERSE = ("D", "G", "D", "A", "G", "D/F#", "G A", "D")
LIFT = ("G", "A", "D/F#", "G", "G", "A", "Bm", "Asus4 A")
OUTRO = ("G", "D/F#", "G", "Asus4 A")
HARMONY = INTRO + VERSE + VERSE + LIFT + VERSE + OUTRO

# (bar in its section, beat, length in beats, note)
VERSE_TUNE = (
    (0, 0, .5, 69), (0, .5, .5, 74), (0, 1, 1, 78), (0, 2, .5, 76), (0, 2.5, 1.5, 74),
    (1, 0, .5, 71), (1, .5, .5, 74), (1, 1, 1, 79), (1, 2, .5, 78), (1, 2.5, 1.5, 74),
    (2, 0, .5, 69), (2, .5, .5, 74), (2, 1, 1, 78), (2, 2, .5, 81), (2, 2.5, 1.5, 78),
    (3, 0, 1, 76), (3, 1, .5, 78), (3, 1.5, .5, 76), (3, 2, 2, 76),
    (4, 0, 1, 79), (4, 1, .5, 78), (4, 1.5, 1, 74), (4, 2.5, .5, 71), (4, 3, 1, 74),
    (5, 0, 1, 78), (5, 1, .5, 76), (5, 1.5, 1, 74), (5, 2.5, .5, 69), (5, 3, 1, 74),
    (6, 0, .5, 71), (6, .5, .5, 74), (6, 1, 1, 76), (6, 2, .5, 76), (6, 2.5, .5, 78), (6, 3, 1, 76),
    (7, 0, 2.5, 74),
)
LIFT_TUNE = (
    (0, 0, 1.5, 83), (0, 1.5, .5, 81), (0, 2, 1, 79), (0, 3, 1, 78), (1, 0, 1.5, 81), (1, 1.5, .5, 79), (1, 2, 2, 76),
    (2, 0, .5, 78), (2, .5, .5, 79), (2, 1, 1, 81), (2, 2, 1, 78), (2, 3, 1, 74), (3, 0, 3, 79), (3, 3, 1, 81),
    (4, 0, 1.5, 83), (4, 1.5, .5, 81), (4, 2, 1, 79), (4, 3, 1, 83), (5, 0, 1.5, 85), (5, 1.5, .5, 83), (5, 2, 2, 81),
    (6, 0, 1, 78), (6, 1, 1, 81), (6, 2, 1, 83), (6, 3, 1, 81), (7, 0, 2, 79), (7, 2, 1, 76), (7, 3, 1, 73),
)
# (first bar, tune, loudness)
TUNES = ((4, VERSE_TUNE, .62), (12, VERSE_TUNE, .72), (20, LIFT_TUNE, .82), (28, VERSE_TUNE, .74))

# How full the band plays in each bar.
BAND = np.interp(np.arange(BARS), (0, 3, 4, 11, 12, 19, 20, 27, 28, 35, 36, 39),
                 (0, 0, .5, .6, .8, .85, 1, 1, .85, .8, .35, 0))


def chords_of(bar):
    """The chords of a bar with the beat each starts on and its length."""
    names = HARMONY[bar].split()
    length = 4 // len(names)
    return [(CHORDS[name], index * length, length) for index, name in enumerate(names)]


class Part:
    """One instrument's notes in stereo, before the room."""

    def __init__(self, seed):
        """Starts with silence. Each part has its own random stream, so changing one leaves the others alone."""
        self.rng = np.random.default_rng((20261225, seed))
        self.mix = np.zeros((round(SECONDS * synth.RATE), 2))

    def place(self, beat, sound, pan=0.0, loose=0.009):
        """Mixes a sound in with a player's slight unevenness."""
        stereo = sound if sound.ndim == 2 else synth.panned(sound, pan)
        synth.add_wrapped(self.mix, beat * BEAT + self.rng.normal(0.0, loose), stereo)

    def touch(self, velocity):
        """A loudness as a hand would vary it."""
        return float(np.clip(velocity * self.rng.normal(1.0, 0.09), 0.08, 1.0))

    def guitar(self):
        """Fingerpicking: the thumb alternates the bass while the fingers play between its beats."""
        for bar in range(BARS):
            for (thumb, fingers, _, _, _), offset, length in chords_of(bar):
                for step in range(length * 2):
                    beat = bar * 4 + offset + step / 2
                    if step % 2 == 0:
                        note, velocity = thumb[(step // 2) % 2], 0.66 if step == 0 else 0.5
                    else:
                        note, velocity = fingers[(1, 2, 2, 1)[step // 2]], 0.56 if step in (3, 5) else 0.46

                    self.place(beat, synth.plucked(self.rng, note, self.touch(velocity), 1.9), -0.32)
                    if step == 0:
                        self.place(beat, synth.plucked(self.rng, fingers[2], self.touch(0.5), 1.9), -0.32)

        self.mix = synth.through_body(self.mix, synth.guitar_body(self.rng))

    def ukulele(self):
        """A light strum, each stroke brushing the strings one after another."""
        strokes = ((0, 1, .5), (1, 1, .62), (1.5, -1, .36), (2.5, -1, .44), (3, 1, .62), (3.5, -1, .36))
        for bar in range(12, 36):
            for (_, _, strings, _, _), offset, length in chords_of(bar):
                for beat, direction, velocity in strokes:
                    if not offset <= beat < offset + length:
                        continue

                    for index, note in enumerate(strings[::direction]):
                        force = self.touch(velocity * BAND[bar])
                        string = synth.plucked(self.rng, note, force, 0.75, 1.1, 3200.0, 0.27)
                        self.place(bar * 4 + beat + index * 0.018, 0.55 * string, 0.42, 0.002)

        self.mix = synth.through_body(self.mix, synth.guitar_body(self.rng))

    def piano(self):
        """The tune, with a third or a sixth below it in the lift, and soft chords in the gaps."""
        for first, tune, velocity in TUNES:
            for bar, beat, length, note in tune:
                at = (first + bar) * 4 + beat
                self.place(at, synth.piano(self.rng, note, self.touch(velocity), length * BEAT + 0.25), 0.08)
                if first == 20 and length >= 1:
                    held = chords_of(first + bar)[-1 if beat >= 2 else 0][0][3]
                    below = max(n + 12 * k for n in held for k in (0, 1) if n + 12 * k < note - 2)
                    self.place(at, synth.piano(self.rng, below, self.touch(0.5 * velocity), length * BEAT), 0.0)

        self.mix = synth.through_body(self.mix, synth.piano_body(self.rng))

    def bass(self):
        """Root and fifth, with a push into the next bar."""
        for bar in np.flatnonzero(BAND):
            for (_, _, _, _, (root, fifth)), offset, length in chords_of(bar):
                beats = ((0, root, 1.4), (2, fifth, 1.2), (3.5, root, 0.45)) if length == 4 else ((0, root, 1.5),)
                for beat, note, held in beats:
                    velocity = self.touch(0.5 + 0.2 * BAND[bar])
                    self.place(bar * 4 + offset + beat, synth.upright_bass(self.rng, note, velocity, held * BEAT))

    def drum(self):
        """A cajon played with the hands."""
        pattern = ((0, False, .5), (1, True, .30), (1.75, True, .08), (2.5, False, .34), (3, True, .32),
                   (3.75, True, .10))
        for bar in np.flatnonzero(BAND >= 0.5):
            for beat, slap, level in pattern:
                self.place(bar * 4 + beat, level * BAND[bar] * self.touch(0.6) * synth.box_drum(self.rng, slap), 0.12)

    def bells(self):
        """A glockenspiel that picks out the tune's long notes from the second verse on."""
        for first, tune, _ in TUNES[1:]:
            for bar, beat, length, note in tune:
                if length >= 1 and beat != 3:
                    self.place((first + bar) * 4 + beat, 0.075 * self.touch(0.8) * synth.glockenspiel(note + 12), -0.5)

    def strings(self):
        """A warm section behind the fuller half of the piece."""
        for bar in range(12, 38):
            for (_, _, _, held, _), offset, length in chords_of(bar):
                for note in held:
                    section = synth.bowed(self.rng, note, length * BEAT, 8, 6.0, 0.35, 0.7, 0.16)
                    self.place(bar * 4 + offset, 0.09 * BAND[bar] * section, loose=0.02)


# Part -> (level, how much of the room is heard on it).
PARTS = {"guitar": (.19, .16), "ukulele": (.75, .16), "piano": (1.35, .22), "bass": (.75, .06), "drum": (1.5, .14),
         "bells": (1.2, .5), "strings": (.9, .6)}


def performed(name):
    """The dry mix of one part."""
    part = Part(list(PARTS).index(name))
    getattr(part, name)()
    return part.mix


def mixed(mixes):
    """The parts, in the order of PARTS, together in one warm room."""
    levels = PARTS.values()
    dry = sum(level * mix for mix, (level, _) in zip(mixes, levels))
    sent = sum(level * room * mix for mix, (level, room) in zip(mixes, levels))
    response = synth.hall(np.random.default_rng(len(PARTS)), 1.5)
    mix = dry + synth.in_room(sent, response, 1.0) - sent
    return synth.mastered(synth.shape_spectrum(mix, synth.band(36.0, 14000.0)), synth.decibels(-6.0))


def welcome_theme(workers):
    """The finished stereo loop, its parts rendered in parallel."""
    return mixed(list(workers.map(performed, PARTS)))
