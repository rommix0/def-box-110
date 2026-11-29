#pragma once
#include "Engine.h"
#include "Keys.h"
#include "Sequencer.h"
#include <array>
#include <atomic>
#include <mutex>
#include <string>

namespace defbox {

struct Fired { int offset; uint8_t hits; };

// One writer (the audio thread, lock-free) and any number of reader threads (serialized by a mutex the writer never
// touches). The writer fills its slot, then swaps it with the shared middle slot (kFresh set); a reader swaps the
// middle slot for its own when kFresh is set. Nobody ever sees a half-written copy.
template <class T> class TripleBuffer {
public:
    T& slot() { return slots[(size_t)w]; }
    void publish() { w = middle.exchange(w | kFresh, std::memory_order_acq_rel) & 3; }
    T read() const
    {
        std::lock_guard<std::mutex> lock(readers);
        if (middle.load(std::memory_order_acquire) & kFresh) r = middle.exchange(r, std::memory_order_acq_rel) & 3;
        return slots[(size_t)r];
    }

private:
    static constexpr int kFresh = 4;
    std::array<T, 3> slots {};
    mutable std::atomic<int> middle { 1 };
    int w = 0;
    mutable int r = 2;
    mutable std::mutex readers;
};

// The whole machine: the panel's keys -> the sequencer -> the voicing board. No JUCE.
// process() and the setters run on the audio thread, with no allocation and no locks. display(), toHex() and
// fromHex() may run on any other thread: the audio thread hands over through lock-free buffers.
class Machine {
public:
    bool prepare(double sr, const Tuning& t = {}, std::string* err = nullptr);
    void setControls(float balance, float accent, float volume) { engine.setControls(balance, accent, volume); }
    void setClock(Clock c) { seq.setClock(c); }
    void setTempo(double bpm) { seq.setTempo(bpm); }
    // keys sorted by offset; a key event applies before a step at the same offset. host: nullptr outside a DAW.
    void process(float* main, float* const* own, int n, const KeyEvent* keys, int nKeys, const HostTime* host);
    // A hit for the next process(), straight to the voices (MIDI in): not a key, not in lastHits. false: queue full.
    bool playHit(uint8_t hits, int offset) { return engine.trigger(hits, offset); }
    const Fired* lastHits(int& count) const { count = nFired; return fired.data(); } // what the last process() sent
    int latencySamples() const { return engine.latencySamples(); }
    Mode mode() const { return keys.mode(); }    // audio thread (other threads: display().mode)

    Display display() const { return displays.read(); } // any thread: the last published display
    // Any thread: the memory last published, or a load not yet applied (so a save right after a load keeps it).
    std::string toHex() const;
    // Any thread: parsed here, applied by the next process() (or prepare()); replaces a load not yet applied.
    bool fromHex(const std::string& hex);
    Sequencer& sequencer() { return seq; }       // setup and tools only, not while process() runs

private:
    void trigger(uint8_t hits, int offset);
    void publish();

    Engine engine;
    Sequencer seq;
    Keys keys { seq };
    double sr = 48000.0;
    std::array<Fired, Engine::kQueue> fired {};
    int nFired = 0;

    TripleBuffer<Display> displays;
    TripleBuffer<Memory> memories;

    // A save being loaded: 0 idle, 1 being written by fromHex(), 2 staged, 3 being copied by process(),
    // 4 applied but not yet published. fromHex() and toHex() hold loadLock (never the audio thread).
    enum { kIdle, kWriting, kStaged, kCopying, kApplied };
    Memory staged;
    std::string lastLoaded;
    std::atomic<int> loadState { kIdle };
    mutable std::mutex loadLock;
};

} // namespace defbox
