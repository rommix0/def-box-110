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

// ---------------------------------------------------------------- Task 3: HOST and OFF clocks, the clock switch
// Ported from Def Box 55's sync tests, on the new API, plus songs, mixed lengths and the clock switch.
namespace {
constexpr double kSr = 48000.0;
double ppqPerSample(double bpm) { return bpm / 60.0 / kSr; }
HostTime hostAt(double ppq, double bpm = 120, bool playing = true) { return { true, playing, ppq, bpm, false, 0.0, 0.0 }; }

// The DAW plays from ppq0 at a steady tempo; each block is told its own start position.
std::vector<Ev> runHost(Sequencer& s, long long& now, double ppq0, double bpm, long long samples, int block = 512)
{
    std::vector<Ev> v;
    StepEvent buf[64];
    const double pps = ppqPerSample(bpm);
    for (long long done = 0; done < samples;) {
        const int n = (int)std::min<long long>(block, samples - done);
        const HostTime h = hostAt(ppq0 + done * pps, bpm);
        const int k = s.process(n, &h, buf, 64);
        for (int i = 0; i < k; ++i) v.push_back({ now + buf[i].offset, buf[i].hits, buf[i].pattern, buf[i].step });
        now += n;
        done += n;
    }
    return v;
}

Sequencer hostSeq(int pattern = 0, int len = 16)
{
    Sequencer s;
    s.setSampleRate(kSr);
    s.setTempo(120);
    fill(s, pattern, HBD, len);
    s.selectPattern(pattern);
    return s;                                 // Clock::Host is the default
}

long long boundariesBefore(double ppqEnd) { return (long long)std::ceil(ppqEnd * 4.0 - 1e-9); } // 16ths in [0, ppqEnd)
} // namespace

TEST(sq_host_default_clock) { CHECK(Sequencer().clock() == Clock::Host, "HOST is the default, as in Def Box 55"); }

TEST(sq_host_16th_boundaries)
{
    auto s = hostSeq();
    long long now = 0;
    const auto v = runHost(s, now, 0.0, 120, 48000);
    CHECK(v.size() == 8, "8 sixteenths in one second at 120 BPM: " + std::to_string(v.size()));
    for (size_t i = 0; i < v.size(); ++i) CHECK(v[i].at == (long long)i * 6000 && v[i].step == (int)i, std::to_string(i));
    CHECK(s.running(), "running while the DAW plays");
}

TEST(sq_host_triplets_12step)
{
    auto s = hostSeq(1, 12);
    long long now = 0;
    const auto v = runHost(s, now, 0.0, 120, 56000);
    CHECK(v.size() == 7, std::to_string(v.size()));
    for (size_t i = 0; i < v.size(); ++i) CHECK(v[i].at == (long long)i * 8000, "triplet " + std::to_string(i));
}

TEST(sq_host_mid_step_start)
{
    auto s = hostSeq();
    long long now = 0;
    const auto v = runHost(s, now, 1.1, 120, 12000);
    CHECK(v.size() == 2, std::to_string(v.size()));
    if (v.size() == 2) {
        CHECK(v[0].at == 3600 && v[0].step == 5, "the first step waits for ppq 1.25: " + std::to_string(v[0].at));
        CHECK(v[1].at == 9600 && v[1].step == 6, "the next one a 16th later");
    }
}

TEST(sq_host_loop_jump_back)
{
    auto s = hostSeq();
    long long now = 0;
    const auto first = runHost(s, now, 0.0, 120, 48000);   // ppq 0 .. 2
    const long long at = now;
    const auto second = runHost(s, now, 1.0, 120, 24000);  // the DAW loops back to ppq 1
    CHECK(!second.empty() && second[0].at == at && second[0].step == 4, "the step at the loop point fires");
    for (auto* r : { &first, &second })
        for (size_t i = 1; i < r->size(); ++i) CHECK((*r)[i].at - (*r)[i - 1].at >= 6000, "no burst");
}

TEST(sq_host_tempo_change)
{
    auto s = hostSeq();
    long long now = 0;
    const auto a = runHost(s, now, 0.0, 120, 9000);
    CHECK(a.size() == 2 && a[1].at == 6000, "two steps at 120 BPM");
    const auto b = runHost(s, now, 9000 * ppqPerSample(120), 240, 6000);  // from ppq 0.375
    CHECK(!b.empty() && b[0].at == 9000 + 1500, "the next step on ppq 0.5 at the new tempo");
    for (size_t i = 1; i < b.size(); ++i) CHECK(b[i].at - b[i - 1].at == 3000, "16ths at 240 BPM");
}

TEST(sq_host_block_invariance)
{
    std::vector<std::vector<Ev>> runs;
    for (int block : { 1, 64, 1023 }) {
        auto s = hostSeq();
        fill(s, 1, HSD, 12);
        s.setMeasure(0, 0, 0); s.setMeasure(0, 1, 1); s.setDc(0, 1);
        s.setTarget(Play::Song, false);
        long long now = 0;
        runs.push_back(runHost(s, now, 0.37, 133, 200000, block));
    }
    CHECK(runs[0].size() > 30 && sameEvents(runs[0], runs[1]) && sameEvents(runs[0], runs[2]), "same steps for every block size");
}

TEST(sq_host_jitter_no_double_or_drop)
{
    // Hosts don't always report a position that advanced by exactly n x ppqPerSample: every step still fires once.
    auto s = hostSeq();
    const double pps = ppqPerSample(120);
    StepEvent buf[64];
    long long fired = 0, lastAt = -100000, minGap = 1LL << 40, sample = 0;
    uint32_t r = 1;
    for (int b = 0; b < 2800; ++b) {
        r = r * 1664525u + 1013904223u;
        const double jitter = ((double)(r >> 8) / 16777216.0 - 0.5) * pps;    // +-0.5 sample
        const HostTime h = hostAt(std::max(0.0, sample * pps + jitter));
        const int k = s.process(512, &h, buf, 64);
        for (int i = 0; i < k; ++i) { minGap = std::min(minGap, sample + buf[i].offset - lastAt); lastAt = sample + buf[i].offset; }
        fired += k;
        sample += 512;
    }
    CHECK(fired == boundariesBefore(sample * pps), "every step once: " + std::to_string(fired) + " vs " + std::to_string(boundariesBefore(sample * pps)));
    CHECK(minGap > 5000, "no double trigger: " + std::to_string(minGap));
}

