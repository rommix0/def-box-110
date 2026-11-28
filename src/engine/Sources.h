#pragma once
#include "Dsp.h"
#include <cstdint>

namespace defbox {

// HD14006 18-bit shift register (IC3) with feedback Q18 XOR Q13 through the HD14070 (IC4).
// Not maximal-length: the states form eight cycles of 32,767 steps (and one of 7), so at 80 kHz the
// noise repeats every 0.41 s. Copied as is. Bit 0 = Q1 ... bit 17 = Q18.
struct NoiseRegister {
    static constexpr uint32_t kSeed = 0x3FFFF; // on a 32,767 cycle
    uint32_t state = kSeed;
    int clock() // one clock; returns the new Q18
    {
        const uint32_t fb = ((state >> 17) ^ (state >> 12)) & 1u;
        state = ((state << 1) | fb) & 0x3FFFFu;
        return (int)(state >> 17);
    }
};

// The register's Q18 as a +-1 signal clocked at clockHz (80 kHz RC oscillator), built on a fixed internal
// grid of two ticks per clock (160 kHz) so every edge falls exactly on a tick, low-passed there at 16 kHz
// (8th-order Butterworth), then read at the host rate by linear interpolation (one tick of latency).
// The audible noise is therefore the same at every host rate (polyBLEP edges at the host rate rolled
// the 8-16 kHz band off by an amount that depended on the rate), and the bit sequence does not depend
// on the sample rate or the block size.
class NoiseSource {
public:
    void prepare(double sr, double clockHz);
    void reset();
    float next();
    long long clocks() const { return nClocks; }
    uint32_t state() const { return reg.state; }

private:
    void tick();
    NoiseRegister reg;
    Biquad lp[4];
    double step = 0, pos = 0;          // internal ticks per host sample; position within the current tick
    float level = 1, prevY = 0, curY = 0;
    int half = 0;                      // ticks since the last clock
    long long nClocks = 0;
};

// A 4069 square-wave oscillator, 50% duty, +-1. Band-limited by building it from its odd
// harmonics up to min(20 kHz, 0.45 x sample rate): no aliasing at any rate, and the same audible
// content at every rate. Runs continuously; a hit samples it wherever it is.
class SquareOsc {
public:
    void set(double sr, double periodMs, double phase0); // phase0 in cycles; kept on later calls
    float next();
    void reset() { phase = phaseStart; }

private:
    double inc = 0, phase = 0, phaseStart = 0;
    int kMax = 1;
    bool started = false;
};

// The cymbal source (IC1, IC2, IC3 + IC5). Read from the voicing board:
// - The four oscillators (R5, R10, R2, R9, 100 k each) and the noise register's Q13 line (R1 330 k)
//   sum on one bus loaded by R6 560 ohm, so the noise weighs 100k / 330k = 0.30 of one oscillator.
// - Both filters tap that same bus, each through a coupling cap that adds a high-pass:
//   IC5a: R8 22 k + C2 1 nF (7.2 kHz), MFB band-pass C4/C5 3.3 nF, R11 82 k, R12 560: 7.2 kHz, Q 6.1.
//   IC5b: R24 33 k + C3 2.2 nF (2.2 kHz), MFB band-pass C9/C10 6.8 nF, R23 82 k, R16 560: 3.5 kHz, Q 6.1.
// Oscillator periods: osc 1-3 measured from the recordings' partials (osc1 1114.3 Hz: its 3rd-11th
// odd harmonics are the recordings' 3343, 5572, 7800, 10029, 12258 Hz peaks; osc2 789.3 Hz: 3946,
// 5525, 7103, 8682 Hz; osc3 299.3 Hz: an 898 Hz comb at 5388-8979 Hz). Osc4 could not be pinned from
// the partials; its period is fitted (2.103 ms; at the manual's 2.25 ms its 21st harmonic made a 9.33 kHz
// peak the recordings do not have).
// The manual's own check points (0.87/1.22/3.15/2.15 ms) show the
// real periods scatter by several percent.
// The band-pass centres and Qs and the noise weight below are fitted to the hat and cymbal recordings
// (tools/voicefit.py metals); the computed values were IC5a 7.2 kHz Q 6.1, IC5b 3.5 kHz Q 6.1, noise
// 0.30. The recordings are much flatter above 8 kHz than a Q 6 filter allows.
struct SourceParams {
    double periodMs[4] = { 0.8974, 1.2670, 3.3417, 2.1028 };
    double noiseHz = 80000;
    double hatBpHz = 7840.8, hatBpQ = 0.74203, hatHpHz = 7234; // IC5a
    double cymBpHz = 3697.2, cymBpQ = 1.6066, cymHpHz = 2192;  // IC5b
    float hatMix[5] = { 1, 1, 1, 1, 2.5017f };               // osc 1-4, noise -> IC5a input
    float cymMix[5] = { 1, 1, 1, 1, 2.5017f };               // the same bus -> IC5b input
};

// noise: NoiseSource's 16 kHz-limited register noise, used by SD and CP directly and by the hats and
// cymbal through the bus.
struct SourceFrame { float hat, cym, noise; }; // IC5a out, IC5b out, noise

// One instance feeds every voice that uses the source; call next() once per sample.
class Sources {
public:
    void prepare(double sr, const SourceParams& p = {});
    SourceFrame next();
    void reset();

private:
    SourceParams params;
    SquareOsc osc[4];
    NoiseSource noise;
    Biquad hatBp, cymBp;
    OnePoleHP hatHp, cymHp;
};

} // namespace defbox
