"""Band-by-band difference, ours minus the original, per voice (1/3 octave, each normalised to its loudest band),
plus the first 5 ms's energy above 2 kHz (the attack click).

Usage: python -P tools/bands.py <renders_dir> [voice ...]      (default: all six)
"""
import os
import sys

import numpy as np
from scipy.signal import butter, sosfilt

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import compare as C  # noqa: E402


def click_db(x, sr):
    """Energy above 2 kHz in the first 5 ms after onset, relative to the whole first 50 ms (dB)."""
    hp = sosfilt(butter(4, 2000, "high", fs=sr, output="sos"), x)
    a = np.sum(hp[: int(0.005 * sr)] ** 2)
    return 10 * np.log10(a / (np.sum(x[: int(0.05 * sr)] ** 2) + 1e-20) + 1e-20)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    renders = sys.argv[1]
    voices = sys.argv[2:] or list(C.PAIRS)
    centres = 1000.0 * 2.0 ** (np.arange(-14, 13) / 3.0)
    centres = centres[(centres >= 50) & (centres <= 16000)]
    print("band Hz  " + " ".join(f"{c:>6.0f}" for c in centres))
    for v in voices:
        fname, band = C.PAIRS[v]
        sr, ours = C.load(os.path.join(renders, f"{v}.wav"))
        _, ref = C.load(os.path.join(C.REF, fname))
        a, b = C.measure_x(ours, sr, band)["bands"], C.measure_x(ref, sr, band)["bands"]
        print(f"{v:8s} " + " ".join(f"{d:+6.1f}" for d in a - b)
              + f"   click {click_db(ours, sr):+.1f} / {click_db(ref, sr):+.1f} dB")


if __name__ == "__main__":
    main()
