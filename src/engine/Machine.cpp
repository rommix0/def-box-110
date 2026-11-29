#include "Machine.h"
#include <algorithm>
#include <cmath>
#include <thread>

namespace defbox {

namespace {
// The host's transport `samples` into the block, wrapped into the loop when the DAW loops.
HostTime advanced(const HostTime& h, int samples, double sr)
{
    HostTime t = h;
    t.ppq += samples * h.bpm / 60.0 / sr;
    const double loopLen = h.loopEnd - h.loopStart;
    if (h.looping && loopLen > 0.0 && h.ppq < h.loopEnd && t.ppq >= h.loopEnd)
        t.ppq = h.loopStart + std::fmod(t.ppq - h.loopEnd, loopLen);
    return t;
}
} // namespace

bool Machine::prepare(double rate, const Tuning& t, std::string* err)
{
    sr = rate;
    seq.setSampleRate(rate);
    keys.setSampleRate(rate);
    const bool ok = engine.prepare(rate, t, err);
    if (loadState.load(std::memory_order_acquire) == kStaged) { // a save loaded before prepare (process isn't running)
        seq.loadMemory(staged);
        loadState.store(kIdle, std::memory_order_release);
    }
    publish();
    return ok;
}

void Machine::trigger(uint8_t hits, int offset)
{
    if (hits && engine.trigger(hits, offset) && nFired < (int)fired.size()) fired[(size_t)nFired++] = { offset, hits };
}

void Machine::process(float* main, float* const* own, int n, const KeyEvent* keyEvents, int nKeys, const HostTime* host)
{
    int expect = kStaged;
    const bool loaded = loadState.compare_exchange_strong(expect, kCopying, std::memory_order_acq_rel);
    if (loaded) {
        seq.loadMemory(staged);
        loadState.store(kApplied, std::memory_order_release);
    }
    nFired = 0;
    StepEvent steps[64];
    int pos = 0, ki = 0;
    auto at = [&](int i) { return std::clamp(keyEvents[i].offset, 0, n - 1); }; // offsets past the block: its last sample
    while (pos < n) {
        // Key events at this sample first, then the steps up to the next key event.
        while (ki < nKeys && at(ki) <= pos) trigger(keys.handle(keyEvents[ki++]), pos);
        const int end = ki < nKeys ? at(ki) : n;
        HostTime h {};
        if (host) h = advanced(*host, pos, sr);
        const int c = seq.process(end - pos, host ? &h : nullptr, steps, 64);
        for (int i = 0; i < c; ++i) {
            keys.onStep(steps[i]);
            trigger(steps[i].hits, pos + steps[i].offset);
        }
        keys.advance(end - pos);
        pos = end;
    }
    engine.process(main, own, n);
    publish();
    expect = kApplied;
    if (loaded) loadState.compare_exchange_strong(expect, kIdle, std::memory_order_acq_rel); // unless a newer load came
}

void Machine::publish()
{
    displays.slot() = keys.display();
    displays.publish();
    memories.slot() = seq.memory();
    memories.publish();
}

std::string Machine::toHex() const
{
    std::lock_guard<std::mutex> lock(loadLock);
    if (loadState.load(std::memory_order_acquire) != kIdle) return lastLoaded; // loaded, not yet published
    return memoryToHex(memories.read());
}

bool Machine::fromHex(const std::string& hex)
{
    Memory m;
    if (!memoryFromHex(hex, m)) return false;
    std::lock_guard<std::mutex> lock(loadLock);
    for (int s = loadState.load(std::memory_order_acquire);;) {
        if (s == kCopying) {                      // process() is copying the last one: a memcpy's wait
            std::this_thread::yield();
            s = loadState.load(std::memory_order_acquire);
            continue;
        }
        if (loadState.compare_exchange_weak(s, kWriting, std::memory_order_acq_rel)) break;
    }
    staged = m;
    lastLoaded = memoryToHex(m);
    loadState.store(kStaged, std::memory_order_release);
    return true;
}

} // namespace defbox
