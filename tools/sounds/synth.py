"""Instruments and room for the Welcome sounds. Everything wraps around, so a finished buffer loops."""

import numpy as np

RATE = 32000


def hertz(note):
    """The frequency of a MIDI note number."""
    return 440.0 * 2.0 ** ((note - 69) / 12.0)


def decibels(value):
    """A gain from decibels."""
    return 10.0 ** (value / 20.0)


def shape_spectrum(signal, gain):
    """Filters a loop by a gain given as a function of frequency, without disturbing the seam."""
    spectrum = np.fft.rfft(signal, axis=0)
    curve = gain(np.fft.rfftfreq(len(signal), 1.0 / RATE))
    return np.fft.irfft((spectrum.T * curve).T, len(signal), axis=0)


def band(low, high, steepness=2):
    """A smooth band-pass gain for shape_spectrum."""
    def gain(frequency):
        f = np.maximum(frequency, 1e-3)
        return 1.0 / np.sqrt((1.0 + (low / f) ** (2 * steepness)) * (1.0 + (f / high) ** (2 * steepness)))

    return gain


def add_wrapped(buffer, start, sound):
    """Mixes a sound in at a time in seconds; what runs past the end continues at the start."""
    index = (round(start * RATE) + np.arange(len(sound))) % len(buffer)
    np.add.at(buffer, index, sound)


def panned(sound, position):
    """A mono sound as stereo at constant power, from -1 (left) to 1 (right)."""
    angle = (position + 1.0) * np.pi / 4.0
    return np.column_stack([sound * np.cos(angle), sound * np.sin(angle)])


def pad_cloud(rng, count, partials, width):
    """A lush seamless ensemble tone: each (hertz, level) partial is spread a little, as if sung by many voices."""
    # Keep the width near a thousandth of the pitch. From about five thousandths it stops singing and starts to hiss.
    frequency = np.fft.rfftfreq(count, 1.0 / RATE)
    magnitude = np.zeros(len(frequency))
    for center, level in partials:
        spread = max(center * width, 0.15)
        magnitude += level * np.exp(-0.5 * ((frequency - center) / spread) ** 2) / np.sqrt(spread)

    cloud = np.fft.irfft(magnitude * np.exp(2j * np.pi * rng.random(len(frequency))), count)
    return cloud / np.sqrt(np.mean(cloud ** 2))


def ringing_body(rng, modes, seconds, brightness):
    """The impulse response of a wooden body: a few strong low modes, then hundreds that blur together."""
    t = np.arange(round(seconds * RATE)) / RATE
    out = np.zeros(len(t))
    out[0] = 1.0
    for frequency, level, decay in modes:
        out += level * np.exp(-t / decay) * np.sin(2 * np.pi * frequency * t)

    for frequency in rng.uniform(450.0, 7000.0, 260):
        level = rng.normal(0.0, 0.035) / (1.0 + (frequency / brightness) ** 2)
        out += level * np.exp(-t * frequency / rng.uniform(9.0, 22.0)) * np.sin(2 * np.pi * frequency * t)

    return out / np.sqrt(np.sum(out ** 2))


def guitar_body(rng):
    """An acoustic guitar: the air in the box near 100 Hz, then the top and the back."""
    return ringing_body(rng, ((98, .09, .05), (196, .10, .035), (238, .05, .03), (385, .05, .02)), 0.35, 2600.0)


def piano_body(rng):
    """A piano soundboard, large and slow to fall silent."""
    return ringing_body(rng, ((62, .03, .16), (98, .04, .14), (147, .04, .12), (218, .03, .10), (310, .03, .08)), 0.7, 2200.0)


def through_body(signal, body):
    """A loop as heard from the instrument's body."""
    padded = np.zeros(len(signal))
    padded[:len(body)] = body
    return np.fft.irfft(np.fft.rfft(signal, axis=0) * np.fft.rfft(padded).reshape(-1, *(1,) * (signal.ndim - 1)),
                        len(signal), axis=0)