TEST(sq_host_tempo_jump_midblock)
{
    // The real tempo flips between 90 and 180 BPM halfway through every block; the host reports the exact position
    // at each block start but only the tempo it had there.
    auto s = hostSeq();
    StepEvent buf[64];
    double ppq = 0.0, toldEnd = 0.0;
    long long fired = 0, lastAt = -100000, minGap = 1LL << 40, sample = 0;
    for (int b = 0; b < 2000; ++b) {
        const double bpmStart = (b % 2) ? 180.0 : 90.0, bpmMid = (b % 2) ? 90.0 : 180.0;
        const HostTime h = hostAt(ppq, bpmStart);
        const int k = s.process(512, &h, buf, 64);
        for (int i = 0; i < k; ++i) { minGap = std::min(minGap, sample + buf[i].offset - lastAt); lastAt = sample + buf[i].offset; }
        fired += k;
        toldEnd = ppq + 512 * ppqPerSample(bpmStart);
        ppq += 256 * ppqPerSample(bpmStart) + 256 * ppqPerSample(bpmMid);
        sample += 512;
    }
    CHECK(fired == boundariesBefore(toldEnd), "every step once: " + std::to_string(fired) + " vs " + std::to_string(boundariesBefore(toldEnd)));
    CHECK(minGap > 1500, "no double trigger: " + std::to_string(minGap));
}

TEST(sq_host_stuck_position)
{
    auto s = hostSeq();
    StepEvent buf[64];
    int fired = 0;
    const HostTime h = hostAt(0.25);
    for (int b = 0; b < 100; ++b) fired += s.process(512, &h, buf, 64);
    CHECK(fired == 1, "the step fires once, not every block: " + std::to_string(fired));
}

TEST(sq_host_loop_wrap_inside_block)
{
    // A 2-beat loop [0, 2) at 120 BPM is 48000 samples; 700-sample blocks put the wrap inside a block.
    auto s = hostSeq();
    const double pps = ppqPerSample(120);
    StepEvent buf[64];
    std::vector<long long> at;
    for (long long sample = 0; sample < 48000 * 3; sample += 700) {
        const HostTime h { true, true, std::fmod(sample * pps, 2.0), 120.0, true, 0.0, 2.0 };
        const int k = s.process(700, &h, buf, 64);
        for (int i = 0; i < k; ++i) if (sample + buf[i].offset < 48000 * 3) at.push_back(sample + buf[i].offset);
    }
    CHECK(at.size() == 24, "8 steps per pass, 3 passes: " + std::to_string(at.size()));
    for (size_t i = 0; i < at.size(); ++i) CHECK(std::llabs(at[i] - (long long)i * 6000) <= 1, "step " + std::to_string(i) + " on time");
}

TEST(sq_host_song_bars_absolute)
{
    auto s = hostSeq();
    for (int p : { 2, 3, 4 }) fill(s, p, HBD);
    s.setMeasure(0, 0, 2); s.setMeasure(0, 1, 3); s.setMeasure(0, 2, 4); s.setDc(0, 2);
    s.setSongPosition(1);                     // not used under HOST
    s.setTarget(Play::Song, false);
    long long now = 0;
    const auto v = runHost(s, now, 20.0, 120, 2 * 96000);  // bar 5, then bar 6
    CHECK(v.size() >= 17 && v[0].at == 0 && v[0].pattern == 4 && v[16].pattern == 2,
          "bar 5 plays measure 5 mod 3 = 3 (pattern 4), bar 6 measure 1 (pattern 2)");
}

TEST(sq_host_song_past_128_silent)
{
    auto s = hostSeq();
    for (int m = 0; m < kMeasures; ++m) s.setMeasure(0, m, 0);
    s.setTarget(Play::Song, false);
    long long now = 0;
    const auto v = runHost(s, now, 4.0 * 127, 120, 2 * 96000);
    for (const auto& e : v) CHECK(e.at < 96000 ? e.hits == HBD : e.hits == 0, "measure 128 plays; bars after it are silent");
}

TEST(sq_host_mixed_lengths_on_bars)
{
    auto s = hostSeq(1, 12);
    fill(s, 0, HBD);
    s.setMeasure(0, 0, 1); s.setMeasure(0, 1, 0); s.setDc(0, 1);
    s.setTarget(Play::Song, false);
    long long now = 0;
    const auto v = runHost(s, now, 0.0, 120, 4 * 96000);
    std::vector<long long> bars;
    for (const auto& e : v) if (e.step == 0) bars.push_back(e.at);
    CHECK((bars == std::vector<long long>{ 0, 96000, 192000, 288000 }), "every bar starts on the DAW's bar line");
}

TEST(sq_host_start_stop_ignored)
{
    auto s = hostSeq();
    long long now = 0;
    runHost(s, now, 0.0, 120, 10000);
    s.stop();
    CHECK(!runHost(s, now, 10000 * ppqPerSample(120), 120, 20000).empty(), "stop() doesn't stop the DAW's playback");
    auto t = hostSeq();
    StepEvent buf[64];
    const HostTime stopped = hostAt(0.0, 120, false);
    t.process(512, &stopped, buf, 64);
    t.start();
    CHECK(t.process(48000, &stopped, buf, 64) == 0 && !t.running(), "start() doesn't start a stopped DAW");
}

TEST(sq_host_invalid_midplay)
{
    auto s = hostSeq();
    const double pps = ppqPerSample(120);
    StepEvent buf[64];
    std::vector<Ev> v;
    long long sample = 0;
    for (int b = 0; b < 63; ++b) {
        HostTime h = hostAt(sample * pps);
        h.valid = b < 20 || b >= 23;              // three blocks without a valid position
        const int k = s.process(512, &h, buf, 64);
        for (int i = 0; i < k; ++i) v.push_back({ sample + buf[i].offset, buf[i].hits, buf[i].pattern, buf[i].step });
        sample += 512;
    }
    CHECK((long long)v.size() == boundariesBefore(sample * pps), "every step once: " + std::to_string(v.size()));
    for (size_t i = 0; i < v.size(); ++i) CHECK(v[i].step == (int)(i % 16), "in order");
    for (size_t i = 1; i < v.size(); ++i) CHECK(v[i].at - v[i - 1].at > 5000, "no double");
}

