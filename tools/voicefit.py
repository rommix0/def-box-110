"""Python mirror of the Def Box 110 engine, used to fit voice constants to the reference WAVs.

Usage (from the repo root):  python -P tools/voicefit.py <voice>
Prints the fitted parameters; port them by hand into src/engine/Voices.cpp, then re-run
engine_tests, tools/mirror_check.py <voice> and tools/compare.py. Each mirror follows the C++
exactly (same noise register, oscillators, filters, normalisation), so a fit transfers sample for
sample; mirror_check.py proves it. Needs numpy and scipy.
Reference WAVs default to ../DR-110/samples_ref next to the repo (set DEFBOX_REF to override).
"""
import os
import sys

import numpy as np
from scipy.signal import butter, lfilter, sosfilt

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import compare as C  # noqa: E402

SR = 44100
REF = os.environ.get("DEFBOX_REF", os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "DR-110", "samples_ref"))


# ---------------------------------------------------------------- building blocks (Dsp.h)
def resonator(x, hz, tau_ms, sr=SR):
    r = np.exp(-1 / (tau_ms * 1e-3 * sr))
    return lfilter([1], [1, -2 * r * np.cos(2 * np.pi * min(hz, 0.45 * sr) / sr), r * r], x)


def biquad(x, kind, hz, q, sr=SR):
    w = 2 * np.pi * min(hz, 0.45 * sr) / sr
    c, al = np.cos(w), np.sin(w) / (2 * q)
    a0 = 1 + al
    if kind == "hp":
        b = [(1 + c) / 2 / a0, -(1 + c) / a0, (1 + c) / 2 / a0]
    elif kind == "lp":
        b = [(1 - c) / 2 / a0, (1 - c) / a0, (1 - c) / 2 / a0]
    else:
        b = [al / a0, 0, -al / a0]
    return lfilter(b, [1, -2 * c / a0, (1 - al) / a0], x)


def onepole_hp(x, tau_ms, sr=SR):
    rc = tau_ms * 1e-3
    a = rc / (rc + 1 / sr)
    return lfilter([a, -a], [1, -a], x)


def onepole_lp(x, hz, sr=SR):
    k = 1 - np.exp(-2 * np.pi * hz / sr)
    return lfilter([k], [1, -(1 - k)], x)


def norm(x):
    return x / (np.max(np.abs(x)) + 1e-12)


# ---------------------------------------------------------------- sources (Sources.h)
_BITS = {}


def register_bits(n):
    """Q18 after each of the first n clocks of the 18-bit register (taps 18/13, seed 0x3FFFF)."""
    if n not in _BITS:
        s, out = 0x3FFFF, np.empty(n, np.int8)
        for i in range(n):
            s = ((s << 1) | (((s >> 17) ^ (s >> 12)) & 1)) & 0x3FFFF
            out[i] = s >> 17
        _BITS[n] = out
    return _BITS[n]


def noise_source(n, clock_hz=80000.0, sr=SR):
    """NoiseSource::next() for n samples: +-1 steps at exact clock instants, polyBLEP, 1 sample latency."""
    inc = clock_hz / sr
    nclk = int(np.floor(n * inc))
    k = np.arange(1, nclk + 1)
    m = np.ceil(k / inc - 1e-9).astype(int)          # the call (1-based) in which clock k happens
    keep = m <= n
    k, m = k[keep], m[keep]
    lev = np.where(register_bits(len(k)) > 0, 1.0, -1.0)
    lev0 = 1.0                                         # Q18 of the seed
    h = np.diff(np.concatenate([[lev0], lev]))
    x = m - k / inc                                    # samples since the edge
    # level after call j: that of the last clock with m <= j
    L = np.concatenate([[lev0], lev])[np.searchsorted(m, np.arange(n + 1), side="right")]
    now = np.zeros(n + 1)
    np.add.at(now, m, -h * 0.5 * (1 - x) ** 2)
    A = np.zeros(n + 1)
    np.add.at(A, m, h * 0.5 * x * x)
    H = L + now
    H[0] = lev0
    return H[:n] + A[1:n + 1]