def plucked(rng, note, velocity, seconds, sustain=3.5, tone=2600.0, position=0.19):
    """A plucked string: a random pluck travels the string, and each round trip loses more treble than bass."""
    f0 = hertz(note)
    t = np.arange(round(seconds * RATE)) / RATE
    harmonics = np.arange(1, int(9500.0 / f0))
    f = harmonics * f0
    cutoff = tone * (0.6 + 0.9 * velocity)
    # No two plucks start the string alike, which is most of what makes them sound like a hand.
    level = (np.abs(np.sin(np.pi * harmonics * (position + rng.uniform(-0.02, 0.02)))) / harmonics ** 0.7
             * np.exp(rng.normal(0.0, 0.22, len(f))) / (1.0 + (f / cutoff) ** 2))
    phase = rng.uniform(-0.6, 0.6, len(f))
    rate = 6.9 / (sustain * 2.0 ** ((52 - note) / 24.0)) * (1.0 + (f / 1500.0) ** 1.3)
    out = np.zeros(len(t))
    # The string swings in two planes with slightly different pitch and decay, so the note blooms and wavers.
    for share, cents, speed in ((0.65, 0.0, 1.35), (0.35, rng.uniform(0.6, 1.6), 0.6)):
        base = 2 * np.pi * f0 * 2 ** (cents / 1200) * (t + 0.0016 * velocity * (1.0 - np.exp(-t / 0.05)))
        for n, g, p, r in zip(harmonics, level, phase, rate * speed):
            span = min(len(t), int(9.0 / r * RATE))
            stretched = n * np.sqrt(1.0 + 0.00004 * n * n)
            out[:span] += share * g * np.exp(-r * t[:span]) * np.sin(stretched * base[:span] + p)

    return out * np.minimum(t / 0.0012, 1.0) * np.clip((seconds - t) / 0.06, 0.0, 1.0) * velocity * 0.30


def piano(rng, note, velocity, held):
    """An upright piano before its soundboard: three stiff strings per note, a felt hammer and a damper."""
    f0 = hertz(note)
    length = held + 0.4
    t = np.arange(round(length * RATE)) / RATE
    stiffness = 0.00022 * 2.0 ** ((note - 60) / 9.0)
    sustain = 7.0 * 2.0 ** ((52 - note) / 15.0)
    hardness = 700.0 + 3600.0 * velocity ** 1.4
    cents = np.array((-0.7, 0.1, 0.8)) * rng.uniform(0.7, 1.4)
    out = np.zeros(len(t))
    for n in range(1, 60):
        f = n * f0 * np.sqrt(1.0 + stiffness * n * n)
        if f > 0.42 * RATE:
            break

        level = (abs(np.sin(np.pi * n / 7.8)) + 0.06) / n ** 0.55 * np.exp(rng.normal(0.0, 0.18)) / (1.0 + (f / hardness) ** 2)
        rate = 6.9 / sustain * (1.0 + (f / 1300.0) ** 1.1)
        span = min(len(t), int(9.0 / rate * RATE))
        tt = t[:span]
        # The strings start together and lose energy fast, then drift apart and sing on.
        envelope = 0.75 * np.exp(-3.2 * rate * tt) + 0.25 * np.exp(-0.55 * rate * tt)
        phase = rng.uniform(-0.4, 0.4)
        for c in cents:
            out[:span] += level * envelope * np.sin(2 * np.pi * f * 2 ** (c / 1200) * tt + phase) / 3.0

    knock = struck_modes(33, length, ((1.0, 0.5, 0.03), (2.3, 0.4, 0.02), (4.1, 0.3, 0.012), (9.7, 0.2, 0.006)))
    out = out * np.minimum(t / (0.0035 - 0.002 * velocity), 1.0) + (0.10 + 0.12 * velocity) * knock
    damper = np.where(t < held, 1.0, np.exp(-(t - held) / 0.07))
    return out * damper * np.minimum((length - t) / 0.05, 1.0) * velocity ** 1.2 * 0.36


def string_table(brightness):
    """One cycle of a bowed string, rich in harmonics but free of aliasing at the pitches used."""
    phase = 2 * np.pi * np.arange(4096) / 4096
    return sum(np.sin(n * phase + 0.7 * n * n) / n / (1.0 + (n / brightness) ** 2) for n in range(1, 28))


def bowed(rng, note, seconds, players, brightness=7.0, attack=0.5, release=0.9, vibrato=0.22):
    """A string section: players with their own drift, vibrato and seat, blended by a wooden body."""
    f0 = hertz(note)
    t = np.arange(round((seconds + release) * RATE)) / RATE
    table = string_table(min(brightness, 11000.0 / f0))
    knots = np.linspace(0.0, t[-1], max(4, int(t[-1] * 3)))
    out = np.zeros((len(t), 2))
    for player in range(players):
        drift = np.interp(t, knots, rng.normal(0.0, 0.035, len(knots))) + rng.normal(0.0, 0.05)
        rate = rng.uniform(4.8, 5.9)
        sway = vibrato * np.clip((t - 0.35) / 0.9, 0.0, 1.0) * np.sin(2 * np.pi * (rate * t + rng.random()))
        phase = np.cumsum(f0 * 2 ** ((drift + sway) / 12.0)) / RATE + rng.random()
        tone = np.interp((phase % 1.0) * 4096, np.arange(4097), np.append(table, table[0]))
        bow = 1.0 + np.interp(t, knots, rng.normal(0.0, 0.08, len(knots)))
        seat = 0.0 if players == 1 else -0.75 + 1.5 * player / (players - 1)
        out += panned(tone * bow, seat)

    rise = np.clip(t / attack, 0.0, 1.0)
    fall = np.clip((seconds + release - t) / release, 0.0, 1.0)
    envelope = np.sin(0.5 * np.pi * rise) ** 2 * np.sin(0.5 * np.pi * fall) ** 2

    def body(f):
        wood = sum(g * np.exp(-0.5 * ((f - c) / w) ** 2)
                   for c, w, g in ((290, 70, 0.7), (520, 120, 0.5), (1150, 260, 0.35), (2600, 700, 0.3)))
        return (0.65 + wood) * band(70.0, 5200.0)(f)

    return shape_spectrum(out, body) * envelope[:, None] / np.sqrt(players) * 0.3


