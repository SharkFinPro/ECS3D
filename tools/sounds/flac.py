"""A small lossless FLAC writer for 16-bit audio, so the generator needs no encoder installed."""

import hashlib

import numpy as np

BLOCK_SIZE = 4096
MAX_LPC_ORDER = 12
COEFFICIENT_BITS = 14
RATE_CODES = {22050: 6, 24000: 7, 32000: 8, 44100: 9, 48000: 10}


def crc_table(polynomial, width):
    """The byte-wise lookup table of a most-significant-bit-first CRC."""
    top, mask = 1 << (width - 1), (1 << width) - 1
    table = []
    for value in range(256):
        crc = value << (width - 8)
        for _ in range(8):
            crc = ((crc << 1) ^ polynomial if crc & top else crc << 1) & mask
        table.append(crc)

    return table


CRC8 = crc_table(0x07, 8)
CRC16 = crc_table(0x8005, 16)


def crc8(data):
    """The checksum of a frame header."""
    crc = 0
    for byte in data:
        crc = CRC8[crc ^ byte]

    return crc


def crc16(data):
    """The checksum of a whole frame."""
    crc = 0
    for byte in data:
        crc = ((crc << 8) & 0xFFFF) ^ CRC16[(crc >> 8) ^ byte]

    return crc


def bits_of(values, width):
    """Fixed-width two's complement values as an array of bits."""
    values = np.atleast_1d(np.asarray(values, dtype=np.int64))
    shifts = np.arange(width - 1, -1, -1)
    return ((values[:, None] >> shifts) & 1).astype(np.uint8).ravel()


def rice_bits(values, parameter):
    """Rice codes: the quotient in unary, a one, then the low bits."""
    quotients = values >> parameter
    ends = np.cumsum(quotients + 1 + parameter)
    out = np.zeros(int(ends[-1]), dtype=np.uint8)
    markers = ends - parameter - 1
    out[markers] = 1
    for bit in range(parameter):
        out[markers + 1 + bit] = (values >> (parameter - 1 - bit)) & 1

    return out


def residual_bits(residual, order, block):
    """The residual section, split into the partitions that take the fewest bits."""
    folded = np.where(residual >= 0, 2 * residual, -2 * residual - 1)
    parameters = np.arange(15)
    best = None
    for partition_order in range(7):
        size = block >> partition_order
        if block % (1 << partition_order) or size <= order:
            break

        edges = np.concatenate([[0], np.arange(1, (1 << partition_order) + 1) * size - order])
        parts = [folded[a:b] for a, b in zip(edges[:-1], edges[1:])]
        costs = np.array([[int((p >> k).sum()) + len(p) * (k + 1) for k in parameters] for p in parts])
        total = int(costs.min(axis=1).sum()) + 4 * len(parts)
        if best is None or total < best[0]:
            best = (total, partition_order, parts, costs.argmin(axis=1))

    _, partition_order, parts, chosen = best
    out = [bits_of(0, 2), bits_of(partition_order, 4)]
    for part, parameter in zip(parts, chosen):
        out += [bits_of(parameter, 4), rice_bits(part, int(parameter))]

    return np.concatenate(out)


def predictor(samples):
    """Quantized linear prediction coefficients and their shift, or None for a block that has no use for them."""
    windowed = samples * np.hanning(len(samples))
    spectrum = np.abs(np.fft.rfft(windowed, 2 * len(samples))) ** 2
    correlation = np.fft.irfft(spectrum)[:MAX_LPC_ORDER + 1]
    if correlation[0] < 1.0:
        return None

    lags = np.abs(np.subtract.outer(np.arange(MAX_LPC_ORDER), np.arange(MAX_LPC_ORDER)))
    matrix = correlation[lags] + np.eye(MAX_LPC_ORDER) * correlation[0] * 1e-9
    coefficients = np.linalg.solve(matrix, correlation[1:])
    limit = (1 << (COEFFICIENT_BITS - 1)) - 1
    shift = int(np.clip(np.floor(np.log2(limit / np.abs(coefficients).max())), 0, 15))
    quantized = np.clip(np.round(coefficients * (1 << shift)), -limit, limit).astype(np.int64)
    return quantized, shift


def subframe(samples, width):
    """One channel of one block, as whichever of constant, linear prediction and verbatim is the smallest."""
    if np.all(samples == samples[0]):
        return np.concatenate([bits_of(0, 8), bits_of(samples[0], width)])

    verbatim = np.concatenate([bits_of(1 << 1, 8), bits_of(samples, width)])
    model = predictor(samples) if len(samples) > 4 * MAX_LPC_ORDER else None
    if model is None:
        return verbatim

    coefficients, shift = model
    predicted = np.convolve(samples, coefficients)[MAX_LPC_ORDER - 1:len(samples) - 1] >> shift
    coded = np.concatenate([
        bits_of((32 + MAX_LPC_ORDER - 1) << 1, 8), bits_of(samples[:MAX_LPC_ORDER], width),
        bits_of(COEFFICIENT_BITS - 1, 4), bits_of(shift, 5), bits_of(coefficients, COEFFICIENT_BITS),
        residual_bits(samples[MAX_LPC_ORDER:] - predicted, MAX_LPC_ORDER, len(samples))])
    return min(verbatim, coded, key=len)


def frame(block, index, sample_rate):
    """One block of all channels with its header and checksums."""
    if block.shape[1] == 1:
        assignment, parts = 0, [subframe(block[:, 0], 16)]
    else:
        left, right = block[:, 0], block[:, 1]
        plain = [subframe(left, 16), subframe(right, 16)]
        middle_side = [subframe((left + right) >> 1, 16), subframe(left - right, 17)]
        assignment, parts = min((1, plain), (10, middle_side), key=lambda c: sum(map(len, c[1])))

    header = bytes([0xFF, 0xF8, (7 << 4) | RATE_CODES[sample_rate], (assignment << 4) | (4 << 1)])
    header += chr(index).encode("utf-8") + (len(block) - 1).to_bytes(2, "big")
    header += bytes([crc8(header)])
    data = header + np.packbits(np.concatenate(parts)).tobytes()
    return data + crc16(data).to_bytes(2, "big")


def write_flac(path, samples, sample_rate):
    """Writes samples in [-1, 1], shaped (frames,) or (frames, channels), as 16-bit FLAC."""
    pcm = np.round(np.clip(samples, -1.0, 1.0) * 32767).astype(np.int64)
    pcm = pcm.reshape(len(pcm), -1)
    frames = [frame(pcm[start:start + BLOCK_SIZE], index, sample_rate)
              for index, start in enumerate(range(0, len(pcm), BLOCK_SIZE))]

    stream = (sample_rate << 44) | ((pcm.shape[1] - 1) << 41) | (15 << 36) | len(pcm)
    info = BLOCK_SIZE.to_bytes(2, "big") * 2 + bytes(6) + stream.to_bytes(8, "big")
    info += hashlib.md5(pcm.astype("<i2").tobytes(), usedforsecurity=False).digest()
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"fLaC" + bytes([0x80]) + len(info).to_bytes(3, "big") + info + b"".join(frames))