TEST(sq_host_hold_silent)
{
    auto s = hostSeq();
    s.setTarget(Play::Pattern, true);
    long long now = 0;
    CHECK(runHost(s, now, 0.0, 120, 96000).empty(), "STEP WRITE stays silent while the DAW plays");
}

TEST(sq_off_never_runs)
{
    auto s = hostSeq();
    s.setClock(Clock::Off);
    s.start();
    long long now = 0;
    CHECK(run(s, now, 48000).empty() && runHost(s, now, 0.0, 120, 48000).empty() && !s.running(), "OFF never runs");
}

TEST(sq_clock_switch_every_order)
{
    const Clock clocks[] = { Clock::Int, Clock::Host, Clock::Off };
    for (Clock a : clocks)
        for (Clock b : clocks) {
            if (a == b) continue;
            const std::string name = std::to_string((int)a) + "->" + std::to_string((int)b);
            auto s = hostSeq();
            s.setClock(a);
            s.start();
            long long now = 0;
            auto v = runHost(s, now, 0.0, 120, 31000);  // ppq 0 .. 1.2917, on the same timeline as the samples
            const size_t before = v.size();
            s.setClock(b);
            CHECK(!s.running(), name + ": switching stops playback at once");
            const auto after = runHost(s, now, 31000 * ppqPerSample(120), 120, 30000);
            if (b == Clock::Host)
                CHECK(!after.empty() && after[0].at == 36000 && after[0].step == 6, name + ": HOST picks up the DAW's next step");
            else
                CHECK(after.empty(), name + ": INT waits for START; OFF stays silent");
            v.insert(v.end(), after.begin(), after.end());
            for (size_t i = 1; i < v.size(); ++i) CHECK(v[i].at - v[i - 1].at >= 6000, name + ": no step repeated");
            CHECK(a == Clock::Off || before == 6, name + ": steps 0-5 played before the switch");
        }
}

// ---------------------------------------------------------------- Task 4: keys: modes, selection, step write, live play
#include "Keys.h"

namespace {
uint8_t press(Keys& k, Key key)
{
    const uint8_t h = k.handle({ 0, key, true });
    k.handle({ 0, key, false });
    return h;
}

uint8_t shifted(Keys& k, Key key)
{
    k.handle({ 0, Key::Shift, true });
    const uint8_t h = press(k, key);
    k.handle({ 0, Key::Shift, false });
    return h;
}

// The manual's step-write example (owner's manual pp. 14-16): bass drum on every beat of pattern A1.
void manualStepWrite(Keys& k)
{
    shifted(k, Key::N4);                      // STEP WRITE
    press(k, Key::Bank); press(k, Key::Bank); // C -> D -> A
    press(k, Key::N1);                        // A1
    press(k, Key::BD);
    for (int beat = 0; beat < 4; ++beat) {
        press(k, Key::Start);
        for (int i = 0; i < 3; ++i) press(k, Key::Stop);
    }
}
} // namespace

TEST(sq_keys_start_state)
{
    Sequencer s;
    Keys k(s);
    const Display d = k.display();
    CHECK(k.mode() == Mode::PatternPlay && d.bank == 2 && d.number == 1 && s.selectedPattern() == 16, "pattern play, C1");
    CHECK(d.song == 0 && d.measure == 0 && d.bottomRow == HAC && d.cursorStep == -1, "song I, 000, AC row, no cursor");
}

TEST(sq_keys_manual_step_write)
{
    Sequencer s;
    s.setClock(Clock::Int);
    Keys k(s);
    manualStepWrite(k);
    const Pattern& p = s.pattern(0);
    for (int i = 0; i < 16; ++i) CHECK(p.steps[(size_t)i] == (i % 4 == 0 ? HBD : 0), "step " + std::to_string(i));
    CHECK(!s.running(), "START writes, it doesn't start, in STEP WRITE");
    shifted(k, Key::N2);
    CHECK(k.mode() == Mode::PatternPlay, "PATTERN PLAY");
    press(k, Key::Start);
    CHECK(s.running() && s.selectedPattern() == 0, "the written pattern plays");
}

TEST(sq_keys_display)
{
    Sequencer s;
    Keys k(s);
    manualStepWrite(k);
    const Display d = k.display();
    for (int i = 0; i < 16; ++i) CHECK(d.grid[3][(size_t)i] == (i % 4 == 0), "BD row " + std::to_string(i));
    CHECK(d.cursorStep == 0 && d.cursorRow == 3 && d.bank == 0 && d.number == 1 && d.mode == Mode::StepWrite && d.measure == 0,
          "cursor back at step 1 on the BD row, A1, STEP WRITE");
    CHECK(d.length == 16, "16-step marker");
}

TEST(sq_keys_step_write_rows)
{
    Sequencer s;
    Keys k(s);
    shifted(k, Key::N4);
    press(k, Key::N1);
    press(k, Key::SD);
    press(k, Key::Start);
    CHECK(k.display().cursorRow == 2 && k.display().cursorStep == 1, "SD row, cursor moved");
    const uint8_t h = press(k, Key::CP);
    const Display d = k.display();
    CHECK(h == HCP && d.cursorRow == 4 && d.bottomRow == HCP && d.cursorStep == 0, "CP: bottom row, cursor back to 1, sounds");
    CHECK(press(k, Key::Accent) == 0 && k.display().bottomRow == HAC, "ACCENT selects the AC row and sounds nothing");
}

TEST(sq_keys_stop_clears)
{
    Sequencer s;
    Keys k(s);
    shifted(k, Key::N4);
    press(k, Key::Bank); press(k, Key::Bank);
    press(k, Key::N1);
    press(k, Key::BD);
    press(k, Key::Start);
    for (int i = 0; i < 15; ++i) press(k, Key::Stop);   // round to step 1 again
    CHECK(k.display().cursorStep == 0 && s.pattern(0).steps[0] == HBD, "wrapped after 16 steps");
    press(k, Key::Stop);
    CHECK(s.pattern(0).steps[0] == 0, "STOP clears the dot under the cursor");
}

