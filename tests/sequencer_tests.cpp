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

// ---------------------------------------------------------------- Task 2: INT clock
#include <algorithm>
#include <vector>

namespace {
struct Ev { long long at; uint8_t hits; int pattern; int step; };

// Runs the sequencer for `samples` in blocks of `block`, collecting events at absolute sample times.
std::vector<Ev> run(Sequencer& s, long long& now, long long samples, int block = 512, const HostTime* host = nullptr)
{
    std::vector<Ev> v;
    StepEvent buf[64];
    for (long long done = 0; done < samples;) {
        const int n = (int)std::min<long long>(block, samples - done);
        const int k = s.process(n, host, buf, 64);
        for (int i = 0; i < k; ++i) v.push_back({ now + buf[i].offset, buf[i].hits, buf[i].pattern, buf[i].step });
        now += n;
        done += n;
    }
    return v;
}

void fill(Sequencer& s, int p, uint8_t hit, int len = 16)
{
    s.setLength(p, len);
    for (int i = 0; i < len; ++i) s.setStep(p, i, hit, true);
}

Sequencer intSeq(double bpm = 120)
{
    Sequencer s;
    s.setClock(Clock::Int);
    s.setSampleRate(48000);
    s.setTempo(bpm);
    return s;
}

bool sameEvents(const std::vector<Ev>& x, const std::vector<Ev>& y)
{
    if (x.size() != y.size()) return false;
    for (size_t i = 0; i < x.size(); ++i)
        if (x[i].at != y[i].at || x[i].hits != y[i].hits || x[i].step != y[i].step || x[i].pattern != y[i].pattern) return false;
    return true;
}
} // namespace

TEST(sq_int_16_step_timing)
{
    auto s = intSeq();
    fill(s, 0, HBD);
    s.selectPattern(0);
    s.start();
    long long now = 0;
    const auto v = run(s, now, 96000);
    CHECK(v.size() == 16, std::to_string(v.size()));
    for (size_t i = 0; i < v.size(); ++i)
        CHECK(v[i].at == (long long)i * 6000 && v[i].step == (int)i && v[i].hits == HBD && v[i].pattern == 0, std::to_string(i));
    const auto w = run(s, now, 100);
    CHECK(w.size() == 1 && w[0].at == 96000 && w[0].step == 0, "the next bar starts at 96000");
}

TEST(sq_int_12_step_same_bar)
{
    auto s = intSeq();
    fill(s, 1, HBD, 12);
    s.selectPattern(1);
    s.start();
    long long now = 0;
    const auto v = run(s, now, 96000);
    CHECK(v.size() == 12, std::to_string(v.size()));
    for (size_t i = 0; i < v.size(); ++i) CHECK(v[i].at == (long long)i * 8000 && v[i].step == (int)i, std::to_string(i));
    const auto w = run(s, now, 100);
    CHECK(w.size() == 1 && w[0].at == 96000 && w[0].step == 0, "12 steps fill the same bar as 16");
}

TEST(sq_int_pattern_change_at_bar)
{
    auto s = intSeq();
    fill(s, 0, HBD);
    fill(s, 1, HSD);
    s.selectPattern(0);
    s.start();
    long long now = 0;
    auto v = run(s, now, 10000);
    s.selectPattern(1);
    CHECK(s.selectedPattern() == 1 && s.playingPattern() == 0, "selected at once, played from the bar line");
    const auto rest = run(s, now, 86000);
    v.insert(v.end(), rest.begin(), rest.end());
    for (const auto& e : v) CHECK(e.pattern == 0 && e.hits == HBD, "bar 1 is pattern 0");
    const auto w = run(s, now, 100);
    CHECK(w.size() == 1 && w[0].at == 96000 && w[0].pattern == 1 && w[0].hits == HSD, "bar 2 is pattern 1");
    CHECK(s.playingPattern() == 1, "playing 1");
}

TEST(sq_int_stop_resets_step)
{
    auto s = intSeq();
    fill(s, 0, HBD);
    s.selectPattern(0);
    s.start();
    long long now = 0;
    run(s, now, 20000);
    s.stop();
    CHECK(!s.running(), "stopped");
    s.start();
    const auto v = run(s, now, 100);
    CHECK(v.size() == 1 && v[0].at == 20000 && v[0].step == 0, "starts again from step 0");
}

TEST(sq_int_song_dc_loop)
{
    auto s = intSeq();
    for (int p : { 2, 3, 4 }) fill(s, p, HBD);
    s.setMeasure(0, 0, 2); s.setMeasure(0, 1, 3); s.setMeasure(0, 2, 4); s.setDc(0, 2);
    s.selectSong(0);
    s.setTarget(Play::Song, false);
    s.start();
    long long now = 0;
    const auto v = run(s, now, 4 * 96000);
    std::vector<int> bars;
    for (const auto& e : v) if (e.step == 0) bars.push_back(e.pattern);
    CHECK((bars == std::vector<int>{ 2, 3, 4, 2 }), "measures 1-3 then back to 1 after the D.C.");
}

