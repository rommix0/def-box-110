#include "Machine.h"
#include <algorithm>
#include <cmath>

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
    publish();
    return ok;
}

void Machine::trigger(uint8_t hits, int offset)
{
    if (hits && engine.trigger(hits, offset) && nFired < (int)fired.size()) fired[(size_t)nFired++] = { offset, hits };
}

void Machine::process(float* main, float* const* own, int n, const KeyEvent* keyEvents, int nKeys, const HostTime* host)
{
    if (loadState.load(std::memory_order_acquire) == 2) {
        seq.loadMemory(staged);
        loadState.store(0, std::memory_order_release);
    }
    nFired = 0;
    StepEvent steps[64];
    int pos = 0, ki = 0;
    while (pos < n) {
        // Key events at this sample first, then the steps up to the next key event.
        while (ki < nKeys && std::clamp(keyEvents[ki].offset, 0, n - 1) <= pos) trigger(keys.handle(keyEvents[ki++]), pos);
        const int end = ki < nKeys ? std::clamp(keyEvents[ki].offset, pos + 1, n) : n;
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
}

void Machine::publish()
{
    Snapshot& s = slots[(size_t)writeSlot];
    s.display = keys.display();
    s.memory = seq.memory();
    writeSlot = middle.exchange(writeSlot | kFresh, std::memory_order_acq_rel) & 3;
}

const Machine::Snapshot& Machine::latest() const
{
    if (middle.load(std::memory_order_acquire) & kFresh) readSlot = middle.exchange(readSlot, std::memory_order_acq_rel) & 3;
    return slots[(size_t)readSlot];
}

Display Machine::display() const { return latest().display; }

std::string Machine::toHex() const { return memoryToHex(latest().memory); }

bool Machine::fromHex(const std::string& hex)
{
    Memory m;
    if (!memoryFromHex(hex, m)) return false;
    int idle = 0;
    if (!loadState.compare_exchange_strong(idle, 1, std::memory_order_acq_rel)) return false; // the last load isn't in yet
    staged = m;
    loadState.store(2, std::memory_order_release);
    return true;
}

} // namespace defbox
