"""Builds Resources/Impulses/impulses.pack, the Convolution card's impulse library, from licensed .wir files.

Usage (needs numpy, scipy, soundfile):
    python Tools/impulses/build_pack.py <folder with LX48L_x_*.wir> Resources/Impulses/impulses.pack

Each impulse listed in names.csv is read from its stereo .wir file (Waves IR: 40-byte header, then float32 frames),
resampled from 96 kHz to 48 kHz, trimmed where its tail falls 90 dB under its peak, normalised and stored as 16-bit
FLAC under its FLIPMATIK name. The pack is then scrambled with a keystream (same key and generator as
Source/ImpulsePack.cpp) so the impulses cannot be lifted out of the plug-in as plain audio files. This is
obfuscation, not strong encryption: the key ships inside the plug-in.

Pack layout before scrambling (all integers little-endian):
    "MLIR", u32 version (1), u32 count,
    count x { u16 name length, name (UTF-8), u32 offset, u32 size }   offsets are from the start of the pack
    FLAC streams
"""
import csv
import io
import pathlib
import struct
import sys

import numpy as np
import soundfile
from scipy.signal import resample_poly

KEY = 0x4D454C54_49524B31  # must match ImpulsePack.cpp
TARGET_RATE = 48000


def keystream(length, key=KEY):
    """xorshift64* bytes, 8 at a time."""
    state = key & 0xFFFFFFFFFFFFFFFF
    out = bytearray(length + 8)
    for i in range(0, length, 8):
        state ^= (state >> 12)
        state ^= (state << 25) & 0xFFFFFFFFFFFFFFFF
        state ^= (state >> 27)
        word = (state * 0x2545F4914F6CDD1D) & 0xFFFFFFFFFFFFFFFF
        out[i:i + 8] = word.to_bytes(8, 'little')
    return bytes(out[:length])


def read_wir(path):
    raw = path.read_bytes()
    if raw[:4] != b'wvIR' or raw[36:40] != b'data':
        raise ValueError(f'{path.name}: not a wvIR file')
    channels, = struct.unpack_from('<H', raw, 22)
    rate, = struct.unpack_from('<I', raw, 24)
    mask, = struct.unpack_from('<H', raw, 32)
    samples = np.frombuffer(raw[40:40 + (len(raw) - 40) // (4 * channels) * 4 * channels], dtype='<f4')
    frames = samples.reshape(-1, channels).astype(np.float64)
    if mask & 0x4 and channels > 1 and mask != 0x4:
        frames = frames[:, 1:]  # an extra mono channel comes first
    if frames.shape[1] != 2:
        raise ValueError(f'{path.name}: expected a stereo impulse, got {frames.shape[1]} channels')
    if not np.all(np.isfinite(frames)):
        raise ValueError(f'{path.name}: contains non-finite samples')
    return frames, rate


def prepare(frames, rate):
    if rate != TARGET_RATE:
        frames = resample_poly(frames, TARGET_RATE, rate, axis=0)
    envelope = np.max(np.abs(frames), axis=1)
    peak = envelope.max()
    above = np.nonzero(envelope > peak * 10 ** (-90 / 20))[0]
    end = min(len(frames), above[-1] + 1 + TARGET_RATE // 100)
    frames = frames[:end] / peak * .89
    fade = min(end, TARGET_RATE // 100)
    frames[-fade:] *= np.linspace(1, 0, fade)[:, None]
    return frames


def flac(frames):
    buffer = io.BytesIO()
    soundfile.write(buffer, frames, TARGET_RATE, format='FLAC', subtype='PCM_16')
    return buffer.getvalue()


def main():
    source, output = pathlib.Path(sys.argv[1]), pathlib.Path(sys.argv[2])
    rows = list(csv.DictReader(open(pathlib.Path(__file__).with_name('names.csv'), encoding='utf-8')))
    names = [row['name'] for row in rows]
    if len(set(names)) != len(names):
        raise ValueError('names.csv has duplicate names')
    files = {p.name.lower(): p for p in source.glob('*.wir')}
    entries = []
    for row in rows:
        path = files.get(f"lx48l_x_{row['source']}.wir".lower())
        if path is None:
            raise FileNotFoundError(f"no stereo .wir for {row['source']}")
        frames, rate = read_wir(path)
        blob = flac(prepare(frames, rate))
        entries.append((row['name'], blob))
        print(f"{row['name']:<26} {len(blob) / 1e3:8.0f} kB")

    offset = 12 + sum(2 + len(name.encode()) + 8 for name, _ in entries)
    table = b''
    for name, blob in entries:
        table += struct.pack('<H', len(name.encode())) + name.encode() + struct.pack('<II', offset, len(blob))
        offset += len(blob)
    pack = b'MLIR' + struct.pack('<II', 1, len(entries)) + table + b''.join(blob for _, blob in entries)
    scrambled = bytes(a ^ b for a, b in zip(pack, keystream(len(pack))))
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_bytes(scrambled)
    print(f'{len(entries)} impulses, {len(scrambled) / 1e6:.1f} MB -> {output}')


if __name__ == '__main__':
    main()
