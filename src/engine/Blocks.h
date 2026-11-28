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

// The cymbal source block (sources.cir) plus the noise register that drives its NOISE element.
class SourcesBlock {
public:
    static constexpr double kClockHz = 80000.0, kRail = 6.0;
    bool prepare(const std::vector<PartOverride>& ov = {}, std::string* err = nullptr);
    void reset();
    void step();                                   // one kSimRate sample: clocks the register, steps the circuit
    double hat() const { return c.v(nHat); }       // IC5a output, volts
    double cym() const { return c.v(nCym); }       // IC5b output, volts
    NoiseEdge edge() const { return lastEdge; }
    double noiseLevel() const { return level; }    // Q18 now, volts
    const Circuit& circuit() const { return c; }
    void setReference(bool r) { c.setReference(r); }
    uint32_t registerState() const { return reg.state; }
    long long clocks() const { return nClocks; }

private:
    Circuit c;
    NoiseRegister reg;
    int nHat = -1, nCym = -1, noiseSrc = -1;
    double phase = 0, level = 0;
    NoiseEdge lastEdge;
    long long nClocks = 0;
};

// One voice netlist (metals, bd, sd, cp): its TRIG lines, its inputs and its output.
// Inputs a netlist may declare, set every sample from the SourcesBlock: VHAT (IC5a output), VCYM (IC5b output),
// NOISE N (the register's Q18). Output: node "out" with RSENSE (about 100 ohms) to ground, standing in for the
// mix bus: step() returns the current the voice drives into it (its Norton current), so voices sharing a bus
// add up as they do on the board, whatever path they reach it by (a resistor, or BD's C46). A block may have a
// second output, node "out2" with RSENSE2 (the clap, in the snare's block).
class VoiceBlock {
public:
    bool prepare(std::string_view circuit, const std::vector<PartOverride>& ov = {}, std::string* err = nullptr);
    void reset();                            // lines idle, no pending pulses, DC operating point
    int line(std::string_view name) const;   // TRIG element index, -1 if absent
    void fire(int line, double delayMs = 0); // schedules that line's pulse; up to 8 pending, the oldest dropped first
    void cancel(int line);                   // drops that line's pending pulses (it goes idle)
    void setPulseMs(double ms);              // default 1.0, clamped to 0.5-10
    double step(const SourcesBlock& src);    // one kSimRate sample; returns the current into the bus, amps
    double current2() const { return i2; }   // the second output's current this sample (0 without one)
    const Circuit& circuit() const { return c; }
    void setReference(bool r) { c.setReference(r); reference = r; }
    bool sleeping() const { return asleep; }

private:
    void wake();
    struct Pending { int line; long long start, end; };
    static constexpr int kPending = 8;
    Circuit c;
    int nOut = -1, nOut2 = -1, sHat = -1, sCym = -1, sNoise = -1;
    std::vector<double> idle;                // each source's value after load (a TRIG line's idle level)
    std::vector<char> active, want;       // line driven low now / this sample
    Pending pend[kPending] {};
    int nPend = 0;
    long long t = 0;
    double pulseMs = 1.0, gSense = 0, gSense2 = 0, i2 = 0; // 1 / RSENSE, 1 / RSENSE2
    // Sleep: after kQuietMs with every output under kQuietAmps and no pulse pending the block stops solving and
    // outputs 0; the next pulse wakes it at its DC operating point (where it had settled anyway).
    static constexpr double kQuietAmps = 1e-10, kQuietMs = 50;
    bool asleep = false, reference = false;
    long long quiet = 0;
    double lastHat = 3, lastCym = 3, lastNoise = 0;
};

// The clap's CPU pulse train (the firmware isn't available; times from the recording). cpiiMs is a reading:
// the drawing's "CP TRIG" sketch puts CPII with the last burst.
struct ClapTiming { double cpiMs[3] = { 0.0, 10.9, 22.0 }; double cpiiMs = 22.0; };

// Starts a clap on a block with CPI / CPII lines: a new clap cancels the old one's pending pulses.
void fireClap(VoiceBlock& v, const ClapTiming& t);

} // namespace defbox
