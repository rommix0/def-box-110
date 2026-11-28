#pragma once
#include "Dsp.h"
#include "Sources.h"
#include <array>

namespace defbox {

// Shared voice plumbing (as in Def Box 55).
// A voice is made of parts. Part 0 is the "thump": the CPU's 1 ms trigger pulse leaking into the
// output through a coupling capacitor. The other parts are mixed into a core signal, soft-clipped,
// then the thump is added. prepare() renders one hit offline (calibrate) to set every gain, so each
// part is normalised and a single hit peaks at `level` at any sample rate.
class VoiceBase {
public:
    static constexpr int kMaxParts = 5;
    using Parts = std::array<float, kMaxParts>;

protected:
    float pulse(); // 1 while the trigger pulse is high
    float finish(float core, float thumpRaw) const;
    template <class V> friend void calibrate(V&, double);

    Parts partGain { 1, 1, 1, 1, 1 };
    float coreGain = 1, outGain = 1, drive = 0.7f, driveNorm = 0.604f, coreSign = 1, thumpMix = 0, level = 0.5f;
    int pulseLen = 44, pulseLeft = 0;
};

int pulseSamples(double sr); // the CPU's 1 ms trigger pulse

// The active-low trigger line as the output's coupling capacitor sees it: -1 while the pulse is
// low, then (rise - 1) once it is released (rise weights the rising edge against the falling one).
struct TriggerEdge {
    float level = 0; bool wasHigh = false;
    float process(float pulse, float rise)
    {
        if (pulse > 0.0f) level = -1.0f;
        else if (wasHigh) level = rise - 1.0f;
        wasHigh = pulse > 0.0f;
        return level;
    }
    void reset() { level = 0; wasHigh = false; }
};

// Every voice: prepare(sr) computes coefficients and calibrates; trigger() fires a hit;
// next(frame) returns one sample, given this sample's cymbal-source frame (some voices ignore it).

// Bass drum (Q10): the trigger, shaped by R68/C44, rings a three-section RC ladder biased below
// oscillation, plus a weaker ~250 Hz body. The ring starts high and falls to ~50 Hz within ~10 ms
// (the recording's lobes last 4, 9, then 10.5 ms). C46 couples the active-low trigger straight to
// the output (part 0): a dip while the pulse is low, then a swing back when it ends.
class Kick : public VoiceBase {
public:
    void prepare(double sr);
    void trigger() { pulseLeft = pulseLen; sweep = sweepStart; }
    float next(const SourceFrame& s) { const auto p = parts(s); return finish(core(p), p[0]); }
    Parts parts(const SourceFrame&);
    float core(const Parts& p) const;
    void reset();

private:
    TriggerEdge edge; OnePoleLP shape, edgeLp; OnePoleHP thumpCap; Resonator ring, body;
    double ringR = 0, ringW = 0, sweepK = 0, sweep = 0, sweepStart = 0; // pitch: w = ringW * (1 + sweep)
};

// Snare drum: a ~245 Hz tone (Q11 phase-shift network below oscillation) kicked by the shaped
// trigger, plus noise through the swing VCA Q12 (envelope Q14/C52/R105, fading in over the attack),
// high-passed by C32/C33 and C37/R85, plus the trigger thump (R72/C36, C35).
class Snare : public VoiceBase {
public:
    void prepare(double sr);
    void trigger() { pulseLeft = pulseLen; env = 1.0f; }
    float next(const SourceFrame& s) { const auto p = parts(s); return finish(core(p), p[0]); }
    Parts parts(const SourceFrame&);
    float core(const Parts& p) const;
    void reset();

private:
    TriggerEdge edge; OnePoleLP shape, edgeLp, attack; OnePoleHP thumpCap, hp1, hp2; Resonator tone;
    float env = 0, envK = 0;
};

} // namespace defbox