TEST(sq_keys_pattern_clear)
{
    Sequencer s;
    Keys k(s);
    manualStepWrite(k);
    shifted(k, Key::N7);
    CHECK(s.pattern(0).steps == (std::array<uint8_t, 16>{}), "PATTERN CLEAR empties A1");
    press(k, Key::Bank); press(k, Key::Bank);           // A -> B -> C
    press(k, Key::N1);
    const Pattern before = s.pattern(16);
    shifted(k, Key::N7);
    press(k, Key::BD);
    press(k, Key::Start);
    CHECK(s.pattern(16).steps == before.steps, "a preset can't be cleared or written");
    CHECK(k.display().cursorStep == 1, "the cursor still moves on a preset");
}

TEST(sq_keys_12_16)
{
    Sequencer s;
    Keys k(s);
    shifted(k, Key::N4);
    press(k, Key::Bank); press(k, Key::Bank);
    press(k, Key::N1);
    s.setStep(0, 14, HSD, true);
    shifted(k, Key::N6);
    CHECK(s.pattern(0).length == 12 && k.display().length == 12, "12 steps");
    for (int i = 0; i < 12; ++i) press(k, Key::Stop);
    CHECK(k.display().cursorStep == 0, "the cursor wraps after 12");
    shifted(k, Key::N6);
    CHECK(s.pattern(0).length == 16 && s.pattern(0).steps[14] == HSD, "16 again, steps 13-16 kept");
}

TEST(sq_keys_modes_ignored_running)
{
    Sequencer s;
    s.setClock(Clock::Int);
    Keys k(s);
    press(k, Key::Start);
    CHECK(s.running(), "running");
    shifted(k, Key::N4);
    CHECK(k.mode() == Mode::PatternPlay, "mode keys are ignored while running");
    press(k, Key::Stop);
    shifted(k, Key::N4);
    CHECK(k.mode() == Mode::StepWrite, "and work when stopped");
}

TEST(sq_keys_host_mode_at_bar)
{
    auto s = hostSeq();
    Keys k(s);
    long long now = 0;
    runHost(s, now, 0.0, 120, 10000);
    shifted(k, Key::N4);
    CHECK(k.mode() == Mode::PatternPlay, "the DAW plays: the new mode waits for the bar line");
    const auto v = runHost(s, now, 10000 * ppqPerSample(120), 120, 96000);
    CHECK(k.mode() == Mode::StepWrite, "STEP WRITE from the bar line");
    for (const auto& e : v) CHECK(e.at < 96000, "and the steps stop there");
}

TEST(sq_keys_live_play)
{
    Sequencer s;
    Keys k(s);
    CHECK(press(k, Key::BD) == HBD, "BD sounds");
    k.handle({ 0, Key::Accent, true });
    CHECK(press(k, Key::SD) == (HSD | HAC), "ACCENT held: an accented hit");
    k.handle({ 0, Key::Accent, false });
    CHECK(press(k, Key::Accent) == 0, "ACCENT alone sounds nothing");
    shifted(k, Key::N1);
    CHECK(press(k, Key::CY) == HCY, "SONG PLAY: keys play live too");
}

TEST(sq_keys_bank_cycle)
{
    Sequencer s;
    Keys k(s);
    const int expect[] = { 3, 0, 1, 2 };
    for (int b : expect) { press(k, Key::Bank); CHECK(k.display().bank == b, std::to_string(b)); }
    press(k, Key::Bank);
    press(k, Key::N3);
    CHECK(s.selectedPattern() == 26 && k.display().number == 3, "D3");
}

// ---------------------------------------------------------------- Task 5: tap write, song write, song play
namespace {
// Runs the sequencer with the keys layer between, as Machine will: onStep on every step, then advance.
std::vector<Ev> runKeys(Sequencer& s, Keys& k, long long& now, long long samples, int block = 512)
{
    std::vector<Ev> v;
    StepEvent buf[64];
    for (long long done = 0; done < samples;) {
        const int n = (int)std::min<long long>(block, samples - done);
        const int c = s.process(n, nullptr, buf, 64);
        for (int i = 0; i < c; ++i) {
            k.onStep(buf[i]);
            v.push_back({ now + buf[i].offset, buf[i].hits, buf[i].pattern, buf[i].step });
        }
        k.advance(n);
        now += n;
        done += n;
    }
    return v;
}

// TAP WRITE on pattern A1 (index 0), own clock at 120 BPM, running from sample 0.
Sequencer tapSeq()
{
    Sequencer s;
    s.setClock(Clock::Int);
    s.setSampleRate(48000);
    s.setTempo(120);
    return s;
}

void tapSetup(Sequencer& s, Keys& k)
{
    shifted(k, Key::N5);
    press(k, Key::Bank); press(k, Key::Bank);
    press(k, Key::N1);
    press(k, Key::Start);
}
} // namespace

TEST(sq_keys_tap_write_rounds)
{
    auto s = tapSeq();
    Keys k(s);
    tapSetup(s, k);
    s.setStep(0, 3, HSD, true);
    long long now = 0;
    runKeys(s, k, now, 13800);                  // 0.3 of a step after step 2 (12000)
    CHECK(press(k, Key::BD) == HBD, "the tap sounds");
    CHECK(s.pattern(0).steps[2] == HBD, "rounded back to step 3");
    runKeys(s, k, now, 16200 - 13800);          // 0.7 of a step after step 2
    press(k, Key::BD);
    CHECK(s.pattern(0).steps[3] == (HSD | HBD), "rounded forward to step 4");
    const auto v = runKeys(s, k, now, 96000 - 16200 + 100);
    bool sawStep3 = false;
    for (const auto& e : v)
        if (e.step == 3 && e.at < 96000) { sawStep3 = true; CHECK(e.hits == HSD, "step 4 plays its snare, not the tapped kick again"); }
    CHECK(sawStep3, "step 4 still fires");
    const auto w = runKeys(s, k, now, 24000);
    CHECK(std::any_of(w.begin(), w.end(), [](const Ev& e) { return e.step == 3 && e.hits == (HSD | HBD); }), "both next bar");
}

