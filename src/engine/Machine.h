#pragma once
#include "Engine.h"
#include "Keys.h"
#include "Sequencer.h"
#include <array>
#include <atomic>
#include <string>

namespace defbox {

struct Fired { int offset; uint8_t hits; };

// The whole machine: the panel's keys -> the sequencer -> the voicing board. No JUCE.
// process() and the setters run on the audio thread, with no allocation and no locks. display(), toHex() and
// fromHex() may run on one other thread: they go through a lock-free handoff.
class Machine {
public:
    bool prepare(double sr, const Tuning& t = {}, std::string* err = nullptr);
    void setControls(float balance, float accent, float volume) { engine.setControls(balance, accent, volume); }
    void setClock(Clock c) { seq.setClock(c); }
    void setTempo(double bpm) { seq.setTempo(bpm); }
    // keys sorted by offset; a key event applies before a step at the same offset. host: nullptr outside a DAW.
    void process(float* main, float* const* own, int n, const KeyEvent* keys, int nKeys, const HostTime* host);
    const Fired* lastHits(int& count) const { count = nFired; return fired.data(); } // what the last process() sent
    int latencySamples() const { return engine.latencySamples(); }

    Display display() const;                     // one reader thread: the last published display
    std::string toHex() const;                   // one reader thread: the last published memory
    bool fromHex(const std::string& hex);        // any thread: parsed here, applied by the next process()
    Sequencer& sequencer() { return seq; }       // setup and tools only, not while process() runs

private:
    struct Snapshot { Display display; Memory memory; };
    void trigger(uint8_t hits, int offset);
    void publish();
    const Snapshot& latest() const;

    Engine engine;
    Sequencer seq;
    Keys keys { seq };
    double sr = 48000.0;
    std::array<Fired, Engine::kQueue> fired {};
    int nFired = 0;

    // Triple buffer: the audio thread writes slot `writeSlot`, then swaps it with the shared middle slot (kFresh set);
    // the reader swaps the middle slot for its own when kFresh is set. Neither ever sees a half-written copy.
    static constexpr int kFresh = 4;
    mutable std::array<Snapshot, 3> slots {};
    mutable std::atomic<int> middle { 1 };
    int writeSlot = 0;
    mutable int readSlot = 2;

    // A save being loaded: 0 idle, 1 being written by fromHex(), 2 ready for process().
    Memory staged;
    std::atomic<int> loadState { 0 };
};

} // namespace defbox
