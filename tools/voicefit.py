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


def bandpass_matched(x, hz, q, sr=SR):
    """Biquad::bandpassMatched: matched poles, numerator matched to the analog magnitude."""
    w0 = 2 * np.pi * min(hz, 0.45 * sr) / sr
    z = 1 / (2 * q)
    e = np.exp(-z * w0)
    d1 = 2 * e * (np.cos(np.sqrt(1 - z * z) * w0) if z <= 1 else np.cosh(np.sqrt(z * z - 1) * w0))
    c1, c2 = -d1, e * e
    A0, A1, A2 = (1 + c1 + c2) ** 2, (1 - c1 + c2) ** 2, -4 * c2
    p1 = np.sin(w0 / 2) ** 2
    p0 = 1 - p1
    p2 = 4 * p0 * p1
    xn = (sr / 2) / hz
    hn = (xn / q) ** 2 / ((1 - xn * xn) ** 2 + (xn / q) ** 2)
    B1 = A1 * hn
    B2 = (A0 * p0 + A1 * p1 + A2 * p2 - B1 * p1) / p2
    r, h = np.sqrt(max(0.0, B1 / 4 + B2)), np.sqrt(B1) / 2
    b0, b2 = np.float32((h + r) / 2), np.float32((h - r) / 2)
    b1 = -(b0 + b2)
    return lfilter([b0, b1, b2], [1, np.float32(c1), np.float32(c2)], x)