TEST(sq_keys_tap_accent)
{
    auto s = tapSeq();
    Keys k(s);
    tapSetup(s, k);
    long long now = 0;
    runKeys(s, k, now, 6000 * 5 + 100);         // just after step 6
    k.handle({ 0, Key::Accent, true });
    CHECK(press(k, Key::SD) == (HSD | HAC), "an accented live hit");
    k.handle({ 0, Key::Accent, false });
    CHECK(s.pattern(0).steps[5] == (HSD | HAC), "written with its accent");
    runKeys(s, k, now, 12000);                  // just after step 8
    CHECK(press(k, Key::Accent) == 0 && s.pattern(0).steps[7] == HAC, "ACCENT alone writes an accent, sounds nothing");
}

TEST(sq_keys_tap_preset_refused)
{
    auto s = tapSeq();
    Keys k(s);
    shifted(k, Key::N5);
    press(k, Key::N1);                          // C1
    press(k, Key::Start);
    long long now = 0;
    runKeys(s, k, now, 6100);
    const Pattern before = s.pattern(16);
    CHECK(press(k, Key::CY) == HCY && s.pattern(16).steps == before.steps, "the tap sounds; the preset is unchanged");
}

TEST(sq_keys_tap_hold7_erase)
{
    auto s = tapSeq();
    Keys k(s);
    fill(s, 0, HBD);
    s.setStep(0, 3, HSD, true);
    tapSetup(s, k);
    long long now = 0;
    runKeys(s, k, now, 1000);                   // step 1 played
    k.handle({ 0, Key::N7, true });
    CHECK(k.handle({ 0, Key::BD, true }) == 0, "erasing doesn't sound");
    const auto v = runKeys(s, k, now, 30000);   // steps 2-6
    k.handle({ 0, Key::BD, false });
    k.handle({ 0, Key::N7, false });
    for (int i = 0; i < 16; ++i)
        CHECK((s.pattern(0).steps[(size_t)i] & HBD) == (i >= 1 && i <= 5 ? 0 : HBD), "step " + std::to_string(i));
    CHECK(s.pattern(0).steps[3] == HSD, "other rows stay");
    for (const auto& e : v) CHECK((e.hits & HBD) == 0, "the erased kicks don't sound");
    CHECK(s.selectedPattern() == 0, "releasing 7 after erasing doesn't select pattern 7");
}

TEST(sq_keys_number_release_select)
{
    auto s = tapSeq();
    Keys k(s);
    tapSetup(s, k);
    long long now = 0;
    runKeys(s, k, now, 10000);
    k.handle({ 0, Key::N3, true });
    CHECK(s.selectedPattern() == 0, "not on the press");
    k.handle({ 0, Key::N3, false });
    CHECK(s.selectedPattern() == 2 && s.playingPattern() == 0, "on the release, played from the bar line");
}

TEST(sq_keys_manual_song_write)
{
    Sequencer s;
    s.setClock(Clock::Int);
    Keys k(s);
    shifted(k, Key::N3);                        // SONG WRITE
    shifted(k, Key::N8);                        // MEASURE RESET
    press(k, Key::Bank); press(k, Key::Bank);
    press(k, Key::N1); press(k, Key::OH);       // A1, ENTER
    press(k, Key::N2); press(k, Key::OH);       // A2, ENTER
    press(k, Key::N3); press(k, Key::CH); press(k, Key::OH); // A3, D.C., ENTER
    const Song& song = s.song(0);
    CHECK(song.measures[0] == 0 && song.measures[1] == 1 && song.measures[2] == 2 && song.measures[3] == kEmptyMeasure, "measures");
    CHECK(song.dc == 2 && s.songPosition() == 3 && k.display().measure == 4, "D.C. on measure 3, now at measure 4");
}

TEST(sq_keys_manual_song_play)
{
    Sequencer s;
    s.setClock(Clock::Int);
    s.setSampleRate(48000);
    s.setTempo(120);
    Keys k(s);
    shifted(k, Key::N3);
    press(k, Key::Bank); press(k, Key::Bank);
    press(k, Key::N1); press(k, Key::OH);
    press(k, Key::N2); press(k, Key::OH);
    press(k, Key::N3); press(k, Key::CH); press(k, Key::OH);
    shifted(k, Key::N1);                        // SONG PLAY
    shifted(k, Key::N8);
    press(k, Key::Start);
    long long now = 0;
    const auto v = runKeys(s, k, now, 4 * 96000);
    std::vector<int> bars;
    for (const auto& e : v) if (e.step == 0) bars.push_back(e.pattern);
    CHECK((bars == std::vector<int>{ 0, 1, 2, 0 }), "the song loops at its D.C.");
}

TEST(sq_keys_measure_up_down)
{
    Sequencer s;
    Keys k(s);
    shifted(k, Key::N3);
    press(k, Key::SD); press(k, Key::SD); press(k, Key::SD);
    press(k, Key::BD);
    CHECK(s.songPosition() == 2, "UP x3, DOWN: measure 3");
    for (int i = 0; i < 5; ++i) press(k, Key::BD);
    CHECK(s.songPosition() == 0, "DOWN stops at measure 1");
    shifted(k, Key::N8);
    CHECK(s.songPosition() == 0, "MEASURE RESET");
}

TEST(sq_keys_measure_fast_forward)
{
    Sequencer s;
    s.setSampleRate(48000);
    Keys k(s);
    k.setSampleRate(48000);
    shifted(k, Key::N3);
    k.handle({ 0, Key::BD, true });
    k.handle({ 0, Key::SD, true });
    const int from = s.songPosition();
    for (int i = 0; i < 48000 / 480; ++i) k.advance(480);
    k.handle({ 0, Key::SD, false });
    k.handle({ 0, Key::BD, false });
    CHECK(std::abs(s.songPosition() - from - 10) <= 1, "about 10 measures a second: " + std::to_string(s.songPosition() - from));
    k.advance(48000);
    CHECK(std::abs(s.songPosition() - from - 10) <= 1, "stops on release");
}

TEST(sq_keys_song_toggle)
{
    Sequencer s;
    Keys k(s);
    shifted(k, Key::N3);
    shifted(k, Key::Bank);
    CHECK(s.selectedSong() == 1 && k.display().song == 1, "song II");
    shifted(k, Key::Bank);
    CHECK(s.selectedSong() == 0 && k.display().song == 0, "song I");
}

