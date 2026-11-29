// Tests for Midi.h: the note map for MIDI in and the accent note (ACC TRIG OUT).
#include "harness.h"
#include "Midi.h"
#include <vector>

using namespace defbox;

namespace {
using Notes = std::vector<NoteEvent>;

Notes aoRun(AccentOut& a, std::vector<Fired> hits, int n)
{
    NoteEvent e[64];
    const int c = a.process(hits.data(), (int)hits.size(), n, e);
    return Notes(e, e + c);
}

bool sameNotes(const Notes& a, std::initializer_list<std::pair<int, bool>> want)
{
    if (a.size() != want.size()) return false;
    size_t i = 0;
    for (auto [o, on] : want) {
        if (a[i].offset != o || a[i].on != on) return false;
        ++i;
    }
    return true;
}
}

TEST(midi_note_map)
{
    CHECK(hitForNote(36, 64) == HBD && hitForNote(38, 64) == HSD && hitForNote(39, 64) == HCP, "BD, SD, CP");
    CHECK(hitForNote(42, 64) == HCH && hitForNote(46, 64) == HOH && hitForNote(49, 64) == HCY, "CH, OH, CY");
    CHECK(hitForNote(36, 100) == (HBD | HAC) && hitForNote(36, 99) == HBD, "velocity 100 and up adds the accent");
    CHECK(hitForNote(60, 127) == 0 && hitForNote(37, 64) == 0, "other notes: nothing");
    CHECK(kAccentNote == 60 && kAccentVelocity == 127, "the accent note is 60 at velocity 127");
}

TEST(ao_on_and_off)
{
    AccentOut a;
    a.prepare(48000);                          // 10 ms = 480 samples
    CHECK(sameNotes(aoRun(a, { { 100, HBD | HAC } }, 512), { { 100, true } }), "note-on at the hit");
    CHECK(sameNotes(aoRun(a, {}, 512), { { 68, false } }), "note-off 480 samples later, in the next block");
    CHECK(sameNotes(aoRun(a, { { 0, HAC } }, 512), { { 0, true }, { 480, false } }), "note-off inside the block");
}

TEST(ao_unaccented_ignored)
{
    AccentOut a;
    a.prepare(48000);
    CHECK(aoRun(a, { { 10, HBD }, { 20, HSD | HCH } }, 512).empty(), "no accent, no note");
}

TEST(ao_retrigger)
{
    AccentOut a;
    a.prepare(48000);
    CHECK(sameNotes(aoRun(a, { { 0, HAC }, { 100, HBD | HAC } }, 512), { { 0, true }, { 100, false }, { 100, true } }),
          "a new accent before the note-off ends the old note first");
    CHECK(sameNotes(aoRun(a, {}, 512), { { 68, false } }), "the second note ends 480 samples after it started");
}

TEST(ao_off_on_block_edge)
{
    AccentOut a;
    a.prepare(51200);                          // 10 ms = 512 samples: the note-off lands on the next block's sample 0
    CHECK(sameNotes(aoRun(a, { { 0, HAC } }, 512), { { 0, true } }), "on only");
    CHECK(sameNotes(aoRun(a, {}, 512), { { 0, false } }), "exactly one note-off at the block edge");
    CHECK(aoRun(a, {}, 512).empty(), "and nothing after");
}

TEST(ao_one_sample_blocks)
{
    AccentOut a;
    a.prepare(48000);
    int ons = 0, offs = 0;
    for (int b = 0; b < 600; ++b)
        for (const auto& e : aoRun(a, b == 0 ? std::vector<Fired> { { 0, HAC } } : std::vector<Fired> {}, 1))
            (e.on ? ons : offs) += 1;
    CHECK(ons == 1 && offs == 1, "one note-on, one note-off: " + std::to_string(ons) + "/" + std::to_string(offs));
}

TEST(ao_flush)
{
    AccentOut a;
    a.prepare(48000);
    aoRun(a, { { 0, HAC } }, 100);
    NoteEvent e[2];
    CHECK(a.flush(e) == 1 && e[0].offset == 0 && !e[0].on, "flush: the pending note-off now");
    CHECK(a.flush(e) == 0, "a second flush: nothing");
    CHECK(aoRun(a, {}, 512).empty(), "and the next block sends nothing");
}
