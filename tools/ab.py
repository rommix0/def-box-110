"""A/B listening files: the original, then ours, three times, peak-matched.

Usage: python -P tools/ab.py <voice> [<voice> ...]      (voices: bd sd ch oh cy cp)
Reads build/renders/<voice>.wav (from engine_tests) and the reference recording, and writes
build/ab/<voice>_ab.wav: original, 0.5 s gap, ours, 0.5 s gap, ... three times. Both are
peak-normalised to -1 dBFS. 44.1 kHz, 16-bit mono.
"""
import os
import sys

import numpy as np
from scipy.io import wavfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import compare as C  # noqa: E402

BUILD = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build")
PEAK = 10 ** (-1 / 20)


def load_norm(path):
    sr, x = wavfile.read(path)
    x = x.astype(float)
    if x.ndim > 1:
        x = x.mean(axis=1)
    if sr != C.SR:
        sys.exit(f"{path}: {sr} Hz, expected {C.SR}")
    o = max(0, int(np.argmax(np.abs(x) > 0.05 * np.abs(x).max())) - 44)  # start 1 ms before onset
    x = x[o:]
    return PEAK * x / np.abs(x).max()


def write(path, x):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    wavfile.write(path, C.SR, np.round(np.clip(x, -1, 1) * 32767).astype(np.int16))
    print("wrote", os.path.abspath(path))


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    gap = np.zeros(C.SR // 2)
    for voice in sys.argv[1:]:
        orig = load_norm(os.path.join(C.REF, C.PAIRS[voice][0]))
        ours = load_norm(os.path.join(BUILD, "renders", f"{voice}.wav"))
        write(os.path.join(BUILD, "ab", f"{voice}_ab.wav"), np.concatenate([orig, gap, ours, gap] * 3))


if __name__ == "__main__":
    main()