TEST(sq_keys_song_write_keys_silent)
{
    Sequencer s;
    Keys k(s);
    shifted(k, Key::N3);
    for (Key key : { Key::OH, Key::CH, Key::BD, Key::SD, Key::CY, Key::CP, Key::Accent })
        CHECK(press(k, key) == 0, "SONG WRITE's keys sound nothing");
}

TEST(sq_keys_song_write_while_playing)
{
    Sequencer s;
    s.setClock(Clock::Int);
    Keys k(s);
    shifted(k, Key::N3);
    press(k, Key::Bank); press(k, Key::Bank);
    press(k, Key::N4);
    press(k, Key::Start);                       // plays A4 so the user hears what ENTER writes
    CHECK(s.running() && s.playingPattern() == 3, "the selected pattern loops");
    press(k, Key::OH);
    CHECK(s.song(0).measures[0] == 3 && s.songPosition() == 1, "ENTER works while it plays");
}

// ---------------------------------------------------------------- Task 6: Machine
#include "Machine.h"
#include <memory>
#include <thread>

namespace {
struct AbsKey { long long at; Key key; bool down; };
struct AbsHit { long long at; uint8_t hits; };

// Runs a machine for `samples` in blocks of `block`, feeding key events at absolute times; collects what reached
// the engine. host: playing from ppq 0 at 120 BPM when true.
std::vector<AbsHit> runMachine(Machine& m, long long samples, int block, const std::vector<AbsKey>& keys,
                               bool host = false, long long* now = nullptr, std::vector<float>* audio = nullptr)
{
    std::vector<AbsHit> v;
    std::vector<float> main((size_t)block);
    std::vector<KeyEvent> ev;
    long long t0 = now ? *now : 0;
    size_t ki = 0;
    while (ki < keys.size() && keys[ki].at < t0) ++ki;
    for (long long done = 0; done < samples;) {
        const int n = (int)std::min<long long>(block, samples - done);
        const long long at = t0 + done;
        ev.clear();
        while (ki < keys.size() && keys[ki].at < at + n) { ev.push_back({ (int)(keys[ki].at - at), keys[ki].key, keys[ki].down }); ++ki; }
        const HostTime h = hostAt(at * ppqPerSample(120));
        m.process(main.data(), nullptr, n, ev.data(), (int)ev.size(), host ? &h : nullptr);
        int c = 0;
        const Fired* f = m.lastHits(c);
        for (int i = 0; i < c; ++i) v.push_back({ at + f[i].offset, f[i].hits });
        if (audio) audio->insert(audio->end(), main.begin(), main.begin() + n);
        done += n;
    }
    if (now) *now = t0 + samples;
    return v;
}

std::unique_ptr<Machine> intMachine()
{
    auto m = std::make_unique<Machine>();
    CHECK(m->prepare(48000), "prepare");
    m->setClock(Clock::Int);
    m->setTempo(120);
    return m;
}

bool sameHits(const std::vector<AbsHit>& a, const std::vector<AbsHit>& b)
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (a[i].at != b[i].at || a[i].hits != b[i].hits) return false;
    return true;
}

// Selects A1 and starts it (PATTERN PLAY) at sample 0.
std::vector<AbsKey> startA1() { return { { 0, Key::Bank, true }, { 0, Key::Bank, false }, { 0, Key::Bank, true },
                                         { 0, Key::Bank, false }, { 0, Key::N1, true }, { 0, Key::N1, false },
                                         { 0, Key::Start, true }, { 0, Key::Start, false } }; }
} // namespace

TEST(sq_machine_steps_reach_engine)
{
    auto m = intMachine();
    m->sequencer().setStep(0, 0, HBD, true);
    std::vector<float> audio;
    const auto v = runMachine(*m, 9600, 512, startA1(), false, nullptr, &audio);
    CHECK(v.size() == 1 && v[0].at == 0 && v[0].hits == HBD, "step 1's kick reaches the engine at sample 0");
    float peak = 0;
    for (float x : audio) peak = std::max(peak, std::fabs(x));
    CHECK(peak > 0.05f, "and sounds: " + std::to_string(peak));
}

TEST(sq_machine_key_on_step_order)
{
    std::vector<std::vector<AbsHit>> runs;
    for (int block : { 1, 64, 512 }) {
        auto m = intMachine();
        std::vector<AbsKey> keys = { { 0, Key::Shift, true }, { 0, Key::N5, true }, { 0, Key::N5, false }, { 0, Key::Shift, false } };
        for (const auto& k : startA1()) keys.push_back(k);
        keys.push_back({ 24000, Key::BD, true });  // exactly when step 5 fires
        keys.push_back({ 24010, Key::BD, false });
        runs.push_back(runMachine(*m, 96000 + 24001, block, keys));
        CHECK(m->sequencer().pattern(0).steps[4] == HBD, "the tap is written at step 5");
    }
    const auto& v = runs[0];
    CHECK(v.size() == 2 && v[0].at == 24000 && v[0].hits == HBD && v[1].at == 120000, "heard once now, then from the pattern");
    CHECK(sameHits(runs[0], runs[1]) && sameHits(runs[0], runs[2]), "the same in blocks of 1, 64 and 512");
}

TEST(sq_machine_block_invariance)
{
    std::vector<std::vector<AbsHit>> runs;
    for (int block : { 1, 64, 512 }) {
        auto m = intMachine();
        m->setTempo(300);
        auto& s = m->sequencer();
        s.setStep(0, 0, HBD, true); s.setStep(0, 8, HSD, true); s.setStep(1, 4, HCH, true);
        std::vector<AbsKey> keys = startA1();
        keys.push_back({ 5000, Key::N2, true }); keys.push_back({ 5003, Key::N2, false }); // A2 from bar 2
        keys.push_back({ 7777, Key::CP, true }); keys.push_back({ 7800, Key::CP, false }); // a live clap
        runs.push_back(runMachine(*m, 2 * 38400, block, keys));
    }
    CHECK(runs[0].size() == 4, std::to_string(runs[0].size()));
    CHECK(sameHits(runs[0], runs[1]) && sameHits(runs[0], runs[2]), "the same in blocks of 1, 64 and 512");
}

