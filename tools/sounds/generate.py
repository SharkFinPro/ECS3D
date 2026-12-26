"""Writes the built-in sounds into source/apps/server/defaultAssets/audio/. See README.md."""

import math
import struct
import sys
import wave
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import flac
import synth
import welcome_effects
import welcome_reactions
import welcome_theme

SAMPLE_RATE = 22050

OUTPUT = Path(__file__).resolve().parents[2] / "source" / "apps" / "server" / "defaultAssets" / "audio"

PICKUP_SECONDS = 0.35

# Loop partials and swells complete a whole number of cycles in this time, so the end meets the start.
LOOP_SECONDS = 8


def write_wav(path, samples):
    """Writes samples in [-1, 1] as mono 16-bit PCM."""
    path.parent.mkdir(parents=True, exist_ok=True)
    frames = struct.pack(f"<{len(samples)}h", *(round(max(-1.0, min(1.0, s)) * 32767) for s in samples))
    with wave.open(str(path), "wb") as out:
        out.setnchannels(1)
        out.setsampwidth(2)
        out.setframerate(SAMPLE_RATE)
        out.writeframes(frames)


def chime(t, start, frequency):
    """A struck note with a short attack and an exponential decay."""
    age = t - start
    if age < 0.0:
        return 0.0

    envelope = min(age / 0.004, 1.0) * math.exp(-age * 14.0)
    tone = math.sin(math.tau * frequency * age) + 0.3 * math.sin(math.tau * 2.0 * frequency * age)
    return envelope * tone


def coin_pickup():
    """Two rising notes, B5 then E6."""
    count = round(SAMPLE_RATE * PICKUP_SECONDS)
    samples = []
    for i in range(count):
        t = i / SAMPLE_RATE
        fade = min((PICKUP_SECONDS - t) / 0.05, 1.0)
        samples.append(0.4 * fade * (chime(t, 0.0, 987.77) + chime(t, 0.07, 1318.51)))

    return samples


def whole_cycles(frequency):
    """The nearest frequency that fits the loop exactly."""
    return round(frequency * LOOP_SECONDS) / LOOP_SECONDS


def arena_loop():
    """A soft A major pad whose voices swell in turn."""
    # (frequency, level, swells per loop, swell phase in turns)
    voices = [
        (110.00, 0.30, 1, 0.00),
        (164.81, 0.22, 2, 0.25),
        (220.00, 0.20, 1, 0.50),
        (277.18, 0.14, 2, 0.75),
        (329.63, 0.10, 3, 0.10),
        (440.00, 0.06, 3, 0.60),
    ]

    samples = []
    for i in range(SAMPLE_RATE * LOOP_SECONDS):
        t = i / SAMPLE_RATE
        value = 0.0
        for frequency, level, swells, phase in voices:
            swell = 0.65 + 0.35 * math.sin(math.tau * (swells * t / LOOP_SECONDS + phase))
            # A second partial slightly off pitch gives a slow chorus.
            tone = (math.sin(math.tau * whole_cycles(frequency) * t)
                    + 0.5 * math.sin(math.tau * whole_cycles(frequency + 0.375) * t))
            value += level * swell * tone

        samples.append(0.25 * value)

    return samples


# Every Welcome sound but the music, which is rendered in parts.
WELCOME_SOUNDS = welcome_effects.EFFECTS | welcome_reactions.REACTIONS


def write_flac(name, samples):
    """Writes one of the Welcome sounds."""
    flac.write_flac(OUTPUT / f"{name}.flac", samples, synth.RATE)


def write_effect(name):
    """Renders one of the Welcome sounds but the music into its file."""
    write_flac(name, WELCOME_SOUNDS[name]())


def main(names):
    """Writes the named sounds, or all of them."""
    coin_rush = {"coin_pickup": coin_pickup, "arena_loop": arena_loop}
    unknown = set(names) - {*coin_rush, *WELCOME_SOUNDS, "welcome_theme"}
    if unknown:
        sys.exit(f"Unknown sounds: {', '.join(sorted(unknown))}")

    def wanted(name):
        return not names or name in names

    for name, sound in coin_rush.items():
        if wanted(name):
            write_wav(OUTPUT / f"{name}.wav", sound())

    with ProcessPoolExecutor(max_workers=6) as workers:
        effects = workers.map(write_effect, filter(wanted, WELCOME_SOUNDS))
        if wanted("welcome_theme"):
            write_flac("welcome_theme", welcome_theme.welcome_theme(workers))
        list(effects)


if __name__ == "__main__":
    main(sys.argv[1:])