def square(n, period_ms, phase0, sr=SR):
    """SquareOsc: odd harmonics up to min(20 kHz, 0.45 sr)."""
    f0 = 1000.0 / period_ms
    kmax = max(1, int(min(20000.0, 0.45 * sr) / f0))
    ph = (phase0 - np.floor(phase0) + f0 / sr * np.arange(n)) % 1.0
    out = np.zeros(n)
    for k in range(1, kmax + 1, 2):
        out += np.sin(2 * np.pi * k * ph) / k
    return 4 / np.pi * out


SOURCE_DEFAULTS = dict(periods=(0.88, 1.26, 3.28, 2.25), noise_hz=80000.0,
                       hat_bp=(7200.0, 6.1), hat_hp=7234.0, cym_bp=(3480.0, 6.1), cym_hp=2192.0,
                       hat_mix=(1, 1, 1, 1, 0.303), cym_mix=(1, 1, 1, 1, 0.303))
_SRC = {}


def sources(n, sr=SR, **kw):
    """Sources::next() for n samples -> (hat, cym, noise). Cached per parameter set."""
    p = dict(SOURCE_DEFAULTS, **kw)
    key = (n, sr, repr(sorted(p.items())))
    if key not in _SRC:
        o = [square(n, ms, 0.25 * i, sr) for i, ms in enumerate(p["periods"])]
        o.append(noise_source(n, p["noise_hz"], sr))
        hat = sum(np.float32(w) * s for w, s in zip(p["hat_mix"], o))
        cym = sum(np.float32(w) * s for w, s in zip(p["cym_mix"], o))
        hat = biquad(onepole_hp(hat, 1000 / (2 * np.pi * p["hat_hp"]), sr), "bp", *p["hat_bp"], sr=sr)
        cym = biquad(onepole_hp(cym, 1000 / (2 * np.pi * p["cym_hp"]), sr), "bp", *p["cym_bp"], sr=sr)
        if len(_SRC) > 8:
            _SRC.clear()
        _SRC[key] = (hat, cym, biquad(biquad(o[4], "lp", 18000.0, 0.7071, sr), "lp", 18000.0, 0.7071, sr))
    return _SRC[key]


# ---------------------------------------------------------------- voices (Voices.h)
LEVEL = 0.5


def pulse(n, sr=SR):
    """The CPU's 1 ms trigger pulse, high from sample 0 (pulseSamples)."""
    p = np.zeros(n)
    p[:int(np.floor(1e-3 * sr + 0.5))] = 1.0
    return p


def finish(parts, core_fn, drive, thump_mix, core_sign=1.0, level=LEVEL, sr=SR):
    """VoiceBase::finish after calibrate(): parts normalised, core normalised, soft clip, + thump."""
    n = int(0.4 * sr)
    pg = [1.0 / np.max(np.abs(p[:n])) if np.max(np.abs(p[:n])) > 0 else 0.0 for p in parts]
    core = core_fn(pg, parts)
    cg = 1.0 / max(np.max(np.abs(core[:n])), 1e-9)
    out = core_sign * np.tanh(drive * cg * core) / np.tanh(drive) + thump_mix * pg[0] * parts[0]
    return level / max(np.max(np.abs(out[:n])), 1e-9) * out


def edge_level(pul, rise):
    """Kick/snare thump source: -1 while the active-low pulse is low, rise - 1 after it ends."""
    lvl = -pul.copy()
    end = int(np.sum(pul))
    lvl[end:] = rise - 1.0
    return lvl


