#pragma once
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

} // namespace defbox
