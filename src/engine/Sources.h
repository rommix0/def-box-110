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

// The register's Q18 as a +-1 signal, clocked at clockHz (80 kHz RC oscillator) at exact
// fractional instants, each edge band-limited with a polyBLEP. One sample of latency.
// The bit sequence does not depend on the sample rate or the block size.
class NoiseSource {
public:
    void prepare(double sr, double clockHz);
    void reset();
    float next();
    long long clocks() const { return nClocks; }
    uint32_t state() const { return reg.state; }

private:
    NoiseRegister reg;
    double inc = 0, pos = 0;   // clocks per sample; clock phase
    float level = 1, held = 1; // current level; the previous sample, still taking corrections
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
struct SourceParams {
    double periodMs[4] = { 0.88, 1.26, 3.28, 2.25 };
    double noiseHz = 80000;
    double hatBpHz = 7200, hatBpQ = 6.1, hatHpHz = 7234; // IC5a
    double cymBpHz = 3480, cymBpQ = 6.1, cymHpHz = 2192; // IC5b
    float hatMix[5] = { 1, 1, 1, 1, 0.303f };            // osc 1-4, noise -> IC5a input
    float cymMix[5] = { 1, 1, 1, 1, 0.303f };            // the same bus -> IC5b input
};

// noise: the register's output low-passed at 18 kHz (4th order), so voices that use it raw (SD, CP)
// get the same audible noise at every sample rate (unfiltered, 192 kHz would add 22-40 kHz energy).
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
    Biquad hatBp, cymBp, noiseLp1, noiseLp2;
    OnePoleHP hatHp, cymHp;
};

} // namespace defbox