def sweep_resonator(x, hz, tau_ms, sweep, sweep_ms, sr=SR):
    """Kick ring: a resonator whose pitch starts at (1 + sweep) x hz and falls back with sweep_ms.
    Per sample, as the C++: while sweep > 1e-6, a1 = 2r cos(w (1 + sweep)), then sweep *= k."""
    r = np.exp(-1 / (tau_ms * 1e-3 * sr))
    w = 2 * np.pi * hz / sr
    k = np.exp(-1 / (sweep_ms * 1e-3 * sr))
    a1 = np.full(len(x), 2 * r * np.cos(w))
    j = np.arange(len(x))
    sw = sweep * k ** j
    live = sw > 1e-6
    a1[live] = 2 * r * np.cos(w * (1 + sw[live]))
    n_live = int(np.sum(live))
    if 0 < n_live < len(x):
        a1[n_live:] = a1[n_live - 1]               # a1 stays where the sweep stopped
    a2 = r * r
    y = np.empty(len(x))
    y1 = y2 = 0.0
    for i in range(len(x)):
        yy = x[i] + a1[i] * y1 - a2 * y2
        y2 = y1
        y1 = yy
        y[i] = yy
    return y


def kick(p, n=SR // 2, sr=SR):
    hz, tau, drive, thump_mix, shape_hz, thump_cap_ms, edge_lp_hz, rise, body_hz, body_tau, body_mix, sweep, sweep_ms = p
    pul = pulse(n, sr)
    s = onepole_lp(pul, shape_hz, sr)
    thump = onepole_hp(onepole_lp(edge_level(pul, rise), edge_lp_hz, sr), thump_cap_ms, sr)
    parts = [thump, sweep_resonator(s, hz, tau, sweep, sweep_ms, sr), resonator(s, body_hz, body_tau, sr)]
    return finish(parts, lambda g, q: g[1] * q[1] + body_mix * g[2] * q[2], drive, thump_mix, 1.0, sr=sr)


def hz_to_tau_ms(hz):
    return 1000.0 / (2 * np.pi * hz)


def snare(p, n=SR // 2, sr=SR):
    (hz, tone_tau, shape_hz, noise_tau, attack_ms, hp1_hz, hp2_hz, thump_cap_ms, edge_lp_hz,
     tone_mix, vca_g, drive, thump_mix, rise) = p
    pul = pulse(n, sr)
    thump = onepole_hp(onepole_lp(edge_level(pul, rise), edge_lp_hz, sr), thump_cap_ms, sr)
    tone = resonator(onepole_lp(pul, shape_hz, sr), hz, tone_tau, sr)
    env = np.float32(np.exp(-1 / (noise_tau * 1e-3 * sr))) ** np.arange(n, dtype=np.float64)
    a = onepole_lp(env, 1000 / (2 * np.pi * attack_ms), sr)
    vca = np.tanh(vca_g * a) / np.tanh(vca_g)
    nz = onepole_hp(onepole_hp(sources(n, sr)[2], hz_to_tau_ms(hp1_hz), sr), hz_to_tau_ms(hp2_hz), sr) * vca
    return finish([thump, tone, nz], lambda g, q: tone_mix * g[1] * q[1] + g[2] * q[2], drive, thump_mix, 1.0, sr=sr)


# The constants in Voices.cpp, in each mirror's parameter order. Keep in sync when porting a fit.
SHIPPED = {
    "bd": [50.372, 18.646, 0.6506, -0.19236, 368.48, 35.252, 5845.6, 3.5923, 288.71, 4.9952, -0.40993, 1.1047, 8.0571],
    "sd": [244.58, 9.339, 415.57, 26.141, 2.8118, 27.366, 1278.2, 16.308, 181.47, 1.6728, 0.39529, 0.10345, 0.20423, 1.7121],
}

# ---------------------------------------------------------------- mirrors checked by mirror_check.py
# name -> function returning the signal that engine_tests writes to build/renders/<name>.wav
MIRRORS = {
    "sources_hat": lambda: sources(SR // 2)[0],
    "sources_cym": lambda: sources(SR // 2)[1],
    "bd": lambda: kick(SHIPPED["bd"]),
    "sd": lambda: snare(SHIPPED["sd"]),
}

# ---------------------------------------------------------------- fitting
# voice -> (render function of a parameter vector, start parameters, compare.PAIRS key, extra loss)
VOICES = {}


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


_REFS = {}


def ref(key):
    """Reference measurements for a compare.PAIRS key (loaded on first use)."""
    if key not in _REFS:
        from scipy.io import wavfile
        fname, band = C.PAIRS[key]
        _, x = wavfile.read(os.path.join(REF, fname))
        x = x.astype(float)
        _REFS[key] = dict(m=measure_arr(x, band), env=band_env(x), atk=attack_env(x), x=x)
    return _REFS[key]


def loss(key, x, pitched=True):
    """The Def Box 55 loss: spectrum, decay, centroid, (pitch), band envelopes, attack shape, onset-to-peak."""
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
    return total, m


def fit(name, maxiter=60, popsize=8):
    fn, p0, keyloss = VOICES[name]
    p0 = np.array(p0, float)
    lo, hi = np.array([b[0] for b in BOUNDS[name]]), np.array([b[1] for b in BOUNDS[name]])

    def obj(z):
        try:
            return keyloss(fn(lo + z * (hi - lo)))
        except Exception:
            return 1e9

    from scipy.optimize import differential_evolution
    z0 = np.clip((p0 - lo) / (hi - lo), 0, 1)
    best = differential_evolution(obj, [(0, 1)] * len(p0), maxiter=maxiter, popsize=popsize, seed=0,
                                  tol=1e-4, polish=False, x0=z0)
    p = lo + best.x * (hi - lo)
    print(f"{name}: loss {best.fun:.3f} (start {obj(z0):.3f})")
    print("   params:", ", ".join(f"{v:.5g}" for v in p))
    edge = [i for i, (v, (a, b)) in enumerate(zip(p, BOUNDS[name])) if min(v - a, b - v) < 0.01 * (b - a)]
    if edge:
        print("   at a bound:", edge)
    report(name, fn(p))
    return p


def report(name, x):
    """Ours vs the recording, for each compare key the voice's render covers."""
    key = name if name in C.PAIRS else None
    if key is None:
        return
    m, r = measure_arr(x, C.PAIRS[key][1]), ref(key)["m"]
    print(f"   {key}: peak {m['peak']:.0f}/{r['peak']:.0f}  centroid {m['centroid']:.0f}/{r['centroid']:.0f}  "
          f"sd20 {m['sd20']:.1f}/{r['sd20']:.1f}  d40 {m['d40']:.1f}/{r['d40']:.1f}  "
          f"onset-pk {m['tpk']:.1f}/{r['tpk']:.1f}  band dist {C.band_dist(m, r):.1f} dB")


BOUNDS = {  # voice -> [(lo, hi), ...] per parameter; the start value must lie inside
    # hz (recording 50.47 +-4%), ring tau ms, drive, thump mix, shaping LP Hz, C46 coupling tau ms,
    # edge LP Hz, rise, body Hz, body tau ms, body mix, pitch sweep (x hz), sweep tau ms
    "bd": [(48.45, 52.49), (5, 60), (0.1, 4), (-1.5, 1.5), (5, 400), (0.2, 60), (300, 18000), (0.5, 4),
           (150, 400), (1, 60), (-1, 1), (0, 4), (0.5, 20)],
}
BOUNDS["sd"] = [  # tone Hz (238-258), tone tau, shape LP Hz, noise tau, attack ms, HP1 Hz, HP2 Hz,
    # thump cap ms, edge LP Hz, tone mix, VCA g, drive, thump mix, rise
    (238, 258), (2, 40), (20, 3000), (3, 60), (0.05, 3), (10, 4000), (300, 10000), (0.2, 60),
    (20, 18000), (-3, 3), (0.1, 5), (0.1, 4), (-1.5, 1.5), (0.5, 4)]
VOICES["bd"] = (kick, SHIPPED["bd"], lambda x: loss("bd", x)[0])
VOICES["sd"] = (snare, SHIPPED["sd"], lambda x: loss("sd", x)[0])

if __name__ == "__main__":
    for name in sys.argv[1:] or list(VOICES):
        fit(name)
