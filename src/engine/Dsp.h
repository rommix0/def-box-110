#pragma once

namespace defbox {

// Building blocks, unchanged from Def Box 55. Coefficients from Hz and ms at any sample rate.

// Two-pole resonator: rings at f with amplitude time constant tau when excited.
// Double precision: at 192 kHz a 50 Hz pole pair sits ~1e-6 from the unit circle's real axis,
// below float resolution (pitch and decay drifted by ~10% in float).
struct Resonator {
    double a1 = 0, a2 = 0, y1 = 0, y2 = 0;
    void set(double sr, double hz, double tauMs);
    float process(float x) { const double y = x + a1 * y1 - a2 * y2; y2 = y1; y1 = y; return (float)y; }
    void reset() { y1 = y2 = 0; }
};

// RBJ biquad (high-pass, low-pass, or band-pass with 0 dB peak).
struct Biquad {
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void highpass(double sr, double hz, double q);
    void lowpass(double sr, double hz, double q);
    void bandpass(double sr, double hz, double q);
    // Band-pass whose magnitude matches the analog filter up to Nyquist (matched poles; numerator set by
    // a zero at DC and the analog magnitude at the centre and at Nyquist). For broad filters near the top
    // of the band, where the bilinear RBJ design warps differently at each sample rate.
    void bandpassMatched(double sr, double hz, double q);
    float process(float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
    void reset() { z1 = z2 = 0; }
};

// One-pole high-pass, like a coupling capacitor: tau = RC. Matched pole, and the zero branch's gain g set
// so the magnitude at Nyquist equals the analog filter's: the corner and the top end stay put at every
// sample rate (Def Box 55's form rolled a 7 kHz corner's top end off by 5.6 dB at 44.1 kHz).
struct OnePoleHP {
    float a = 0, g = 0, xPrev = 0, y = 0;
    void set(double sr, double tauMs);
    float process(float x) { y = a * y + g * (x - xPrev); xPrev = x; return y; }
    void reset() { xPrev = y = 0; }
};

struct OnePoleLP {
    float k = 1, y = 0;
    void set(double sr, double hz);
    float process(float x) { y += k * (x - y); return y; }
    void reset() { y = 0; }
};

// Exponential decay restarted to 1 by a hit. With gate > 0 it closes early, like a
// VCA transistor reaching cutoff: out = max(0, (e - gate) / (1 - gate)).
struct Decay {
    float k = 0, v = 0, gate = 0;
    void set(double sr, double tauMs, float gateLevel = 0.0f);
    float out() const { return gate > 0.0f ? (v > gate ? (v - gate) / (1.0f - gate) : 0.0f) : v; }
    float process()
    {
        const float o = out();
        v *= k;
        return o;
    }
};

} // namespace defbox
