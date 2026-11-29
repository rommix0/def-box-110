// Def Box 110 sequencer tests (piece 2). Every name starts with sq_, so `engine_tests sq_` runs them alone.
#include "harness.h"

TEST(sq_harness_runs) { CHECK(true, ""); }

// ---------------------------------------------------------------- Task 1: memory, operations, save format
#include "Sequencer.h"
#include <array>
#include <string>
using namespace defbox;

TEST(sq_mem_write_ops)
{
    Sequencer s;
    CHECK(s.setStep(0, 4, HSD, true) && s.pattern(0).steps[4] == HSD, "write");
    CHECK(s.setStep(0, 4, HAC, true) && s.pattern(0).steps[4] == (HSD | HAC), "rows are bits");
    CHECK(s.clearRow(0, HSD) && s.pattern(0).steps[4] == HAC, "clear one row");
    CHECK(s.setLength(0, 12) && s.pattern(0).length == 12, "12 steps");
    CHECK(!s.setLength(0, 13), "only 12 or 16");
    s.setStep(0, 14, HBD, true);
    CHECK(s.clearPattern(0) && s.pattern(0).steps == (std::array<uint8_t, 16>{}) && s.pattern(0).length == 16, "clear");
    CHECK(!s.setStep(0, 16, HBD, true) && !s.setStep(32, 0, HBD, true) && !s.setStep(-1, 0, HBD, true), "range");
}

TEST(sq_mem_presets_read_only)
{
    Sequencer s;
    const Pattern before = s.pattern(16);
    CHECK(!s.setStep(16, 0, HBD, true) && !s.clearRow(31, HCH) && !s.clearPattern(20) && !s.setLength(16, 12), "refused");
    CHECK(s.pattern(16).steps == before.steps && s.pattern(16).length == before.length, "unchanged");
}

TEST(sq_mem_song_ops)
{
    Sequencer s;
    CHECK(s.song(0).measures[0] == kEmptyMeasure && s.song(0).dc == -1, "empty song");
    CHECK(s.setMeasure(0, 0, 17) && s.song(0).measures[0] == 17, "presets may be used in songs");
    CHECK(s.setDc(0, 3) && s.setDc(0, 1) && s.song(0).dc == 1, "one D.C.: the last one set wins");
    CHECK(s.setDc(0, -1) && s.song(0).dc == -1, "D.C. cleared");
    CHECK(!s.setMeasure(0, 128, 0) && !s.setMeasure(2, 0, 0) && !s.setMeasure(0, 0, 32) && !s.setDc(0, 128), "range");
}

TEST(sq_mem_save_round_trip)
{
    Sequencer a;
    a.setStep(3, 5, HCP | HAC, true); a.setLength(9, 12); a.setMeasure(1, 127, 30); a.setDc(1, 127);
    Memory m;
    CHECK(memoryFromHex(memoryToHex(a.memory()), m), "parses");
    Sequencer b;
    b.loadMemory(m);
    CHECK(memoryToHex(b.memory()) == memoryToHex(a.memory()), "round trip");
    CHECK(b.pattern(3).steps[5] == (HCP | HAC) && b.pattern(9).length == 12 && b.song(1).dc == 127, "values");
}

TEST(sq_mem_save_bad_input)
{
    Sequencer a;
    a.setStep(0, 0, HBD, true);
    const std::string hex = memoryToHex(a.memory());
    // Layout: "01", then 16 patterns x (16 steps + length), then 2 songs x (128 measures + D.C., 0xFF = none).
    auto patch = [&](size_t byteIndex, const char* v) { std::string h = hex; h.replace(2 + byteIndex * 2, 2, v); return h; };
    const size_t songs = 16 * 17;
    Memory m;
    m.user[0].steps[1] = HSD;
    for (const std::string& bad : { std::string(), hex.substr(0, hex.size() - 1), hex + "00",
                                    hex.substr(0, 2) + "zz" + hex.substr(4), "ff" + hex.substr(2),
                                    patch(16, "0d") /* length 13 */, patch(3, "80") /* step bit 7 */,
                                    patch(songs + 5, "20") /* measure 32 */, patch(songs + 128, "80") /* D.C. 128 */ })
        CHECK(!memoryFromHex(bad, m) && m.user[0].steps[1] == HSD, "rejected, untouched");
    CHECK(memoryFromHex(patch(songs + 128, "7f"), m) && m.songs[0].dc == 127, "D.C. 127 accepted");
}
