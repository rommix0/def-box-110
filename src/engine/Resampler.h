#pragma once
#include "Circuit.h"
#include <vector>

namespace defbox {

// kSimRate (192 kHz) to the host rate. One Kaiser-windowed sinc low-pass for every host rate (passband to
// 20 kHz, at least 80 dB down from 22.05 kHz), so every rate hears the same voices; 192 -> 192 kHz is a
// filtered pass-through, not a copy. Linear phase: a fixed latency of half the filter (about 1.25 ms).
// Positions are integer counts, so the internal/host ratio never drifts.
class Resampler {
public:
    void prepare(double hostSr);   // allocates; resets
    void reset();
    int need() const;              // 192 kHz samples to push before the next pop()
    void push(float x);
    float pop();                   // one host-rate sample
    int latencyHost() const;       // latency in host samples, rounded
    double latencySeconds() const;

private:
    static constexpr int kTaps = 480, kPhases = 256, kRing = 512;
    std::vector<float> table;      // kernel sampled at kPhases per input sample, kTaps * kPhases + 1 points
    std::vector<float> ring;
    long long outN = 44100, k = 0, pushed = 0; // host rate (Hz, integer), next output index, inputs pushed
    double hostSr = 44100;
};

} // namespace defbox