TEST(sq_int_song_stop_after_128)
{
    auto s = intSeq(300);                    // a bar is 38400 samples
    s.selectSong(1);
    s.setTarget(Play::Song, false);
    s.start();
    long long now = 0;
    run(s, now, 128LL * 38400 - 100);
    CHECK(s.running() && s.songPosition() == 127, "still in measure 128");
    run(s, now, 200);
    CHECK(!s.running() && s.songPosition() == 0, "stops after measure 128, back to measure 1");
}

TEST(sq_int_song_empty_measure_silent)
{
    auto s = intSeq();
    fill(s, 0, HBD);
    s.setMeasure(0, 0, 0); s.setMeasure(0, 2, 0); s.setDc(0, 2);   // measure 2 never written
    s.selectSong(0);
    s.setTarget(Play::Song, false);
    s.start();
    long long now = 0;
    const auto v = run(s, now, 3 * 96000 + 100);
    for (const auto& e : v)
        if (e.at >= 96000 && e.at < 192000) CHECK(e.hits == 0, "the empty measure is silent");
    CHECK(std::any_of(v.begin(), v.end(), [](const Ev& e) { return e.at == 192000 && e.hits == HBD && e.step == 0; }),
          "measure 3 starts on time");
}

TEST(sq_int_song_position_kept)
{
    auto s = intSeq();
    for (int m = 0; m < 10; ++m) s.setMeasure(0, m, m);
    s.selectSong(0);
    s.setTarget(Play::Song, false);
    s.start();
    long long now = 0;
    run(s, now, 5 * 96000 + 48000);
    s.stop();
    CHECK(s.songPosition() == 5, "stopped in measure 6: position kept");
    s.start();
    const auto v = run(s, now, 100);
    CHECK(!v.empty() && v[0].pattern == 5 && v[0].step == 0, "starts again from the measure it stopped in");
    run(s, now, 96000);
    CHECK(s.songPosition() == 6, "moves on");
}

TEST(sq_int_tempo_change_no_double)
{
    auto s = intSeq();
    fill(s, 0, HBD);
    s.selectPattern(0);
    s.start();
    long long now = 0;
    auto v = run(s, now, 18001);              // steps 0-3 fired
    s.setTempo(240);
    const auto rest = run(s, now, 40000);   // step 15 at 21000 + 11 * 3000 = 54000
    v.insert(v.end(), rest.begin(), rest.end());
    CHECK(v.size() >= 16, std::to_string(v.size()));
    for (int i = 0; i < 16 && i < (int)v.size(); ++i) CHECK(v[(size_t)i].step == i, "each step once, in order");
    CHECK(v.size() > 4 && v[4].at == 21000, "the next step 3000 samples after step 3: " + std::to_string(v.size() > 4 ? v[4].at : -1));
}

TEST(sq_int_length_change_mid_bar)
{
    auto s = intSeq();
    fill(s, 0, HBD);
    s.selectPattern(0);
    s.start();
    long long now = 0;
    run(s, now, 78001);                       // steps 0-13 fired
    s.setLength(0, 12);
    const auto v = run(s, now, 96000 - 78001 + 100);
    CHECK(!v.empty(), "something fired");
    for (const auto& e : v) CHECK(e.step < 12, "no step past the new length");
    CHECK(!v.empty() && v[0].at == 96000 && v[0].step == 0, "the next bar starts at the bar's original end");
}

TEST(sq_int_block_invariance)
{
    auto render = [](int block) {
        auto s = intSeq();
        fill(s, 0, HBD); fill(s, 1, HSD, 12); fill(s, 2, HCH);
        s.setMeasure(0, 0, 0); s.setMeasure(0, 1, 1); s.setMeasure(0, 3, 2); s.setDc(0, 3);
        s.selectSong(0);
        s.setTarget(Play::Song, false);
        s.start();
        long long now = 0;
        auto v = run(s, now, 50000, block);
        s.setTempo(173);
        const auto rest = run(s, now, 400000, block);
        v.insert(v.end(), rest.begin(), rest.end());
        return v;
    };
    const auto a = render(1), b = render(64), c = render(512);
    CHECK(a.size() > 40 && sameEvents(a, b) && sameEvents(a, c), "the same events in blocks of 1, 64 and 512");
}

TEST(sq_int_beat_phase_when_stopped)
{
    auto s = intSeq();
    long long now = 0;
    run(s, now, 12000);
    CHECK_NEAR(s.beatPhase(), 0.5, 0.01, "the beat dot runs at the tempo while stopped");
    CHECK(!s.barFirstBeat(), "no bar flash while stopped");
}

TEST(sq_int_hold_never_runs)
{
    auto s = intSeq();
    fill(s, 0, HBD);
    s.selectPattern(0);
    s.setTarget(Play::Pattern, true);
    s.start();
    long long now = 0;
    CHECK(!s.running() && run(s, now, 50000).empty(), "holding (step write): never runs");
}

TEST(sq_int_suppress_next)
{
    auto s = intSeq();
    fill(s, 0, HBD);
    s.selectPattern(0);
    s.start();
    long long now = 0;
    auto v = run(s, now, 1);
    s.suppressNext(4);
    const auto rest = run(s, now, 2 * 96000);
    v.insert(v.end(), rest.begin(), rest.end());
    int fours = 0;
    for (const auto& e : v) if (e.step == 4) { ++fours; CHECK(e.at == 96000 + 24000, "step 4 only in bar 2"); }
    CHECK(fours == 1, std::to_string(fours));
}