def onepole_hp(x, tau_ms, sr=SR):
    """OnePoleHP: matched pole; zero-branch gain g matches the analog magnitude at Nyquist."""
    a = np.exp(-1 / (tau_ms * 1e-3 * sr))
    xn = np.pi * sr * tau_ms * 1e-3
    g = np.float32(xn / np.sqrt(1 + xn * xn) * (1 + a) / 2)
    a = np.float32(a)
    return lfilter([g, -g], [1, -a], x)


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
    """NoiseSource::next() for n samples: the register on a 2-ticks-per-clock grid, low-passed at 16 kHz
    there (noise_lp), read at the host rate by linear interpolation (one tick of latency)."""
    grid = 2.0 * clock_hz
    step = grid / sr
    m = np.arange(1, n + 1)
    t = np.floor(m * step).astype(int)            # ticks done after call m
    frac = m * step - t
    J = int(t[-1]) + 1
    nclk = J // 2 + 1
    lev_k = np.concatenate([[1.0], np.where(register_bits(nclk) > 0, 1.0, -1.0)])  # level after k clocks
    j = np.arange(1, J + 1)
    y = noise_lp(lev_k[j // 2], grid)              # output after tick j
    yfull = np.concatenate([[0.0], y])             # yfull[j]: after tick j (0 before any tick)
    cur = yfull[t]
    prev = np.where(t >= 1, yfull[np.maximum(t - 1, 0)], 0.0)
    return prev + (cur - prev) * frac


def noise_lp(x, sr):
    """NoiseSource's 16 kHz 8th-order Butterworth (four RBJ low-passes), run on its internal grid."""
    for q in (0.50980, 0.60134, 0.89998, 2.56292):
        x = biquad(x, "lp", 16000.0, q, sr)
    return x


def square(n, period_ms, phase0, sr=SR):
    """SquareOsc: odd harmonics up to min(20 kHz, 0.45 sr)."""
    f0 = 1000.0 / period_ms
    kmax = max(1, int(min(20000.0, 0.45 * sr) / f0))
    ph = (phase0 - np.floor(phase0) + f0 / sr * np.arange(n)) % 1.0
    out = np.zeros(n)
    for k in range(1, kmax + 1, 2):
        out += np.sin(2 * np.pi * k * ph) / k
    return 4 / np.pi * out


SOURCE_DEFAULTS = dict(periods=(0.8974, 1.2670, 3.3417, 2.1028), noise_hz=80000.0,
                       hat_bp=(7840.8, 0.74203), hat_hp=7234.0, cym_bp=(3697.2, 1.6066), cym_hp=2192.0,
                       hat_mix=(1, 1, 1, 1, 2.5017), cym_mix=(1, 1, 1, 1, 2.5017))
_RAW = {}


def _cached(key, make):
    if key not in _RAW:
        if len(_RAW) > 24:
            _RAW.clear()
        _RAW[key] = make()
    return _RAW[key]


def source_parts(n, sr, periods, noise_hz):
    """The four oscillators and the register noise (each cached: the slow part)."""
    o = [_cached(("sq", n, sr, ms, i), lambda ms=ms, i=i: square(n, ms, 0.25 * i, sr)) for i, ms in enumerate(periods)]
    o.append(_cached(("nz", n, sr, noise_hz), lambda: noise_source(n, noise_hz, sr)))
    return o


def sources(n, sr=SR, **kw):
    """Sources::next() for n samples -> (hat, cym, noise)."""
    p = dict(SOURCE_DEFAULTS, **kw)
    o = source_parts(n, sr, p["periods"], p["noise_hz"])
    hat = sum(np.float32(w) * s for w, s in zip(p["hat_mix"], o))
    cym = sum(np.float32(w) * s for w, s in zip(p["cym_mix"], o))
    hat = bandpass_matched(onepole_hp(hat, 1000 / (2 * np.pi * p["hat_hp"]), sr), *p["hat_bp"], sr=sr)
    cym = bandpass_matched(onepole_hp(cym, 1000 / (2 * np.pi * p["cym_hp"]), sr), *p["cym_bp"], sr=sr)
    return hat, cym, o[4]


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


def decay_env(n, tau_ms, peak=1.0, sr=SR):
    """peak * k^j: an envelope set at sample 0 and multiplied by k after each sample (float32 k)."""
    return peak * np.float32(np.exp(-1 / (tau_ms * 1e-3 * sr))) ** np.arange(n, dtype=np.float64)


def tau_to_hz(ms):
    return 1000.0 / (2 * np.pi * ms)


METALS_N = {"ch": SR // 2, "oh": SR * 3 // 2, "cy": SR * 2}


def metals_raw(p, which, n, sr=SR):
    """Metals::next() before outGain, for a single CH, OH or CY hit at sample 0 (no choke involved)."""
    (tau_ch, tau_oh, tau_cs, tau_l1, tau_l2, atk_ch, atk_oh, atk_cy, hp_hz, hpl_hz,
     pk_oh, pk_cs, vca_g, gate, gate_l, mix_l, hat_bp_hz, hat_bp_q, cym_bp_hz, cym_bp_q, noise_mix,
     w_l, thump_mix, rise, thump_lp_hz, thump_cap_ms, osc4_ms) = p
    mix = (1, 1, 1, 1, noise_mix)
    periods = SOURCE_DEFAULTS["periods"][:3] + (osc4_ms,)
    hat, cym, _ = sources(max(METALS_N.values()), sr, hat_bp=(hat_bp_hz, hat_bp_q), cym_bp=(cym_bp_hz, cym_bp_q),
                          hat_mix=mix, cym_mix=mix, periods=periods)
    hat, cym = hat[:n], cym[:n]
    if which == "ch":
        a = onepole_lp(decay_env(n, tau_ch, 1.0, sr), tau_to_hz(atk_ch), sr)
    elif which == "oh":
        a = onepole_lp(decay_env(n, tau_oh, pk_oh, sr), tau_to_hz(atk_oh), sr)
    else:
        a = onepole_lp(decay_env(n, tau_cs, pk_cs, sr), tau_to_hz(atk_cy), sr)
        a = a + np.float32(w_l) * decay_env(n, tau_l1, 1.0, sr)
    vca = np.tanh(vca_g * np.maximum(0.0, a - gate)) / np.tanh(vca_g * (1 - gate))
    pul = pulse(n, sr)
    th = onepole_hp(onepole_lp(edge_level(pul, rise), thump_lp_hz, sr), thump_cap_ms, sr)
    y = onepole_hp(hat * vca, hz_to_tau_ms(hp_hz), sr) + thump_mix * th
    if which == "cy":
        v2 = onepole_lp(decay_env(n, tau_l1, 1.0, sr), tau_to_hz(tau_l2), sr)
        lg = np.maximum(0.0, v2 - gate_l) / (1 - gate_l)
        y = y + mix_l * onepole_hp(cym * lg, hz_to_tau_ms(hpl_hz), sr)
    return y


def metals(p, which, sr=SR):
    """Calibrated like Metals::prepare: a lone CH peaks at LEVEL within its first 0.4 s."""
    gain = LEVEL / max(np.max(np.abs(metals_raw(p, "ch", int(0.4 * sr), sr))), 1e-9)
    return gain * metals_raw(p, which, METALS_N[which], sr)


def clap_voice(p, n=SR // 2, sr=SR):
    bp_hz, bp_q, burst_ms, tail_ms, t2_ms, t3_ms, tail_level, vca_g, drive, attack_ms, first_level = p
    s2 = int(np.floor(t2_ms * 1e-3 * sr + 0.5)); s3 = int(np.floor(t3_ms * 1e-3 * sr + 0.5))
    j = np.arange(n)
    last = np.where(j >= s3, s3, np.where(j >= s2, s2, 0))
    kb = np.float32(np.exp(-1 / (burst_ms * 1e-3 * sr)))
    burst = kb ** (j - last).astype(np.float64) * np.where(last == 0, np.float32(first_level), 1.0)
    tail = np.where(j >= s3, tail_level * decay_env(n, tail_ms, 1.0, sr)[np.maximum(0, j - s3)], 0.0)
    e = onepole_lp(burst + tail, tau_to_hz(attack_ms), sr)
    vca = np.tanh(vca_g * e) / np.tanh(vca_g)
    part = biquad(sources(n, sr)[2] * vca, "bp", bp_hz, bp_q, sr)
    return finish([np.zeros(n), part], lambda g, q: g[1] * q[1], drive, 0.0, 1.0, sr=sr)


# The constants in Voices.cpp, in each mirror's parameter order. Keep in sync when porting a fit.
SHIPPED = {
    "bd": [50.372, 18.646, 0.6506, -0.19236, 368.48, 35.252, 5845.6, 3.5923, 288.71, 4.9952, -0.40993, 1.1047, 8.0571],
    "metals": [22.49, 282.86, 19.113, 320.96, 160.55, 1.7658, 0.83401, 0.76226, 12918.0, 2346.8, 0.70715, 1.1517,
               0.83548, 0.0024178, 0.24095, 0.34943, 7840.8, 0.74203, 3697.2, 1.6066, 2.5017, 0.24269, 0.20543,
               1.5307, 19.197, 45.925, 2.1028],
    "cp": [995.16, 2.6311, 1.8118, 52.464, 10.9, 21.961, 0.14167, 1.7716, 0.27192, 0.84217, 0.50151],
    "sd": [244.58, 9.339, 415.57, 26.141, 2.8118, 27.366, 1278.2, 16.308, 181.47, 1.6728, 0.39529, 0.10345, 0.20423, 1.7121],
}

# ---------------------------------------------------------------- mirrors checked by mirror_check.py
# name -> function returning the signal that engine_tests writes to build/renders/<name>.wav
MIRRORS = {
    "sources_hat": lambda: sources(SR // 2)[0],
    "sources_cym": lambda: sources(SR // 2)[1],
    "bd": lambda: kick(SHIPPED["bd"]),
    "sd": lambda: snare(SHIPPED["sd"]),
    "ch": lambda: metals(SHIPPED["metals"], "ch"),
    "oh": lambda: metals(SHIPPED["metals"], "oh"),
    "cy": lambda: metals(SHIPPED["metals"], "cy"),
    "cp": lambda: clap_voice(SHIPPED["cp"]),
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
            v = keyloss(fn(lo + z * (hi - lo)))
        except Exception:
            return 1e9
        return float(v) if np.isfinite(v) else 1e9  # e.g. a silent render (no centroid)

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
    if name == "metals":
        for k in ("ch", "oh", "cy"):
            report(k, metals(x, k))
        return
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
BOUNDS["metals"] = [  # tau CH, OH, CY short, CY long 1, CY long 2 (ms); attack CH, OH, CY (ms); HP Hz, long HP Hz;
    # OH peak, CY short peak (x CH); VCA g; gate; long gate; long mix;
    # source: IC5a Hz, Q, IC5b Hz, Q, noise weight on the bus (SourceParams defaults);
    # long envelope into Q7 (R42), thump mix, thump rise, thump LP Hz, thump coupling ms
    (3, 80), (100, 1500), (2, 200), (100, 2500), (2, 300), (0.05, 6), (0.05, 6), (0.05, 6), (300, 15000),
    (500, 6000),  # long-part HP: C30 470p / R74 68k ~5 kHz; near Nyquist a one-pole differs by rate
    (0.5, 1.5), (0.5, 1.5), (0.1, 5), (0, 0.6), (0, 0.6), (0.01, 3),
    (6000, 9000), (0.5, 8), (2800, 4200), (0.5, 8), (0, 3), (0, 1.5), (-5, 5), (0.5, 4), (5, 2000), (0.2, 60),
    (2.07, 2.43)]  # osc4 period ms (+-8%)
BOUNDS["cp"] = [  # BP Hz, BP Q, burst tau ms, tail tau ms, CPI 2 ms, CPI 3 ms, tail level, VCA g, drive,
    # attack ms, first burst level
    (800, 1200), (0.5, 8), (0.3, 10), (5, 150), (10.85, 10.95), (21.95, 22.05), (0.005, 2), (0.1, 5), (0.1, 4),
    (0.05, 4), (0.2, 1.5)]
def window_peak(x, a, b, lo, hi):
    """Strongest frequency in [lo, hi] Hz over a..b s after onset."""
    x = np.asarray(x, float)
    o = int(np.argmax(np.abs(x) > 0.05 * np.abs(x).max()))
    y = x[o + int(a * SR):o + int(b * SR)]
    S = np.abs(np.fft.rfft(y * np.hanning(len(y)), 1 << 16))
    f = np.fft.rfftfreq(1 << 16, 1 / SR)
    m = (f >= lo) & (f <= hi)
    return f[m][np.argmax(S[m])]


def metals_loss(p):
    total = 0.0
    for k in ("ch", "oh", "cy"):
        x = metals(p, k)
        v, m = loss(k, x, pitched=False)
        total += v
        if k == "cy":  # the cymbal's long tail: its -40 dB time and its late peak (3344 Hz)
            total += 10 * abs(m["d40"] - ref("cy")["m"]["d40"]) / ref("cy")["m"]["d40"]
            total += 10 * abs(m["sd20"] - ref("cy")["m"]["sd20"]) / ref("cy")["m"]["sd20"]
            total += 20 * abs(window_peak(x, 0.5, 0.6, 2000, 6000) - 3344) / 3344
        if k == "ch":  # the closed hat's peak over its first 100 ms (7798 Hz)
            total += 20 * abs(window_peak(x, 0.0, 0.1, 4000, 12000) - 7798) / 7798
    return total


VOICES["metals"] = (lambda p: p, SHIPPED["metals"], metals_loss)
VOICES["cp"] = (clap_voice, SHIPPED["cp"],
               lambda x: loss("cp", x)[0] + 1.5 * np.sqrt(np.mean((burst_env(x) - burst_env(ref("cp")["x"])) ** 2)))

if __name__ == "__main__":
    big = "--big" in sys.argv
    for name in [a for a in sys.argv[1:] if not a.startswith("--")] or list(VOICES):
        fit(name, maxiter=100 if big else 60, popsize=10 if big else 8)
