#pragma once
#include "Circuit.h"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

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

// One clock of the register this sample: the new Q18 level and how far (0-1 of a sample) before this sample's
// time it switched. Blocks with their own NOISE element copy it.
struct NoiseEdge { bool fired = false; double volts = 0, frac = 0; };

// The register and the 80 kHz clock that drives it, at the simulation rate. Digital and self-contained: two copies
// started together give the same edges (the engine's snare path keeps its own).
struct NoiseClock {
    static constexpr double kClockHz = 80000.0, kRail = 6.0;
    NoiseRegister reg;
    double phase = 0, level = kRail;            // Q18 now, volts (the seed has Q18 high)
    long long clocks = 0;
    void reset() { reg = {}; phase = 0; clocks = 0; level = (reg.state >> 17) ? kRail : 0.0; }
    NoiseEdge step(double inc)                  // one simulation sample; inc = kClockHz / simulation rate
    {
        phase += inc;
        if (phase < 1.0) return {};
        phase -= 1.0;
        level = reg.clock() ? kRail : 0.0;
        ++clocks;
        return { true, level, phase / inc };     // the clock came phase / inc samples before this sample
    }
};

// The cymbal source block (sources.cir) plus the noise register that drives its NOISE element.
class SourcesBlock {
public:
    static constexpr double kClockHz = NoiseClock::kClockHz, kRail = NoiseClock::kRail;
    bool prepare(const std::vector<PartOverride>& ov = {}, std::string* err = nullptr, double simRate = kSimRate);
    void reset();
    void step();                                   // one simulation sample: clocks the register, steps the circuit
    double rate() const { return sr; }
    double hat() const { return c.v(nHat); }       // IC5a output, volts
    double cym() const { return c.v(nCym); }       // IC5b output, volts
    NoiseEdge edge() const { return lastEdge; }
    double noiseLevel() const { return noise.level; } // Q18 now, volts
    const Circuit& circuit() const { return c; }
    void setReference(bool r) { c.setReference(r); }
    void setGenerated(bool on) { c.setGenerated(on); } // tests
    // Paused: the register keeps clocking (edge() as ever) but the circuit isn't solved; hat() and cym() hold.
    // The engine pauses it while the metals block, its only listener, sleeps.
    void setPaused(bool p) { paused = p; }
    uint32_t registerState() const { return noise.reg.state; }
    long long clocks() const { return noise.clocks; }

private:
    Circuit c;
    double sr = kSimRate;
    NoiseClock noise;
    int nHat = -1, nCym = -1, noiseSrc = -1;
    NoiseEdge lastEdge;
    bool paused = false;
};

// One voice netlist (metals, bd, sdcp): its TRIG lines, its inputs and its outputs.
// Inputs a netlist may declare, set every sample from the SourcesBlock: VHAT (IC5a output), VCYM (IC5b output),
// NOISE N (the register's Q18). Outputs: node "out" (and optionally "out2"), each loaded inside the netlist by
// what its mix node presents with the other voices silent, so voices on one node add up (superposition).
class VoiceBlock {
public:
    bool prepare(std::string_view circuit, const std::vector<PartOverride>& ov = {}, std::string* err = nullptr,
                 double simRate = kSimRate);
    void reset();                            // lines idle, no pending pulses, DC operating point
    int line(std::string_view name) const;   // TRIG element index, -1 if absent
    // Schedules that line's pulse (widthMs <= 0: the block's pulse width); up to 8 pending, the oldest dropped first.
    void fire(int line, double delayMs = 0, double widthMs = 0);
    void cancel(int line);                   // drops that line's pending pulses (it goes idle)
    void setPulseMs(double ms);              // default 1.33, clamped to 0.5-10
    double step(const SourcesBlock& src) { return step(src.edge(), src.hat(), src.cym()); }
    // One simulation sample from its inputs: the register's edge this sample and the IC5a / IC5b outputs (only for
    // a netlist that declares VHAT / VCYM). Returns v(out), volts.
    double step(const NoiseEdge& edge, double hat, double cym);
    double out2() const { return i2; }       // v(out2) this sample (0 without one)
    const Circuit& circuit() const { return c; }
    void setReference(bool r) { c.setReference(r); reference = r; }
    void setGenerated(bool on) { c.setGenerated(on); } // tests
    bool sleeping() const { return asleep; }

private:
    void wake();
    struct Pending { int line; long long start, end; };
    static constexpr int kPending = 8;
    Circuit c;
    double sr = kSimRate;
    int nOut = -1, nOut2 = -1, sHat = -1, sCym = -1, sNoise = -1;
    std::vector<double> idle;                // each source's value after load (a TRIG line's idle level)
    std::vector<char> active, want;       // line driven low now / this sample
    Pending pend[kPending] {};
    int nPend = 0;
    long long t = 0;
    double pulseMs = 1.33, i2 = 0;            // the CPU pulse (see Tuning::pulseMs)
    // Sleep: after kQuietMs with every output under kQuietVolts and no pulse pending the block stops solving and
    // outputs 0; the next pulse wakes it at its DC operating point. -80 dB re 1 V (about -88 dBFS in main): the
    // voltage-controlled amplifiers leak noise below that for seconds (user's call: sleep under -80 dB).
    static constexpr double kQuietVolts = 1e-4, kQuietMs = 50;
    bool asleep = false, reference = false;
    long long quiet = 0;
    double lastHat = 3, lastCym = 3, lastNoise = 0;
};

// The clap's CPU pulse train (the firmware isn't available; CPI times from the recording). CPII: the drawing's
// "CP TRIG" sketch shows one narrow pulse well after the third CPI pulse, about 33 ms at the CPI pulses' scale
// (round 2: the clap's tail 72 -> 106 ms, recording 116).
// The clap's own routine keeps 1 ms pulses (accepted by ear; the 1.33 ms of the other lines lengthened its tail).
struct ClapTiming { double cpiMs[3] = { 0.0, 10.9, 22.0 }; double cpiiMs = 33.0; double pulseMs = 1.0; };

// Starts a clap on a block with CPI / CPII lines: a new clap cancels the old one's pending pulses.
void fireClap(VoiceBlock& v, const ClapTiming& t);

} // namespace defbox