def struck_modes(note, seconds, modes, attack=0.002):
    """Decaying modes of a struck bar or bell, each given as (frequency ratio, level, decay seconds)."""
    t = np.arange(round(seconds * RATE)) / RATE
    f0 = hertz(note)
    out = sum(level * np.exp(-t / decay) * np.sin(2 * np.pi * f0 * ratio * t)
              for ratio, level, decay in modes if f0 * ratio < 0.45 * RATE)
    return out * np.minimum(t / attack, 1.0) * np.minimum((seconds - t) / 0.05, 1.0)


def glockenspiel(note):
    """A small steel bar struck by a soft mallet."""
    return struck_modes(note, 3.0, ((1.0, 0.5, 0.9), (2.003, 0.10, 0.6), (4.02, 0.16, 0.28), (9.1, 0.03, 0.06)))


def glass(note):
    """A thin glass bell whose close pairs of modes beat slowly."""
    return struck_modes(note, 6.0, ((1.0, 0.40, 1.9), (1.0035, 0.30, 1.7), (2.71, 0.13, 0.9), (2.722, 0.10, 0.8),
                                    (5.18, 0.05, 0.35), (8.4, 0.02, 0.12)), 0.004)


def upright_bass(rng, note, velocity, held):
    """A plucked double bass: a long, dark string stopped by the left hand."""
    return 1.5 * plucked(rng, note, velocity, held, 2.4, 620.0, 0.27)


def box_drum(rng, slap):
    """A cajon: a deep thump from the middle of the plate, or a dry slap near its edge."""
    if slap:
        modes = ((1.0, .30, .035), (1.63, .30, .028), (2.41, .26, .02), (3.9, .22, .014), (6.3, .2, .009), (9.8, .14, .006))
        return struck_modes(54 + rng.uniform(-0.6, 0.6), 0.3, modes, 0.0008)

    t = np.arange(round(0.5 * RATE)) / RATE
    phase = 2 * np.pi * np.cumsum(68.0 + 34.0 * np.exp(-t / 0.02)) / RATE
    thump = np.sin(phase) * np.minimum(t / 0.002, 1.0) * np.exp(-t / 0.09) * np.minimum((0.5 - t) / 0.05, 1.0)
    return thump + 0.35 * struck_modes(47, 0.5, ((1.0, .5, .03), (2.2, .3, .015), (4.7, .2, .007)), 0.001)


def wood_tap():
    """A fingertip on a wooden box."""
    return struck_modes(61, 0.4, ((1.0, 0.6, 0.05), (1.71, 0.3, 0.035), (2.9, 0.12, 0.02)), 0.0015)


def hall(rng, seconds=2.8):
    """A stereo impulse response: sparse early reflections, then a tail that loses its treble first."""
    count = round(seconds * 1.3 * RATE)
    t = np.arange(count) / RATE
    tail = np.zeros((count, 2))
    for low, high, decay in ((80, 300, 1.0), (300, 1000, 0.92), (1000, 3000, 0.7), (3000, 9000, 0.4)):
        noise = shape_spectrum(rng.standard_normal((count, 2)), band(low, high))
        tail += noise * np.exp(-6.9 * t / (seconds * decay))[:, None]

    tail *= np.clip((t - 0.018) / 0.05, 0.0, 1.0)[:, None]
    tail /= np.sqrt(np.sum(tail ** 2, axis=0))
    for _ in range(14):
        delay = rng.uniform(0.012, 0.075)
        tail[round(delay * RATE), rng.integers(2)] += 0.22 * np.exp(-delay / 0.05) * rng.choice((-1.0, 1.0))

    return tail


def in_room(dry, response, wet):
    """Adds the room to a stereo loop. The convolution is circular, so the tail crosses the seam."""
    padded = np.zeros_like(dry)
    padded[:len(response)] = response
    return dry + wet * np.fft.irfft(np.fft.rfft(dry, axis=0) * np.fft.rfft(padded, axis=0), len(dry), axis=0)


def mastered(signal, peak):
    """Rounds off the highest peaks and sets the level of the loudest one."""
    scale = np.quantile(np.abs(signal), 0.9995)
    rounded = np.tanh(0.8 * signal / scale)
    return rounded * peak / np.abs(rounded).max()