TEST(sq_machine_no_alloc)
{
    auto m = intMachine();
    m->setClock(Clock::Host);
    for (int i = 0; i < 16; ++i) m->sequencer().setStep(16 - 16, i, HBD | HCH, true);
    std::vector<float> main(512);
    const KeyEvent keys[] = { { 100, Key::SD, true }, { 200, Key::SD, false }, { 300, Key::Bank, true },
                              { 301, Key::Bank, false }, { 400, Key::N1, true }, { 401, Key::N1, false } };
    HostTime h = hostAt(0.0);
    m->process(main.data(), nullptr, 512, nullptr, 0, &h);  // warm-up
    const long long before = g_news.load();
    for (int b = 1; b < 200; ++b) {
        h = hostAt(b * 512 * ppqPerSample(120));
        m->process(main.data(), nullptr, 512, b % 10 == 0 ? keys : nullptr, b % 10 == 0 ? 6 : 0, &h);
    }
    CHECK(g_news.load() == before, "no allocation in process (" + std::to_string(g_news.load() - before) + ")");
}

TEST(sq_machine_display_snapshot)
{
    auto m = intMachine();
    runMachine(*m, 512, 512, { { 0, Key::Shift, true }, { 0, Key::N4, true }, { 1, Key::N4, false }, { 1, Key::Shift, false },
                               { 2, Key::SD, true }, { 3, Key::SD, false } });
    Display d;
    std::thread([&] { d = m->display(); }).join();
    CHECK(d.mode == Mode::StepWrite && d.cursorRow == 2 && d.cursorStep == 0 && d.bank == 2, "read from another thread");
}

TEST(sq_machine_save_load)
{
    auto m = intMachine();
    Sequencer other;
    other.setStep(5, 7, HCY, true);
    other.setMeasure(1, 3, 5);
    const std::string hex = memoryToHex(other.memory());
    bool first = false, second = true, bad = true;
    std::thread([&] { first = m->fromHex(hex); second = m->fromHex(hex); bad = m->fromHex("01zz"); }).join();
    CHECK(first && second && !bad, "staged; a second load replaces the first; bad input refused");
    CHECK(m->sequencer().pattern(5).steps[7] == 0, "not applied before the next block");
    runMachine(*m, 64, 64, {});
    CHECK(m->sequencer().pattern(5).steps[7] == HCY && m->sequencer().song(1).measures[3] == 5, "applied by process()");
    std::string saved;
    std::thread([&] { saved = m->toHex(); }).join();
    CHECK(saved == hex, "toHex() gives the published memory");
    CHECK(m->fromHex(hex), "a new load is accepted once the last one is in");
}

TEST(sq_machine_load_while_playing)
{
    auto m = intMachine();
    auto& s = m->sequencer();
    for (int i = 0; i < 16; ++i) s.setStep(0, i, HBD, true);
    s.setMeasure(0, 0, 0); s.setMeasure(0, 1, 0); s.setMeasure(0, 2, 0); s.setDc(0, 5);
    long long now = 0;
    runMachine(*m, 30000, 512, { { 0, Key::Shift, true }, { 0, Key::N1, true }, { 0, Key::N1, false }, { 0, Key::Shift, false },
                                 { 0, Key::Start, true }, { 0, Key::Start, false } }, false, &now);
    Sequencer other;
    for (int i = 0; i < 12; ++i) other.setStep(0, i, HBD, true);
    other.setLength(0, 12);
    other.setMeasure(0, 0, 0); other.setMeasure(0, 1, 0); other.setDc(0, 5);
    CHECK(m->fromHex(memoryToHex(other.memory())), "loaded mid-bar");
    const auto v = runMachine(*m, 4 * 96000, 512, {}, false, &now);
    std::vector<long long> bar2;
    for (const auto& h : v) if (h.at >= 96000 && h.at < 192000) bar2.push_back(h.at);
    CHECK(bar2.size() == 12 && bar2.front() == 96000, "the next bar plays the loaded 12-step pattern on the bar line");
    for (size_t i = 1; i < bar2.size(); ++i) CHECK(bar2[i] - bar2[i - 1] == 8000, "triplet spacing");
    CHECK(m->sequencer().running(), "measures 2-6 (empty after the load) keep it running");
}

// ---------------------------------------------------------------- Task 7: our 16 presets
#include "Presets.h"
#include <cstring>

TEST(sq_presets_well_formed)
{
    for (int i = 0; i < 16; ++i) {
        const Preset& p = preset(i);
        const std::string name = p.name ? p.name : "";
        CHECK(!name.empty() && p.bpm >= 45 && p.bpm <= 300, "preset " + std::to_string(i));
        CHECK(p.length == ((i == 11 || i == 12) ? 12 : 16), name + ": D4 and D5 are 12 steps, the rest 16");
        for (const char* row : p.rows) {
            bool ok = row && (int)std::strlen(row) == p.length;
            for (int c = 0; ok && c < p.length; ++c) ok = row[c] == 'x' || row[c] == '.';
            CHECK(ok, name + ": every row is `length` characters of x and .");
        }
    }
}

TEST(sq_presets_every_row_used)
{
    uint8_t used = 0;
    bool chAndOh = false;
    for (int i = 0; i < 16; ++i)
        for (uint8_t b : presetPattern(i).steps) {
            used |= b;
            chAndOh = chAndOh || ((b & (HCH | HOH)) == (HCH | HOH));
        }
    CHECK(used == 0x7F, "every row is used somewhere");
    CHECK(chAndOh, "some step has CH and OH together (the accented closed hat)");
}

TEST(sq_presets_match_charts)
{
    const uint8_t rowHit[7] = { HCH, HOH, HSD, HBD, HAC, HCY, HCP };
    Sequencer s;
    for (int i = 0; i < 16; ++i) {
        const Preset& p = preset(i);
        Pattern want;
        want.length = (uint8_t)p.length;
        for (int r = 0; r < 7; ++r)
            for (int c = 0; c < p.length; ++c) if (p.rows[r][c] == 'x') want.steps[(size_t)c] |= rowHit[r];
        CHECK(presetPattern(i).steps == want.steps && presetPattern(i).length == want.length, std::string(p.name));
        CHECK(s.pattern(16 + i).steps == want.steps, std::string(p.name) + " in bank " + (i < 8 ? "C" : "D"));
    }
}

