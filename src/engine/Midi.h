// MIDI for the app, without JUCE: the note map for MIDI in, and the accent note that stands in for ACC TRIG OUT.
#pragma once
#include "Engine.h"
#include "Machine.h"
#include <cmath>
#include <cstdint>

namespace defbox {

// General MIDI drum notes. Velocity 100 and up adds the accent. Anything else: 0 (ignored).
inline uint8_t hitForNote(int note, int velocity)
{
    uint8_t h = 0;
    switch (note) {
    case 36: h = HBD; break;
    case 38: h = HSD; break;
    case 39: h = HCP; break;
    case 42: h = HCH; break;
    case 46: h = HOH; break;
    case 49: h = HCY; break;
    default: return 0;
    }
    return (uint8_t)(h | (velocity >= 100 ? HAC : 0));
}

// The accent note: sent on channel 1 for every accented hit the sequencer or the panel's keys sound.
constexpr int kAccentNote = 60, kAccentVelocity = 127, kAccentChannel = 1;
struct NoteEvent { int offset; bool on; };

class AccentOut {
public:
    void prepare(double sr) { len = (int)std::lround(0.010 * sr); }   // the note lasts 10 ms

    // hits: one block's fired hits, in offset order. Writes note events in time order (room for 2 * nHits + 1);
    // returns the count. A note-off that falls past the block is carried into the next one.
    int process(const Fired* hits, int nHits, int n, NoteEvent* out)
    {
        int c = 0;
        for (int i = 0; i < nHits; ++i) {
            if (!(hits[i].hits & HAC)) continue;
            const int at = hits[i].offset;
            if (offIn >= 0) out[c++] = { std::min(offIn, at), false }; // due already, or ended early by this accent
            out[c++] = { at, true };
            offIn = at + len;
        }
        if (offIn >= 0 && offIn < n) {
            out[c++] = { offIn, false };
            offIn = -1;
        }
        if (offIn >= 0) offIn -= n;
        return c;
    }

    // The pending note-off now (offset 0), e.g. when playback stops. Returns 0 or 1.
    int flush(NoteEvent* out)
    {
        if (offIn < 0) return 0;
        out[0] = { 0, false };
        offIn = -1;
        return 1;
    }

private:
    int len = 480;
    int offIn = -1;                                    // samples from this block's start to the note-off; -1: none
};

} // namespace defbox
