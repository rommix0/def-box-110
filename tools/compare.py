"""Compare rendered Def Box 110 hits with the reference recordings.

Usage: python -P tools/compare.py <renders_dir> <reference_dir>
Renders come from engine_tests (build/renders/*.wav); references are DR110*.WAV.
Voices without a render yet are skipped.
"""
import os
import sys
from pathlib import Path

import numpy as np
from scipy.io import wavfile

SR = 44100
REF = os.environ.get("DEFBOX_REF", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "DR-110", "samples_ref"))

PAIRS = {  # render name -> (reference file, tonal band Hz)
    "bd": ("DR110KIK.WAV", (40, 200)),
    "sd": ("DR110SNR.WAV", (150, 400)),
    "ch": ("DR110CHT.WAV", (4000, 12000)),
    "oh": ("DR110OHT.WAV", (4000, 12000)),
    "cy": ("DR110CYM.WAV", (2000, 12000)),
    "cp": ("DR110CLP.WAV", (500, 2000)),
}


def load(path):
    sr, x = wavfile.read(path)
    x = x.astype(np.float64)
    if x.ndim > 1:
        x = x.mean(axis=1)
    x /= np.max(np.abs(x)) or 1.0
    onset = int(np.argmax(np.abs(x) > 0.05))
    return sr, x[onset:]


def decay_ms(x, sr, db):
    above = np.nonzero(np.abs(x) > 10 ** (db / 20))[0]
    return 1000.0 * above[-1] / sr if len(above) else 0.0


def trailing_rms(x, sr, ms):
    """RMS over the last `ms` milliseconds at every sample (the C++ tests' envelope)."""
    n = max(1, int(ms * 1e-3 * sr))
    c = np.concatenate([[0.0], np.cumsum(x * x)])
    i = np.arange(len(x))
    return np.sqrt(np.maximum(0.0, c[i + 1] - c[np.maximum(0, i + 1 - n)]) / n)


def smoothed_decay_ms(x, sr, db=-20.0):
    """Onset (x starts at onset) to the last point a 5 ms RMS is above db of its maximum."""
    e = trailing_rms(x, sr, 5)
    above = np.nonzero(e > e.max() * 10 ** (db / 20))[0]
    return 1000.0 * above[-1] / sr if len(above) else 0.0


def onset_to_peak_ms(x, sr):
    """Maximum of a 1 ms trailing RMS within 50 ms of onset."""
    e = trailing_rms(x[: int(0.05 * sr)], sr, 1)
    return 1000.0 * int(np.argmax(e)) / sr


def spectrum(x, sr):
    n = 1 << 16
    mag = np.abs(np.fft.rfft(x * np.hanning(len(x)), n))
    return np.fft.rfftfreq(n, 1 / sr), mag


def third_octave_db(freqs, mag):
    centres = 1000.0 * 2.0 ** (np.arange(-14, 13) / 3.0)  # ~62 Hz .. 16 kHz
    centres = centres[(centres >= 50) & (centres <= 16000)]
    levels = []
    for c in centres:
        band = (freqs >= c / 2 ** (1 / 6)) & (freqs < c * 2 ** (1 / 6))
        levels.append(10 * np.log10(np.sum(mag[band] ** 2) + 1e-20))
    levels = np.array(levels)
    return levels - levels.max()


def measure_x(x, sr, band):
    """x: normalised, starting at onset."""
    freqs, mag = spectrum(x, sr)
    in_band = (freqs >= band[0]) & (freqs <= band[1])
    return {
        "peak": freqs[in_band][np.argmax(mag[in_band])],
        "centroid": float(np.sum(freqs * mag) / np.sum(mag)),
        "d20": decay_ms(x, sr, -20),
        "d40": decay_ms(x, sr, -40),
        "sd20": smoothed_decay_ms(x, sr),
        "tpk": onset_to_peak_ms(x, sr),
        "bands": third_octave_db(freqs, mag),
    }


def measure(path, band):
    sr, x = load(path)
    return measure_x(x, sr, band)


def band_dist(a, b):
    return float(np.sqrt(np.mean((np.maximum(a["bands"], -60) - np.maximum(b["bands"], -60)) ** 2)))


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    renders, refs = Path(sys.argv[1]), Path(sys.argv[2])
    print(f"{'voice':5} {'peak Hz':>15} {'centroid Hz':>15} {'-20dB ms':>13} {'-40dB ms':>13} "
          f"{'smooth-20 ms':>13} {'onset-pk ms':>11} {'band dist dB':>12}")
    print(f"{'':5} {'ours / ref':>15} {'ours / ref':>15} {'ours / ref':>13} {'ours / ref':>13} {'ours / ref':>13} {'ours / ref':>11}")
    for name, (ref_name, band) in PAIRS.items():
        if not (renders / f"{name}.wav").exists():
            print(f"{name:5} (no render yet)")
            continue
        ours, ref = measure(renders / f"{name}.wav", band), measure(refs / ref_name, band)
        print(f"{name:5} {ours['peak']:7.0f}/{ref['peak']:<7.0f} {ours['centroid']:7.0f}/{ref['centroid']:<7.0f} "
              f"{ours['d20']:6.1f}/{ref['d20']:<6.1f} {ours['d40']:6.1f}/{ref['d40']:<6.1f} "
              f"{ours['sd20']:6.1f}/{ref['sd20']:<6.1f} {ours['tpk']:5.1f}/{ref['tpk']:<5.1f} {band_dist(ours, ref):12.1f}")


if __name__ == "__main__":
    main()
