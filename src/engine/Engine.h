#pragma once
#include "Output.h"
#include "Sources.h"
#include "Voices.h"
#include <array>
#include <cstdint>

namespace defbox {

// Trigger lines, as the CPU fires them on a step. HAC fires the accent envelope only.
enum Hit : uint8_t { HBD = 1, HSD = 2, HCH = 4, HOH = 8, HCY = 16, HCP = 32, HAC = 64 };
// Separate outputs. CH, OH and CY share one (they share VCA Q7).
enum Out { OBD, OSD, OCP, OMetals };

// The voices of the machine: one cymbal source, six voices, the output stage. No JUCE, no allocation.
class Engine {
public:
    void prepare(double sr);                       // calibrates every voice; may be called again
    bool trigger(uint8_t mask, int offset);        // for the next process(); false when the queue is full
    void setControls(float balance, float accent, float volume);
    // own: 4 separate outputs (Out order); own or any own[i] may be nullptr. Every voice also stays in
    // main (the MAIN/OWN switch belongs to a later piece). Separate outputs carry accent and volume.
    void process(float* main, float* const* own, int n);

    static constexpr int kQueue = 64;

private:
    struct Pending { int offset; uint8_t mask; };
    std::array<Pending, kQueue> queue {};
    int queued = 0;
    Sources src;
    Kick kick; Snare snare; Metals metals; Clap clap;
    OutputStage out;
};

} // namespace defbox