// ---------------------------------------------------------------- Final review fixes
TEST(sq_fix_tempo_up_no_burst)
{
    // Speeding up while running: steps whose new time has passed must not all fire at once.
    auto s = intSeq(60);                        // a 16th is 12000 samples
    fill(s, 0, HBD);
    s.selectPattern(0);
    s.start();
    long long now = 0;
    auto v = run(s, now, 34304);                // steps 0-2 fired
    s.setTempo(240);
    const auto rest = run(s, now, 48000);
    v.insert(v.end(), rest.begin(), rest.end());
    for (size_t i = 1; i < v.size(); ++i)
        CHECK(v[i].at - v[i - 1].at >= 3000, "no stacked steps: " + std::to_string(v[i - 1].at) + " then " + std::to_string(v[i].at));
    CHECK(v.size() > 3 && v[3].step == 3 && v[3].at == 34304, "the next step plays at once, then at the new tempo");
}

TEST(sq_fix_tempo_same_value_no_drift)
{
    auto render = [](int block) {
        auto s = intSeq(133);
        fill(s, 0, HBD);
        s.selectPattern(0);
        s.start();
        long long now = 0;
        std::vector<Ev> v;
        for (int i = 0; i < 2000; ++i) {
            s.setTempo(133);                    // as a host parameter would, every block
            const auto e = run(s, now, block, block);
            v.insert(v.end(), e.begin(), e.end());
        }
        return v;
    };
    const auto a = render(64), b = render(512);
    std::vector<Ev> a2;
    for (const auto& e : a) if (e.at < 2000LL * 64) a2.push_back(e);
    std::vector<Ev> b2;
    for (const auto& e : b) if (e.at < 2000LL * 64) b2.push_back(e);
    CHECK(!a2.empty() && sameEvents(a2, b2), "setting the same tempo every block changes nothing");
}

TEST(sq_fix_host_mode_when_daw_stops)
{
    auto s = hostSeq();
    Keys k(s);
    long long now = 0;
    runHost(s, now, 0.0, 120, 10000);
    shifted(k, Key::N4);                        // STEP WRITE, waiting for the bar line
    StepEvent buf[64];
    const HostTime stopped = hostAt(10000 * ppqPerSample(120), 120, false);
    s.process(512, &stopped, buf, 64);
    k.advance(512);
    CHECK(k.mode() == Mode::StepWrite, "the DAW stopped before the bar line: the requested mode applies now");
    press(k, Key::SD);
    CHECK(k.display().cursorRow == 2, "and the keys act in it");
}

TEST(sq_fix_save_before_process)
{
    auto m = std::make_unique<Machine>();
    Sequencer a, b;
    a.setStep(2, 3, HSD, true);
    b.setStep(4, 5, HCP, true);
    const std::string ha = memoryToHex(a.memory()), hb = memoryToHex(b.memory());
    CHECK(m->fromHex(ha), "loaded before prepare");
    CHECK(m->toHex() == ha, "a save before any process() gives what was loaded");
    CHECK(m->prepare(48000), "prepare");
    CHECK(m->sequencer().pattern(2).steps[3] == HSD, "prepare applies a staged load");
    CHECK(m->fromHex(ha) && m->fromHex(hb), "a newer load replaces a pending one");
    CHECK(m->toHex() == hb, "and is what a save gives");
    runMachine(*m, 64, 64, {});
    CHECK(m->sequencer().pattern(4).steps[5] == HCP && m->sequencer().pattern(2).steps[3] == 0, "the newest load is applied");
    CHECK(m->toHex() == hb, "and published");
}

TEST(sq_fix_two_reader_threads)
{
    auto m = intMachine();
    m->sequencer().setStep(0, 0, HBD, true);
    std::vector<float> first(64);
    m->process(first.data(), nullptr, 64, nullptr, 0, nullptr); // publishes the step
    std::atomic<bool> stop { false };
    std::atomic<int> bad { 0 };
    const std::string want = memoryToHex(m->sequencer().memory());
    std::thread saver([&] { while (!stop) if (m->toHex() != want) ++bad; });
    std::thread panel([&] { while (!stop) if (m->display().bank != 2) ++bad; });
    std::vector<float> main(64);
    for (int i = 0; i < 20000; ++i) m->process(main.data(), nullptr, 64, nullptr, 0, nullptr);
    stop = true;
    saver.join();
    panel.join();
    CHECK(bad == 0, "two reader threads never see a torn or wrong copy: " + std::to_string(bad.load()));
}

TEST(sq_fix_key_offset_past_block)
{
    auto m = intMachine();
    const KeyEvent keys[] = { { 0, Key::Shift, true }, { 0, Key::N4, true }, { 0, Key::N4, false }, { 0, Key::Shift, false },
                              { 0, Key::Bank, true }, { 0, Key::Bank, false }, { 0, Key::Bank, true }, { 0, Key::Bank, false },
                              { 0, Key::N1, true }, { 0, Key::N1, false }, { 0, Key::BD, true }, { 0, Key::BD, false },
                              { 512, Key::Start, true } };
    std::vector<float> main(512);
    m->process(main.data(), nullptr, 512, keys, 13, nullptr);
    CHECK(m->sequencer().pattern(0).steps[0] == HBD, "a key event at offset n is applied at the block's last sample, not dropped");
}

// ---------------------------------------------------------------- App piece: MIDI hits
TEST(sq_play_hit_sounds_not_fired)
{
    auto m = intMachine();
    CHECK(m->playHit(HBD, 10), "queued");
    std::vector<float> main(512);
    float peak = 0;
    for (int b = 0; b < 10; ++b) {
        m->process(main.data(), nullptr, 512, nullptr, 0, nullptr);
        for (float x : main) peak = std::max(peak, std::fabs(x));
        int c = -1;
        m->lastHits(c);
        CHECK(c == 0, "a MIDI hit is not in lastHits");
    }
    CHECK(peak > 0.005f, "a MIDI hit sounds: " + std::to_string(peak));
}

TEST(sq_play_hit_flood_keeps_steps)
{
    auto m = intMachine();
    m->sequencer().setStep(0, 0, HBD, true);
    for (int i = 0; i < 300; ++i) m->playHit(HSD, i);
    const auto v = runMachine(*m, 512, 512, startA1());
    CHECK(v.size() == 1 && v[0].at == 0 && v[0].hits == HBD, "300 MIDI hits in the block don't push out step 1's kick");
}
