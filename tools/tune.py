"""Tune the simulated voices' part values, within tolerance, against the reference recordings.

Usage (from the repo root, after building voicesim):
    python -P tools/tune.py <voice> [--maxiter N] [--popsize N]
    python -P tools/tune.py --selftest
Runs differential evolution over TUNABLE[voice] (qualified parts with their allowed range), rendering each
candidate with build/Release/voicesim (the real C++ engine: there is no Python twin of the solver) and scoring
it with the Def Box 55 loss: 1/3-octave spectrum, -20/-40 dB decay, centroid, pitch, band envelopes, attack
shape, onset-to-peak. Prints the best set as netlist lines, each with its drawn value.
Reference WAVs default to ../DR-110/samples_ref next to the repo (set DEFBOX_REF to override).
"""
import os
import subprocess
import sys
import tempfile

import numpy as np
from scipy.io import wavfile
from scipy.signal import butter, sosfilt

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import compare as C  # noqa: E402

SR, REF = C.SR, C.REF
VOICESIM = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "Release",
                        "voicesim.exe" if os.name == "nt" else "voicesim")
SECONDS = {"bd": 0.5, "sd": 0.5, "ch": 0.5, "oh": 1.5, "cy": 2.0, "cp": 0.5}

# voice -> [(qualified part, lo, hi), ...]. Filled in after the user's listening round, inside the tolerance
# rules: resistors +-5%, film caps +-5-10%, electrolytics +-20%, beta 70-400 (or the drawing's or datasheet's grade,
# e.g. 2SC2603F 90-800), values the schematic doesn't give in a range written next to them. Example: "bd": [("bd.Q10", 150, 600)].
TUNABLE = {}


