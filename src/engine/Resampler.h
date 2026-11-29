#pragma once
#include "Circuit.h"
#include <vector>

namespace defbox {

// The simulation rate (default kSimRate, 96 kHz) to the host rate. One Kaiser-windowed sinc low-pass for every
// host rate from 44.1 kHz up (passband to 20 kHz, at least 80 dB down from 22.05 kHz), so every such rate hears the
// same voices; under 44.1 kHz the band scales with the host. 96 -> 96 kHz is a filtered pass-through, not a copy.
// Linear phase: a latency of half the filter (1.25 ms from 44.1 kHz up, longer below).
// Positions are integer counts, so the internal/host ratio never drifts.
class Resampler {
public:
    void prepare(double hostSr, double inSr = kSimRate); // allocates; resets
    void reset();
    int need() const;              // input samples to push before the next pop()
    void push(float x);
    float pop();                   // one host-rate sample
    int latencyHost() const;       // latency in host samples, rounded
    double latencySeconds() const;

private:
    static constexpr int kPhases = 256, kRing = 2048;   // ring: the longest filter (22.05 kHz host) plus a pop's pushes
    int taps = 480;                // 480 at 192 kHz
    std::vector<float> table;      // kernel sampled at kPhases per input sample, kTaps * kPhases + 1 points
    std::vector<float> ring;
    long long outN = 44100, inN = 96000, k = 0, pushed = 0; // host and input rates (Hz, integers), next output, inputs pushed
    long long zeros = 0;           // exact zeros pushed in a row (reset: the ring is silent)
    double hostSr = 44100;
};

} // namespace defbox
