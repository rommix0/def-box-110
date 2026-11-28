#pragma once
#include "Circuit.h"
#include <vector>

namespace defbox {

// The simulation rate (default kSimRate, 192 kHz) to the host rate. One Kaiser-windowed sinc low-pass for every
// host rate (passband to 20 kHz, at least 80 dB down from 22.05 kHz), so every rate hears the same voices;
// 192 -> 192 kHz is a filtered pass-through, not a copy. Linear phase: a fixed latency of half the filter
// (1.25 ms; the filter's length scales with the input rate).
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
    static constexpr int kPhases = 256, kRing = 512;
    int taps = 480;                // 480 at 192 kHz
    std::vector<float> table;      // kernel sampled at kPhases per input sample, kTaps * kPhases + 1 points
    std::vector<float> ring;
    long long outN = 44100, inN = 192000, k = 0, pushed = 0; // host and input rates (Hz, integers), next output, inputs pushed
    double hostSr = 44100;
};

} // namespace defbox