def render(voice, parts, seconds=None):
    """Renders voice with parts {qualified name: value}; returns float samples at 44.1 kHz."""
    with tempfile.TemporaryDirectory() as d:
        out = os.path.join(d, "x.wav")
        args = [VOICESIM, voice, str(seconds or SECONDS.get(voice, 1.0)), out] + [f"{k}={v:.6g}" for k, v in parts.items()]
        r = subprocess.run(args, capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(r.stderr.strip())
        _, x = wavfile.read(out)
    return x.astype(np.float64)


def norm(x):
    return x / (np.max(np.abs(x)) + 1e-12)


def to16(x):
    return np.round(np.clip(norm(x), -1, 1) * 32767) / 32767  # the 16-bit path of the WAV renders


def measure_arr(x, band):
    x = to16(x)
    onset = int(np.argmax(np.abs(x) > 0.05))
    return C.measure_x(x[onset:], SR, band)


TBANDS = [butter(4, 150, "low", fs=SR, output="sos"), butter(4, [150, 400], "band", fs=SR, output="sos"),
          butter(4, [400, 1000], "band", fs=SR, output="sos"), butter(4, [1000, 4000], "band", fs=SR, output="sos"),
          butter(4, [4000, 9000], "band", fs=SR, output="sos"), butter(4, 9000, "high", fs=SR, output="sos")]
TWIN = [(0, 5), (5, 10), (10, 20), (20, 40), (40, 80)]
HP20 = butter(2, 20, "high", fs=SR, output="sos")


def band_env(x):
    """Band levels (dB) over the first 80 ms in five windows, plus 5 ms broadband RMS over 150 ms."""
    x = to16(x)
    o = int(np.argmax(np.abs(x) > 0.05))
    x = sosfilt(HP20, x[max(0, o - 20):])
    n = int(0.005 * SR)
    out = [max(-60.0, 20 * np.log10(np.sqrt(np.mean(x[i:i + n] ** 2)) + 1e-9)) for i in range(0, int(0.15 * SR), n)]
    for sos in TBANDS:
        y = sosfilt(sos, x)
        out += [max(-60.0, 20 * np.log10(np.sqrt(np.mean(y[int(a * 44.1):int(b * 44.1)] ** 2)) + 1e-9)) for a, b in TWIN]
    return np.array(out)


def attack_env(x):
    """1 ms broadband RMS (dB) over the first 16 ms."""
    x = to16(x)
    o = int(np.argmax(np.abs(x) > 0.05))
    x = x[max(0, o - 44):]
    return np.array([max(-60.0, 20 * np.log10(np.sqrt(np.mean(x[i:i + 44] ** 2)) + 1e-9)) for i in range(0, 44 * 16, 44)])


def burst_env(x):
    """1 ms broadband RMS (dB) over the first 30 ms (the clap's three bursts)."""
    x = to16(x)
    o = int(np.argmax(np.abs(x) > 0.05))
    x = x[max(0, o - 44):]
    return np.array([max(-60.0, 20 * np.log10(np.sqrt(np.mean(x[i:i + 44] ** 2)) + 1e-9)) for i in range(0, 44 * 31, 44)])


_REFS = {}


def ref(key):
    """Reference measurements for a compare.PAIRS key (loaded on first use)."""
    if key not in _REFS:
        fname, band = C.PAIRS[key]
        _, x = wavfile.read(os.path.join(REF, fname))
        x = x.astype(float)
        _REFS[key] = dict(m=measure_arr(x, band), env=band_env(x), atk=attack_env(x), burst=burst_env(x), x=x)
    return _REFS[key]


def loss(key, x, pitched=True):
    """The Def Box 55 loss: spectrum, decay, centroid, (pitch), band envelopes, attack shape, onset-to-peak;
    for the clap also its burst envelope."""
    band = C.PAIRS[key][1]
    r = ref(key)
    m, rm = measure_arr(x, band), r["m"]
    total = C.band_dist(m, rm)
    total += 10 * (abs(m["sd20"] - rm["sd20"]) / rm["sd20"] + 0.5 * abs(m["d40"] - rm["d40"]) / rm["d40"])
    total += 10 * abs(m["centroid"] - rm["centroid"]) / rm["centroid"]
    if pitched:
        total += 40 * abs(m["peak"] - rm["peak"]) / rm["peak"]
    total += 1.5 * np.sqrt(np.mean((band_env(x) - r["env"]) ** 2))
    total += 1.5 * np.sqrt(np.mean((attack_env(x) - r["atk"]) ** 2))
    total += 3.0 * abs(m["tpk"] - rm["tpk"])
    if key == "cp":
        total += 1.5 * np.sqrt(np.mean((burst_env(x) - r["burst"]) ** 2))
    return total, m


def tune(voice, maxiter=30, popsize=6):
    from scipy.optimize import differential_evolution
    spec = TUNABLE.get(voice)
    if not spec:
        sys.exit(f"TUNABLE has no entry for {voice}: fill it in (see the comment above TUNABLE)")
    lo, hi = np.array([s[1] for s in spec]), np.array([s[2] for s in spec])
    pitched = voice in ("bd", "sd")

    def parts(z):
        return {name: float(v) for (name, _, _), v in zip(spec, lo + z * (hi - lo))}

    def obj(z):
        try:
            v, _ = loss(voice, render(voice, parts(z)), pitched)
        except Exception:
            return 1e9
        return float(v) if np.isfinite(v) else 1e9

    best = differential_evolution(obj, [(0, 1)] * len(spec), maxiter=maxiter, popsize=popsize, seed=0, tol=1e-4, polish=False)
    print(f"{voice}: loss {best.fun:.3f}")
    for name, value in parts(best.x).items():
        print(f"   {name} = {value:.5g}")
    return parts(best.x)


def selftest():
    a = render("bd", {"bd.R86": 15e3})
    b = render("bd", {"bd.R86": 15.75e3})
    assert len(a) > 0 and len(b) > 0, "renders exist"
    assert abs(np.max(np.abs(a)) - np.max(np.abs(b))) > 1e-9, "a part change changes the render"
    v, _ = loss("bd", a)
    assert np.isfinite(v), "loss is finite"
    print("SELFTEST OK")


def main():
    if len(sys.argv) >= 2 and sys.argv[1] == "--selftest":
        return selftest()
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    args = sys.argv[2:]
    opt = {"maxiter": 30, "popsize": 6}
    for i in range(0, len(args) - 1, 2):
        opt[args[i].lstrip("-")] = int(args[i + 1])
    tune(sys.argv[1], opt["maxiter"], opt["popsize"])


if __name__ == "__main__":
    main()
