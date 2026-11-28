// Def Box 110 engine tests. Plain C++: prints ALL PASS and exits 0, or lists failures and exits 1.
// Usage: engine_tests [name-filter]
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace {
struct TestCase { const char* name; void (*fn)(); };
std::vector<TestCase>& registry() { static std::vector<TestCase> r; return r; }
int g_failures = 0;
const char* g_current = "";
struct Registrar { Registrar(const char* n, void (*f)()) { registry().push_back({n, f}); } };
std::filesystem::path g_buildDir = "build"; // set from argv[0] in main
constexpr double kPi = 3.14159265358979323846;
}

#define TEST(name) \
    static void name(); \
    static Registrar reg_##name(#name, name); \
    static void name()

#define CHECK(cond, msg) \
    do { if (!(cond)) { ++g_failures; std::printf("FAIL %s:%d [%s] %s: %s\n", __FILE__, __LINE__, g_current, #cond, std::string(msg).c_str()); } } while (0)

#define CHECK_NEAR(a, b, tol, msg) \
    do { double a_ = (a), b_ = (b); if (!(std::fabs(a_ - b_) <= (tol))) { ++g_failures; \
        std::printf("FAIL %s:%d [%s] %s=%g vs %s=%g (tol %g): %s\n", __FILE__, __LINE__, g_current, #a, a_, #b, b_, (double)(tol), std::string(msg).c_str()); } } while (0)

TEST(harness_runs) { CHECK(true, ""); }

// ---------------------------------------------------------------- Signal helpers (from Def Box 55)
namespace {
float peakAbs(const std::vector<float>& x)
{
    float p = 0;
    for (float s : x) p = std::max(p, std::fabs(s));
    return p;
}

int onsetIndex(const std::vector<float>& x)
{
    const float thr = 0.05f * peakAbs(x);
    for (size_t i = 0; i < x.size(); ++i) if (std::fabs(x[i]) > thr) return (int)i;
    return 0;
}

// Strongest frequency in [lo, hi]: naive Hann-windowed DFT from onset, 1 Hz steps (10 Hz above 2 kHz).
double peakHz(const std::vector<float>& x, double sr, double lo, double hi)
{
    const int start = onsetIndex(x);
    const float thr = 0.001f * peakAbs(x);
    int end = start;
    for (size_t i = start; i < x.size(); ++i) if (std::fabs(x[i]) > thr) end = (int)i + 1;
    const int n = std::max(1, end - start);
    std::vector<double> w(n);
    for (int i = 0; i < n; ++i) w[i] = x[start + i] * (0.5 - 0.5 * std::cos(2 * kPi * i / n));
    double best = lo, bestMag = -1;
    for (double f = lo; f <= hi; f += (f < 2000 ? 1.0 : 10.0)) {
        const double dw = 2 * kPi * f / sr;
        double re = 0, im = 0, c = 1, s = 0;
        const double cd = std::cos(dw), sd = std::sin(dw);
        for (int i = 0; i < n; ++i) {
            re += w[i] * c; im -= w[i] * s;
            const double c2 = c * cd - s * sd; s = s * cd + c * sd; c = c2;
        }
        const double mag = re * re + im * im;
        if (mag > bestMag) { bestMag = mag; best = f; }
    }
    return best;
}

// Decay of the smoothed loudness: onset to the last point where a 5 ms trailing RMS is above
// -20 dB (db = -20) of its own maximum. Robust to single noise spikes.
double envDecayMs(const std::vector<float>& x, double sr, double db = -20.0)
{
    const int n = std::max(1, (int)(0.005 * sr));
    std::vector<double> e(x.size());
    double acc = 0, peak = 0;
    for (size_t i = 0; i < x.size(); ++i) {
        acc += (double)x[i] * x[i];
        if (i >= (size_t)n) acc -= (double)x[i - n] * x[i - n];
        e[i] = std::sqrt(std::max(0.0, acc) / n);
        peak = std::max(peak, e[i]);
    }
    const double thr = peak * std::pow(10.0, db / 20.0);
    int last = 0;
    for (size_t i = 0; i < e.size(); ++i) if (e[i] > thr) last = (int)i;
    return (last - onsetIndex(x)) * 1000.0 / sr;
}

void writeWav16(const std::filesystem::path& path, const std::vector<float>& x, int sr)
{
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t bytes = (uint32_t)x.size() * 2;
    f.write("RIFF", 4); u32(36 + bytes); f.write("WAVEfmt ", 8);
    u32(16); u16(1); u16(1); u32(sr); u32(sr * 2); u16(2); u16(16);
    f.write("data", 4); u32(bytes);
    for (float s : x) u16((uint16_t)(int16_t)std::lround(std::clamp(s, -1.0f, 1.0f) * 32767.0f));
}

// Full scale like the reference recordings (the 16-bit floor would skew quiet bands at real levels).
std::vector<float> fullScale(std::vector<float> x)
{
    const float k = 0.999f / std::max(1e-9f, peakAbs(x));
    for (auto& s : x) s *= k;
    return x;
}
}

// ---------------------------------------------------------------- DSP blocks
#include "Dsp.h"
using namespace defbox;

namespace {
// Drive a filter with a sine for 0.2 s; peak output over the last 0.1 s.
template <class F> double steadyGain(F& f, double sr, double hz)
{
    const int n = (int)(0.2 * sr);
    double pk = 0;
    for (int i = 0; i < n; ++i) {
        const float y = f.process((float)std::sin(2 * kPi * hz * i / sr));
        if (i >= n / 2) pk = std::max(pk, (double)std::fabs(y));
    }
    return pk;
}
}

TEST(test_biquad_bandpass_unity_at_centre)
{
    Biquad b; b.bandpass(44100, 7200, 6.0);
    CHECK_NEAR(steadyGain(b, 44100, 7200), 1.0, 0.02, "0 dB at centre");
    Biquad c; c.bandpass(44100, 7200, 6.0);
    CHECK(steadyGain(c, 44100, 1000) < 0.1, "1 kHz well down");
}

// The matched band-pass follows the analog response up to Nyquist (RBJ falls 11 dB short at 19 kHz
// at 44.1 kHz), so a broad band-pass sounds the same at every sample rate.
TEST(test_bandpass_matched_tracks_analog)
{
    auto analogDb = [](double f, double f0, double q) {
        const double x = f / f0, re = 1 - x * x, im = x / q;
        return 20 * std::log10((x / q) / std::sqrt(re * re + im * im));
    };
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
        for (double f : { 2000.0, 8460.0, 16000.0, 19000.0 }) {
            Biquad b;
            b.bandpassMatched(sr, 8460, 2.075);
            const double db = 20 * std::log10(steadyGain(b, sr, f));
            CHECK_NEAR(db, analogDb(f, 8460, 2.075), 1.2, "matched band-pass at " + std::to_string((int)f) + " Hz, " + std::to_string((int)sr));
        }
}

// The one-pole high-pass follows the analog response at every rate, also near Nyquist.
TEST(test_onepole_hp_tracks_analog)
{
    const double fc = 7234;
    for (double sr : { 44100.0, 96000.0, 192000.0 })
        for (double f : { 2000.0, 7234.0, 16000.0, 19000.0 }) {
            OnePoleHP h;
            h.set(sr, 1000.0 / (2 * kPi * fc));
            const double x = f / fc, analog = 20 * std::log10(x / std::sqrt(1 + x * x));
            CHECK_NEAR(20 * std::log10(steadyGain(h, sr, f)), analog, 1.0, "one-pole HP at " + std::to_string((int)f) + " Hz, " + std::to_string((int)sr));
        }
}

// ---------------------------------------------------------------- Sources
#include "Sources.h"

// HD14006 18-bit register, feedback Q18 XOR Q13, seed 0x3FFFF. Reference bits and cycle length
// computed independently in Python when the plan was written.
TEST(test_noise_register_bits)
{
    NoiseRegister r;
    uint64_t bits = 0;
    for (int i = 0; i < 64; ++i) bits = (bits << 1) | (uint64_t)r.clock();
    CHECK(bits == 0xffff8003e01ff8f8ull, "first 64 bits from seed 0x3FFFF");
    NoiseRegister p;
    const uint32_t s0 = p.state;
    int n = 0;
    do { p.clock(); ++n; } while (p.state != s0 && n < 300000);
    CHECK(n == 32767, "cycle length " + std::to_string(n));
}

TEST(test_noise_same_bits_every_rate)
{
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 }) {
        NoiseSource src;
        src.prepare(sr, 80000.0);
        for (int i = 0; i < (int)sr; ++i) src.next();
        CHECK(std::llabs(src.clocks() - 80000) <= 1, "80000 clocks in 1 s at " + std::to_string((int)sr));
        NoiseRegister ref;
        for (long long k = 0; k < src.clocks(); ++k) ref.clock();
        CHECK(ref.state == src.state(), "same register state at " + std::to_string((int)sr));
    }
}

// The noise's audible band is the same at every host rate: RMS in 2-10 kHz within 0.5 dB of 44.1 kHz
// (the band stops at 10 kHz so the measuring filters themselves do not warp near 44.1 kHz's Nyquist).
TEST(test_noise_band_same_every_rate)
{
    auto bandDb = [](double sr) {
        NoiseSource src;
        src.prepare(sr, 80000.0);
        Biquad hp, lp;
        hp.highpass(sr, 2000.0, 0.7071);
        lp.lowpass(sr, 10000.0, 0.7071);
        double acc = 0;
        const int n = (int)(0.5 * sr);
        for (int i = 0; i < n; ++i) { const float y = lp.process(hp.process(src.next())); if (i > n / 10) acc += (double)y * y; }
        return 10 * std::log10(acc / (n - n / 10 - 1));
    };
    const double d0 = bandDb(44100);
    for (double sr : { 48000.0, 96000.0, 192000.0 }) {
        const double d = bandDb(sr);
        std::printf("     noise 2-10 kHz @%.0f: %.2f dB (44.1 kHz: %.2f)\n", sr, d, d0);
        CHECK(std::fabs(d - d0) <= 0.5, "noise band level at " + std::to_string((int)sr) + " within 0.5 dB of 44.1 kHz");
    }
}

namespace {
std::vector<float> renderOsc(double sr, double periodMs, int n)
{
    SquareOsc o;
    o.set(sr, periodMs, 0.0);
    std::vector<float> y(n);
    for (auto& s : y) s = o.next();
    return y;
}

// Magnitude of the 4-term Blackman-Harris windowed DFT of x at hz (sidelobes under -92 dB).
double dftMag(const std::vector<float>& x, double sr, double hz)
{
    const size_t n = x.size();
    double re = 0, im = 0;
    for (size_t i = 0; i < n; ++i) {
        const double u = 2 * kPi * i / (n - 1);
        const double w = 0.35875 - 0.48829 * std::cos(u) + 0.14128 * std::cos(2 * u) - 0.01168 * std::cos(3 * u);
        const double ph = 2 * kPi * hz * i / sr;
        re += w * x[i] * std::cos(ph); im -= w * x[i] * std::sin(ph);
    }
    return std::sqrt(re * re + im * im);
}
}

TEST(test_osc_periods)
{
    for (double ms : { 0.88, 1.26, 3.28, 2.25 }) {
        const double f0 = 1000.0 / ms;
        const double f = peakHz(renderOsc(44100, ms, 22050), 44100, 0.8 * f0, 1.2 * f0);
        CHECK_NEAR(f, f0, 0.01 * f0, "fundamental within 1% for " + std::to_string(ms) + " ms");
    }
}

// Every alias of an odd harmonic between Nyquist and 2x the sample rate stays 60 dB under the
// fundamental. Probes within 15 Hz of a true harmonic are skipped.
TEST(test_osc_alias_below_60db)
{
    const double sr = 44100;
    for (double ms : { 0.88, 1.26, 3.28, 2.25 }) {
        const double f0 = 1000.0 / ms;
        const auto y = renderOsc(sr, ms, (int)sr);
        const double m0 = dftMag(y, sr, f0);
        double worst = -300, worstHz = 0;
        for (int k = 1; k * f0 < 2 * sr; k += 2) {
            if (k * f0 <= sr / 2) continue;
            double fa = std::fmod(k * f0, sr);
            if (fa > sr / 2) fa = sr - fa;
            const double nearest = std::round(fa / f0) * f0;
            if (std::fabs(fa - nearest) < 15.0) continue;
            const double db = 20 * std::log10(dftMag(y, sr, fa) / m0 + 1e-30);
            if (db > worst) { worst = db; worstHz = fa; }
        }
        std::printf("     osc %.2f ms: worst alias %.1f dB at %.0f Hz\n", ms, worst, worstHz);
        CHECK(worst < -60.0, "aliases under -60 dB for " + std::to_string(ms) + " ms");
    }
}


// ---------------------------------------------------------------- Voices
#include "Voices.h"

namespace {
// One hit, starting on sample 0, with the voice fed by its own fresh Sources.
template <class V> std::vector<float> renderHit(V& v, double sr, int n)
{
    v.prepare(sr);
    Sources src;
    src.prepare(sr);
    v.trigger();
    std::vector<float> out(n);
    for (auto& x : out) x = v.next(src.next());
    return out;
}

// Onset (first sample above 5% of peak) to the maximum of a 1 ms trailing RMS within 50 ms of
// onset: the same metric as tools/compare.py's onset_to_peak_ms.
double onsetToPeakMs(const std::vector<float>& x, double sr)
{
    const int on = onsetIndex(x), w = std::max(1, (int)(0.001 * sr)), end = std::min((int)x.size(), on + (int)(0.05 * sr));
    double acc = 0, best = -1;
    int bestAt = on;
    for (int i = on; i < end; ++i) {
        acc += (double)x[i] * x[i];
        if (i - on >= w) acc -= (double)x[i - w] * x[i - w];
        const double e = std::max(0.0, acc) / w;
        if (e > best) { best = e; bestAt = i; }
    }
    return (bestAt - on) * 1000.0 / sr;
}

template <class V> void checkRetrigger(const char* name)
{
    V v;
    v.prepare(44100);
    Sources src;
    src.prepare(44100);
    bool ok = true;
    for (int i = 0; i < 44100; ++i) {
        if (i % 10 == 0) v.trigger();
        const float y = v.next(src.next());
        if (!std::isfinite(y) || std::fabs(y) >= 2.0f) { ok = false; break; }
    }
    CHECK(ok, std::string(name) + " stays finite and below 2.0 under retrigger");
}

// Smoothed decay at other rates within 10% of 44.1 kHz.
template <class V> void checkRates(const char* name, double seconds)
{
    V a;
    const double d0 = envDecayMs(renderHit(a, 44100, (int)(seconds * 44100)), 44100);
    for (double sr : { 48000.0, 96000.0, 192000.0 }) {
        V v;
        const double d = envDecayMs(renderHit(v, sr, (int)(seconds * sr)), sr);
        std::printf("     %s @%.0f: smoothed decay %.1f ms (44.1 kHz: %.1f)\n", name, sr, d, d0);
        CHECK(std::fabs(d - d0) <= 0.1 * d0, std::string(name) + " decay matches 44.1 kHz at " + std::to_string((int)sr));
    }
}

// The recording's ring: compare.py's measure() peak in 40-200 Hz over DR110KIK.WAV is 50.47 Hz;
// from 20 ms after onset it is 49.80 Hz, so this peak is the ring, not the thump.
constexpr double kBdRefHz = 50.47;
}


TEST(test_bd_rates) { checkRates<Kick>("bd", 0.5); }

TEST(test_bd_thump_is_part0)
{
    Kick v;
    v.prepare(44100);
    Sources src;
    src.prepare(44100);
    float before = 0;
    for (int i = 0; i < 100; ++i) before = std::max(before, std::fabs(v.parts(src.next())[0]));
    v.trigger();
    float after = 0;
    for (int i = 0; i < 44; ++i) after = std::max(after, std::fabs(v.parts(src.next())[0]));
    CHECK(before == 0.0f, "no thump before the trigger");
    CHECK(after > 0.0f, "thump within 1 ms of the trigger");
}

TEST(test_bd_retrigger) { checkRetrigger<Kick>("bd"); }


TEST(test_sd_rates) { checkRates<Snare>("sd", 0.5); }
TEST(test_sd_retrigger) { checkRetrigger<Snare>("sd"); }

// ---------------------------------------------------------------- Metals (CH, OH, CY) and clap
namespace {
// One Metals hit (any of CH / OH / CY) at sample `at` of an n-sample render with its own Sources.
std::vector<float> renderMetals(double sr, int n, std::vector<std::array<int, 4>> hits /* at, ch, oh, cy */,
                                std::vector<float>* ohEnv = nullptr)
{
    Metals m;
    m.prepare(sr);
    Sources src;
    src.prepare(sr);
    std::vector<float> out(n);
    for (int i = 0; i < n; ++i) {
        for (auto& h : hits) if (h[0] == i) m.trigger(h[1] != 0, h[2] != 0, h[3] != 0);
        out[i] = m.next(src.next());
        if (ohEnv) ohEnv->push_back(m.ohEnv());
    }
    return out;
}

void checkMetal(const char* name, std::array<int, 3> which, double seconds, double dLo, double dHi, double tLo, double tHi)
{
    const double sr = 44100;
    const auto x = renderMetals(sr, (int)(seconds * sr), { { 0, which[0], which[1], which[2] } });
    const double d = envDecayMs(x, sr), t = onsetToPeakMs(x, sr);
    std::printf("     %s: smoothed decay %.1f ms, onset-to-peak %.1f ms, peak %.2f\n", name, d, t, peakAbs(x));
    CHECK(d >= dLo && d <= dHi, std::string(name) + " smoothed -20 dB decay");
    CHECK(t >= tLo && t <= tHi, std::string(name) + " onset-to-peak");
}

double rmsAt(const std::vector<float>& x, double sr, double ms, double winMs = 5.0)
{
    const int a = (int)(ms * 0.001 * sr), w = (int)(winMs * 0.001 * sr);
    double s = 0;
    for (int i = a; i < a + w && i < (int)x.size(); ++i) s += (double)x[i] * x[i];
    return std::sqrt(s / w);
}
}

// Onset-to-peak bounds for the metals are 2-8 ms, not the recordings' value +-1 ms: the recordings'
// 1 ms RMS stays within ~3 dB of its maximum for the first 10 ms, so where that maximum lands is
// decided by the noise. The bounds still catch an instant spike (< 2 ms) or a slow swell (> 8 ms).



// A closed hat cuts an open hat's tail (Q4 discharging C8).

// Open on closed at the same step: the owner's manual's "Closed Hihat with Accent".

TEST(test_metals_16ths_300bpm)
{
    const double sr = 44100;
    std::vector<std::array<int, 4>> hits;
    for (int i = 0; i < 40; ++i) hits.push_back({ (int)(i * 0.05 * sr), 1, 0, 0 });
    const auto x = renderMetals(sr, (int)(2.0 * sr), hits);
    bool ok = true;
    for (float s : x) ok = ok && std::isfinite(s) && std::fabs(s) < 2.0f;
    CHECK(ok, "CH every 50 ms stays finite and below 2.0");
    for (std::array<int, 3> w : { std::array<int, 3>{ 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }) {
        std::vector<std::array<int, 4>> fast;
        for (int i = 0; i < 44100; i += 10) fast.push_back({ i, w[0], w[1], w[2] });
        const auto y = renderMetals(sr, 44100, fast);
        bool ok2 = true;
        for (float s : y) ok2 = ok2 && std::isfinite(s) && std::fabs(s) < 2.0f;
        CHECK(ok2, "retrigger every 10 samples stays finite and below 2.0");
    }
}

TEST(test_metals_rates)
{
    for (std::array<int, 3> w : { std::array<int, 3>{ 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } }) {
        const double d0 = envDecayMs(renderMetals(44100, 88200, { { 0, w[0], w[1], w[2] } }), 44100);
        for (double sr : { 48000.0, 96000.0, 192000.0 }) {
            const double d = envDecayMs(renderMetals(sr, (int)(2 * sr), { { 0, w[0], w[1], w[2] } }), sr);
            std::printf("     metals %d%d%d @%.0f: smoothed decay %.1f ms (44.1 kHz: %.1f)\n", w[0], w[1], w[2], sr, d, d0);
            CHECK(std::fabs(d - d0) <= 0.1 * d0, "metals decay at " + std::to_string((int)sr) + " within 10% of 44.1 kHz");
        }
    }
}


namespace {
// Local maxima of a 1 ms trailing RMS in the first 30 ms after onset, at least 5 ms apart, that
// stand at least 6 dB over the envelope 3 ms before them (the burst starts).
std::vector<double> burstTimesMs(const std::vector<float>& x, double sr)
{
    const int on = onsetIndex(x), w = (int)(0.001 * sr), n = (int)(0.03 * sr);
    std::vector<double> e(n);
    for (int i = 0; i < n; ++i) {
        double s = 0;
        for (int k = std::max(0, on + i - w + 1); k <= on + i; ++k) s += (double)x[k] * x[k];
        e[i] = std::sqrt(s / w);
    }
    std::vector<double> out;
    int last = -100000;
    for (int i = 1; i + 1 < n; ++i) {
        const double before = e[std::max(0, i - (int)(0.003 * sr))];
        if (e[i] >= e[i - 1] && e[i] >= e[i + 1] && e[i] > 2.0 * before && i - last > (int)(0.005 * sr)) {
            // keep the highest point of this burst
            int j = i;
            while (j + 1 < n && j - i < (int)(0.003 * sr) && e[j + 1] >= e[j]) ++j;
            out.push_back(j * 1000.0 / sr);
            last = j;
        }
    }
    if (out.empty() || out[0] > 3.0) out.insert(out.begin(), 0.0); // the first burst starts at onset
    return out;
}
}



TEST(test_cp_rates) { checkRates<Clap>("cp", 0.5); }
TEST(test_cp_retrigger) { checkRetrigger<Clap>("cp"); }

// ---------------------------------------------------------------- Output stage and engine
#include "Engine.h"
#include <atomic>
#include <cstdlib>
#include <new>

namespace {
std::atomic<long long> g_news { 0 };
}
void* operator new(std::size_t n)
{
    ++g_news;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {
struct TimedHit { int at; uint8_t mask; };
struct Run { std::vector<float> main; std::vector<float> own[4]; };

Run renderEngine(Engine& e, int n, const std::vector<TimedHit>& hits, int block = 512, bool withOwn = true)
{
    Run r;
    r.main.assign(n, 0.0f);
    for (auto& o : r.own) o.assign(n, 0.0f);
    for (int pos = 0; pos < n;) {
        const int len = std::min(block, n - pos);
        for (auto& h : hits) if (h.at >= pos && h.at < pos + len) e.trigger(h.mask, h.at - pos);
        float* own[4];
        for (int i = 0; i < 4; ++i) own[i] = withOwn ? r.own[i].data() + pos : nullptr;
        e.process(r.main.data() + pos, own, len);
        pos += len;
    }
    return r;
}

Engine makeEngine(float balance, float accent, float volume, double sr = 44100)
{
    Engine e;
    e.prepare(sr);
    e.setControls(balance, accent, volume);
    return e;
}

float peakOf(uint8_t mask, float balance, float accent, float volume, double seconds = 0.5)
{
    auto e = makeEngine(balance, accent, volume);
    return peakAbs(renderEngine(e, (int)(seconds * 44100), { { 0, mask } }).main);
}
}

// Balance crossfades drums (BD, SD) against metals (CH, OH, CY); the clap skips it.
TEST(test_balance)
{
    CHECK(peakOf(HCH, 0.0f, 0.5f, 0.5f) < 1e-4f, "balance fully to drums silences a closed hat");
    CHECK(peakOf(HBD, 1.0f, 0.5f, 0.5f) < 1e-4f, "balance fully to metals silences a kick");
    CHECK_NEAR(peakOf(HBD, 0.0f, 0.5f, 0.5f), 2.0 * peakOf(HBD, 0.5f, 0.5f, 0.5f), 1e-4, "kick doubles at the drums end");
    CHECK_NEAR(peakOf(HCH, 1.0f, 0.5f, 0.5f), 2.0 * peakOf(HCH, 0.5f, 0.5f, 0.5f), 1e-4, "closed hat doubles at the metals end");
    const float c = peakOf(HCP, 0.5f, 0.5f, 0.5f);
    CHECK_NEAR(peakOf(HCP, 0.0f, 0.5f, 0.5f), c, 1e-6, "clap unaffected by balance (0)");
    CHECK_NEAR(peakOf(HCP, 1.0f, 0.5f, 0.5f), c, 1e-6, "clap unaffected by balance (1)");
}

TEST(test_accent)
{
    for (uint8_t m : { (uint8_t)HCH, (uint8_t)HCP }) {
        auto e = makeEngine(0.5f, 1.0f, 0.5f);
        const auto plain = renderEngine(e, 22050, { { 0, m } }).main;
        int at = 0;
        for (size_t i = 0; i < plain.size(); ++i) if (std::fabs(plain[i]) > std::fabs(plain[at])) at = (int)i;
        const double expected = 1.0 + 2.0 * std::exp(-(at / 44.1) / 47.0);
        const float acc = peakOf((uint8_t)(m | HAC), 0.5f, 1.0f, 0.5f);
        const double ratio = acc / peakAbs(plain);
        std::printf("     accent on %s: %.2fx (expected %.2fx, peak at %.1f ms)\n", m == HCH ? "ch" : "cp", ratio, expected, at / 44.1);
        CHECK(std::fabs(ratio - expected) <= 0.05 * expected, "accent at max follows its decaying envelope");
    }
    CHECK_NEAR(peakOf(HCH | HAC, 0.5f, 0.0f, 0.5f), peakOf(HCH, 0.5f, 0.0f, 0.5f), 1e-6, "accent knob 0: no accent");
    CHECK_NEAR(peakOf(HCH, 0.5f, 0.0f, 0.5f), peakOf(HCH, 0.5f, 1.0f, 0.5f), 1e-6, "the knob leaves unaccented hits alone");
    auto a = makeEngine(0.5f, 1.0f, 0.5f), b = makeEngine(0.5f, 1.0f, 0.5f);
    const auto oh = renderEngine(a, 22050, { { 0, HOH } }).main, ohAc = renderEngine(b, 22050, { { 0, HOH | HAC } }).main;
    CHECK_NEAR(rmsAt(ohAc, 44100, 300) / rmsAt(oh, 44100, 300), 1.0, 0.01, "an accented open hat settles back by 300 ms");
}

TEST(test_volume_zero_silent) { CHECK(peakOf(0x7F, 0.5f, 1.0f, 0.0f) == 0.0f, "volume 0 is silence"); }

TEST(test_own_outputs)
{
    auto e = makeEngine(0.5f, 0.5f, 0.5f);
    const auto r = renderEngine(e, 22050, { { 0, HBD } });
    float diff = 0;
    for (size_t i = 0; i < r.main.size(); ++i) diff = std::max(diff, std::fabs(r.main[i] - r.own[OBD][i]));
    CHECK(peakAbs(r.own[OBD]) > 0.05f && diff < 1e-6f, "kick on its own output equals the kick in main at balance centre");
    auto f = makeEngine(0.5f, 0.5f, 0.5f);
    const auto s = renderEngine(f, 22050, { { 0, HOH } });
    CHECK(peakAbs(s.own[OMetals]) > 0.05f, "open hat on the metals output");
    CHECK(peakAbs(s.own[OBD]) == 0.0f && peakAbs(s.own[OSD]) == 0.0f && peakAbs(s.own[OCP]) == 0.0f, "and nowhere else");
    auto g = makeEngine(0.5f, 0.5f, 0.5f);
    const auto t = renderEngine(g, 22050, { { 0, 0x7F } }, 512, false);
    CHECK(peakAbs(t.main) > 0.05f, "null separate outputs are fine");
}

TEST(test_block_size_invariance)
{
    const std::vector<TimedHit> hits = { { 100, HBD | HAC }, { 5000, HCH }, { 11025, HSD | HOH }, { 30000, HCY | HCP } };
    std::vector<std::vector<float>> runs;
    for (int block : { 1, 64, 1023 }) {
        auto e = makeEngine(0.3f, 0.7f, 0.8f);
        runs.push_back(renderEngine(e, 44100, hits, block).main);
    }
    for (size_t r = 1; r < runs.size(); ++r) {
        float d = 0;
        for (size_t i = 0; i < runs[0].size(); ++i) d = std::max(d, std::fabs(runs[0][i] - runs[r][i]));
        CHECK(d < 1e-7f, "block size changes output by " + std::to_string(d));
    }
}

TEST(test_no_alloc_in_process)
{
    auto e = makeEngine(0.5f, 0.5f, 0.8f);
    std::vector<float> main(512), o[4];
    for (auto& v : o) v.assign(512, 0.0f);
    float* own[4] = { o[0].data(), o[1].data(), o[2].data(), o[3].data() };
    const long long before = g_news.load();
    for (int b = 0; b < 86; ++b) {
        if (b % 9 == 0) e.trigger(0x7F, 17);
        e.process(main.data(), own, 512);
    }
    CHECK(g_news.load() == before, "no allocation in process (" + std::to_string(g_news.load() - before) + ")");
}

// Review focus 3: everything at once never leaves [-1, 1].
TEST(test_all_at_once_never_clips)
{
    for (float bal : { 0.0f, 0.5f, 1.0f }) {
        auto e = makeEngine(bal, 1.0f, 1.0f);
        std::vector<TimedHit> hits;
        for (int i = 0; i < 40; ++i) hits.push_back({ (int)(i * 0.05 * 44100), 0x7F });
        const auto x = renderEngine(e, 88200, hits).main;
        bool ok = true;
        for (float s : x) ok = ok && std::isfinite(s) && std::fabs(s) <= 1.0f;
        CHECK(ok, "main stays finite and in [-1, 1] at balance " + std::to_string(bal));
    }
}

// Review focus 4: a sample-rate change while voices ring.
TEST(test_reprepare_while_ringing)
{
    auto e = makeEngine(0.5f, 0.5f, 0.8f);
    renderEngine(e, 4410, { { 0, HOH | HCY } });
    e.prepare(96000);
    e.setControls(0.5f, 0.5f, 0.8f);
    const auto after = renderEngine(e, 1024, { { 512, HCH } }).main;
    const std::vector<float> first(after.begin(), after.begin() + 512);
    bool finite = true;
    for (float s : after) finite = finite && std::isfinite(s);
    CHECK(finite && peakAbs(first) < 1e-4f, "silent and finite after re-prepare");
    auto fresh = makeEngine(0.5f, 0.5f, 0.8f, 96000);
    const auto ref = renderEngine(fresh, 1024, { { 512, HCH } }).main;
    float d = 0;
    for (size_t i = 0; i < ref.size(); ++i) d = std::max(d, std::fabs(ref[i] - after[i]));
    CHECK(d < 1e-6f, "a hit after re-prepare matches a fresh engine (" + std::to_string(d) + ")");
}

// Review focus 5: offsets out of range and too many triggers in one block.
TEST(test_trigger_offsets_out_of_range)
{
    auto e = makeEngine(0.5f, 0.5f, 0.8f);
    std::vector<float> main(256);
    int accepted = 0;
    for (int off : { -5, 256, 356 }) accepted += e.trigger(HCH, off) ? 1 : 0;
    for (int i = 0; i < 100; ++i) accepted += e.trigger(HSD, i % 256) ? 1 : 0;
    e.process(main.data(), nullptr, 256);
    bool finite = true;
    for (float s : main) finite = finite && std::isfinite(s);
    CHECK(finite, "finite output");
    CHECK(accepted <= 64, "at most 64 triggers per block (" + std::to_string(accepted) + ")");
    CHECK(peakAbs(main) > 0.0f, "the accepted ones played");
}

// Level candidates for the listening round (build/ab/levels_{A,B,C}.wav): one 2-bar pattern at 120 BPM
// through the engine, mixed from its separate outputs with per-voice weights, peak-normalised to -1 dBFS.
//   A: every voice at the same peak.  B: the mix resistors, relative to BD (R86 15k): SD R85 5.6k,
//   metals R88 5.6k, clap R121 33k.  C: halfway between A and B in dB.
TEST(test_render_level_candidates)
{
    const double sr = 44100;
    const int step = (int)(0.125 * sr), n = 32 * step + (int)sr;
    std::vector<TimedHit> hits;
    for (int bar = 0; bar < 2; ++bar)
        for (int s = 0; s < 16; ++s) {
            uint8_t m = 0;
            if (s == 0 || s == 8) m |= HBD;
            if (s == 4 || s == 12) m |= HSD;
            if (s % 2 == 0) m |= (s == 14 ? HOH : HCH);
            if (s == 12) m |= HCP;
            if (bar == 0 && s == 0) m |= HCY;
            if (bar == 1 && s == 0) m |= HAC;
            hits.push_back({ (bar * 16 + s) * step, m });
        }
    auto e = makeEngine(0.5f, 0.5f, 0.5f);
    const auto r = renderEngine(e, n, hits);
    const double rB[4] = { 1.0, 15.0 / 5.6, 15.0 / 33.0, 15.0 / 5.6 }; // OBD, OSD, OCP, OMetals
    const auto dir = g_buildDir / "ab";
    std::filesystem::create_directories(dir);
    for (const char* which : { "A", "B", "C" }) {
        std::vector<float> mix(n, 0.0f);
        for (int o = 0; o < 4; ++o) {
            const double w = which[0] == 'A' ? 1.0 : which[0] == 'B' ? rB[o] : std::sqrt(rB[o]);
            for (int i = 0; i < n; ++i) mix[i] += (float)(w * r.own[o][i]);
        }
        const float k = 0.891f / std::max(1e-9f, peakAbs(mix));
        for (auto& s : mix) s *= k;
        writeWav16(dir / (std::string("levels_") + which + ".wav"), mix, (int)sr);
    }
    CHECK(std::filesystem::exists(dir / "levels_C.wav"), "level candidates written");
}

// ---------------------------------------------------------------- Circuit solver
#include "Circuit.h"

namespace {
// Diode drop for V through R into a Shockley diode, by bisection.
double shockleyVd(double V, double R, double is, double n)
{
    const double vt = 0.02585;
    double lo = 0, hi = V;
    for (int i = 0; i < 200; ++i) {
        const double m = 0.5 * (lo + hi);
        if ((V - m) / R - is * (std::exp(m / (n * vt)) - 1) > 0) lo = m; else hi = m;
    }
    return 0.5 * (lo + hi);
}

// Magnitude response at node `out` from a one-sample impulse on source `src` (amplitude amp): DFT over n samples.
std::vector<double> impulseMag(Circuit& c, int src, int out, double amp, int n, const std::vector<double>& hz)
{
    c.reset();
    const double v0 = c.v(out);
    std::vector<double> y(n);
    for (int i = 0; i < n; ++i) {
        c.setSource(src, i == 0 ? amp : 0.0);
        c.step();
        y[i] = c.v(out) - v0;
    }
    std::vector<double> mag;
    for (double f : hz) {
        double re = 0, im = 0;
        for (int i = 0; i < n; ++i) { re += y[i] * std::cos(2 * kPi * f * i / kSimRate); im -= y[i] * std::sin(2 * kPi * f * i / kSimRate); }
        mag.push_back(std::sqrt(re * re + im * im) / amp);
    }
    return mag;
}
}

TEST(test_circuit_parse_error)
{
    Circuit c;
    std::string err;
    CHECK(!c.load("R1 a 0 1k\nZ9 a b 3\n", kSimRate, {}, &err), "unknown element rejected");
    CHECK(err.find("line 2") != std::string::npos, "error names the line: " + err);
    Circuit d;
    CHECK(!d.load("R1 a 0 2.2m\n", kSimRate, {}, &err), "bare m suffix rejected (use meg): " + err);
    Circuit e;
    CHECK(!e.load("R1 a 0 1k\n", kSimRate, { { "R9", 1.0 } }, &err), "override of a missing part rejected: " + err);
    Circuit f;
    CHECK(f.load("Q1 c b 0 NPN bf=450\nR1 c 0 1k\nR2 b 0 1k\n") && std::fabs(f.value("Q1") - 450) < 1e-9, "per-transistor bf");
}

// V 0 -> 1 V at t = 0 into 1k / 1u: v(1 ms) = 1 - e^-1.
TEST(test_circuit_rc_step)
{
    Circuit c;
    CHECK(c.load("V1 in 0 0\nR1 in out 1k\nC1 out 0 1u\n"), "load");
    c.reset();
    c.setSource(c.source("V1"), 1.0);
    for (int i = 0; i < 192; ++i) c.step();
    CHECK_NEAR(c.v(c.node("out")), 1.0 - std::exp(-1.0), 0.001, "RC step at one tau");
    CHECK_NEAR(c.value("R1"), 1000.0, 1e-9, "value() reads a part");
}

TEST(test_circuit_diode_dc)
{
    Circuit c;
    CHECK(c.load("V1 a 0 5\nR1 a k 1k\nD1 k 0\n"), "load");
    c.reset();
    CHECK(c.dcConverged(), "DC converged");
    CHECK_NEAR(c.v(c.node("k")), shockleyVd(5.0, 1000.0, 2.5e-9, 1.75), 1e-4, "diode drop");
}

// Vcc 9 V, divider 47k / 10k, Rc 4.7k, Re 1k (unbypassed), input through 10u from an ideal source.
// Bias: solve Vth - Ib Rth - Vbe(Ic) - Ie Re = 0 with Vbe = Vt ln(Ic / Is), Ib = Ic / bf.
// Gain: alpha Rc / (re + Re), re = Vt / Ie.
TEST(test_circuit_ce_amp)
{
    Circuit c;
    CHECK(c.load("V1 vcc 0 9\nR1 vcc b 47k\nR2 b 0 10k\nRC vcc c 4.7k\nRE e 0 1k\nQ1 c b e NPN\nVIN in 0 0\nCIN in b 10u\n"), "load");
    c.reset();
    CHECK(c.dcConverged(), "DC converged");
    const double vt = 0.02585, is = 1e-14, bf = 200, vth = 9.0 * 10 / 57, rth = 47e3 * 10e3 / 57e3;
    double lo = 1e-6, hi = 5e-3;
    for (int i = 0; i < 200; ++i) {
        const double ic = 0.5 * (lo + hi);
        const double f = vth - ic / bf * rth - vt * std::log(ic / is) - ic * (1 + 1 / bf) * 1e3;
        if (f > 0) lo = ic; else hi = ic;
    }
    const double ic = 0.5 * (lo + hi);
    const double icMeas = (9.0 - c.v(c.node("c"))) / 4.7e3;
    std::printf("     ce amp: Ic %.4f mA (closed form %.4f)\n", icMeas * 1e3, ic * 1e3);
    CHECK_NEAR(icMeas, ic, 0.02 * ic, "bias within 2%");
    const double ie = ic * (1 + 1 / bf), gain = bf / (bf + 1) * 4.7e3 / (vt / ie + 1e3);
    // 1 mV, 1 kHz for 20 ms; amplitude over the last 10 ms.
    const int src = c.source("VIN"), out = c.node("c");
    const double vc0 = c.v(out);
    double pk = 0;
    for (int i = 0; i < 3840; ++i) {
        c.setSource(src, 1e-3 * std::sin(2 * kPi * 1000.0 * i / kSimRate));
        c.step();
        if (i >= 1920) pk = std::max(pk, std::fabs(c.v(out) - vc0));
    }
    std::printf("     ce amp: gain %.3f (closed form %.3f)\n", pk / 1e-3, gain);
    CHECK_NEAR(pk / 1e-3, gain, 0.02 * gain, "small-signal gain within 2%");
}

// IC5a's multiple-feedback band-pass: R8 22k in, R12 560 to ground, R11 82k feedback, C4 = C5 = 3.3n.
// Equal C: f0 = 1 / (2 pi C) sqrt((R1 + R2) / (R1 R2 R3)), Q = 0.5 sqrt(R3 (R1 + R2) / (R1 R2)).
TEST(test_circuit_mfb_bandpass)
{
    Circuit c;
    // A near-ideal op-amp, so the closed form applies (the NJM4558 model's 3 MHz GBW pulls the centre
    // about 2% lower; that shift is the real part's and stays in the voices).
    CHECK(c.load(".model OPAMP a0=1e7 gbw=1e12 vlo=-10 vhi=10\nVIN in 0 0\nR8 in a 22k\nR12 a 0 560\nC4 a out 3.3n\nC5 a inv 3.3n\n"
                 "R11 inv out 82k\nX1 0 inv out OPAMP\n"), "load");
    const double r1 = 22e3, r2 = 560, r3 = 82e3, cc = 3.3e-9;
    const double f0 = 1 / (2 * kPi * cc) * std::sqrt((r1 + r2) / (r1 * r2 * r3)), q = 0.5 * std::sqrt(r3 * (r1 + r2) / (r1 * r2));
    std::vector<double> hz;
    for (double f = 4000; f <= 11000; f += 5) hz.push_back(f);
    const auto m = impulseMag(c, c.source("VIN"), c.node("out"), 1e-3, 19200, hz);
    size_t k = 0;
    for (size_t i = 0; i < m.size(); ++i) if (m[i] > m[k]) k = i;
    const double half = m[k] / std::sqrt(2.0);
    size_t a = k, b = k;
    while (a > 0 && m[a] > half) --a;
    while (b + 1 < m.size() && m[b] > half) ++b;
    const double qMeas = hz[k] / (hz[b] - hz[a]);
    std::printf("     mfb: centre %.0f Hz (closed form %.0f), Q %.2f (%.2f)\n", hz[k], f0, qMeas, q);
    CHECK_NEAR(hz[k], f0, 0.01 * f0, "centre within 1%");
    CHECK_NEAR(qMeas, q, 0.05 * q, "Q within 5%");
}

// A 6 V step through 1k into two anti-parallel diodes: Newton never hits its cap.
TEST(test_circuit_newton_cap)
{
    Circuit c;
    CHECK(c.load("V1 in 0 0\nR1 in a 1k\nD1 a 0\nD2 0 a\nC1 a 0 10n\n"), "load");
    c.reset();
    for (int i = 0; i < 1000; ++i) {
        c.setSource(c.source("V1"), (i / 100) % 2 ? -6.0 : 6.0);
        c.step();
    }
    CHECK(c.capHits() == 0, "no Newton cap hits (" + std::to_string(c.capHits()) + ")");
    CHECK(std::isfinite(c.v(c.node("a"))) && std::fabs(c.v(c.node("a"))) < 1.0, "clipped below 1 V");
}

namespace {
// Time (in samples, interpolated) at which v(node) first rises through level.
double crossing(const std::vector<double>& y, double level)
{
    for (size_t i = 1; i < y.size(); ++i)
        if (y[i - 1] < level && y[i] >= level) return (double)(i - 1) + (level - y[i - 1]) / (y[i] - y[i - 1]);
    return -1;
}
}

// A NOISE step 0 -> 1 V into 1k / 100n (slow, so the timing reads as the step's first moment): a step that happened half a sample earlier (frac 0.5) reaches
// half-value half a sample earlier.
TEST(test_noise_step_fraction)
{
    double t[2];
    for (int k = 0; k < 2; ++k) {
        Circuit c;
        CHECK(c.load("NOISE N1 n 0\nR1 n out 1k\nC1 out 0 100n\n"), "load");
        c.reset();
        c.setSource(c.source("N1"), 1.0, k == 0 ? 0.0 : 0.5);
        std::vector<double> y;
        for (int i = 0; i < 200; ++i) { c.step(); y.push_back(c.v(c.node("out"))); }
        t[k] = crossing(y, 0.5);
    }
    std::printf("     noise step: half-value at %.3f (frac 0) and %.3f (frac 0.5) samples\n", t[0], t[1]);
    CHECK_NEAR(t[0] - t[1], 0.5, 0.05, "frac 0.5 is half a sample earlier");
}

// The classic two-gate 4069 astable (R 100k, C 10n, no input clamps, threshold vdd/2, rout ~0): period 2 R C ln 3.
TEST(test_inv_astable_period)
{
    Circuit c;
    CHECK(c.load("INV U1 x a vdd=6 rout=1\nINV U2 a b vdd=6 rout=1\nC1 b x 10n\nR1 a x 100k\n"), "load");
    c.reset();
    std::vector<double> y;
    for (int i = 0; i < (int)(0.06 * kSimRate); ++i) { c.step(); y.push_back(c.v(c.node("b"))); }
    std::vector<double> rises;
    for (size_t i = 1; i < y.size(); ++i)
        if (y[i - 1] < 3.0 && y[i] >= 3.0) rises.push_back((double)(i - 1) + (3.0 - y[i - 1]) / (y[i] - y[i - 1]));
    CHECK(rises.size() >= 22, "oscillates (" + std::to_string(rises.size()) + " cycles)");
    if (rises.size() >= 22) {
        const double period = (rises[21] - rises[1]) / 20.0 / kSimRate, want = 2 * 100e3 * 10e-9 * std::log(3.0);
        std::printf("     astable: period %.4f ms (2 R C ln 3 = %.4f ms)\n", period * 1e3, want * 1e3);
        CHECK_NEAR(period, want, 0.015 * want, "period within 1.5%");
    }
}

TEST(test_trig_idle_and_pulse)
{
    Circuit c;
    CHECK(c.load("TRIG T1 t 0 6\nR1 t 0 1k\n"), "load");
    c.reset();
    CHECK_NEAR(c.v(c.node("t")), 6.0, 1e-9, "idle at 6 V");
    c.setSource(c.source("T1"), 0.0);
    c.step();
    CHECK_NEAR(c.v(c.node("t")), 0.0, 1e-9, "pulse reads 0 V on the next step");
}

// ---------------------------------------------------------------- Resampler
#include "Resampler.h"

namespace {
// Resample `seconds` of a kSimRate sine (amplitude 1) to hostSr; Hann-windowed amplitude at hz over the
// last half of the output.
double resampledAmp(double hostSr, double hz, double seconds, double inHz = -1)
{
    Resampler r;
    r.prepare(hostSr);
    long long n = 0;
    const int outN = (int)(seconds * hostSr);
    std::vector<double> y(outN);
    const double fin = inHz > 0 ? inHz : hz;
    for (int k = 0; k < outN; ++k) {
        for (int i = r.need(); i > 0; --i, ++n) r.push((float)std::sin(2 * kPi * fin * n / kSimRate));
        y[k] = r.pop();
    }
    const int a = outN / 2, len = outN - a;
    double re = 0, im = 0, ws = 0;
    for (int i = 0; i < len; ++i) {
        const double w = 0.5 - 0.5 * std::cos(2 * kPi * i / (len - 1));
        re += w * y[a + i] * std::cos(2 * kPi * hz * i / hostSr);
        im -= w * y[a + i] * std::sin(2 * kPi * hz * i / hostSr);
        ws += w;
    }
    return 2 * std::sqrt(re * re + im * im) / ws;
}
}

TEST(test_resampler_passband)
{
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
        for (double hz : { 100.0, 1000.0, 5000.0, 10000.0, 15000.0, 18000.0 }) {
            const double db = 20 * std::log10(resampledAmp(sr, hz, 0.4));
            if (std::fabs(db) > 0.05) std::printf("     resampler @%.0f: %.0f Hz %+.3f dB\n", sr, hz, db);
            CHECK(std::fabs(db) <= 0.1, "passband within 0.1 dB at " + std::to_string((int)sr) + " / " + std::to_string((int)hz));
        }
}

// A 30 kHz tone would alias to 14.1 kHz at 44.1 kHz: at least 80 dB down.
TEST(test_resampler_alias)
{
    const double db = 20 * std::log10(resampledAmp(44100, 44100 - 30000, 0.4, 30000) + 1e-30);
    std::printf("     resampler: 30 kHz -> %.1f dB at 14.1 kHz\n", db);
    CHECK(db <= -80, "alias at least 80 dB down");
}

TEST(test_resampler_latency)
{
    for (double sr : { 44100.0, 48000.0, 96000.0 }) {
        Resampler r;
        r.prepare(sr);
        long long n = 0;
        std::vector<float> y;
        for (int k = 0; k < (int)(0.01 * sr); ++k) {
            for (int i = r.need(); i > 0; --i, ++n) r.push(n == 0 ? 1.0f : 0.0f);
            y.push_back(r.pop());
        }
        int at = 0;
        for (size_t i = 0; i < y.size(); ++i) if (std::fabs(y[i]) > std::fabs(y[at])) at = (int)i;
        std::printf("     resampler @%.0f: impulse peak at %d, latency %.2f host samples (%.3f ms)\n", sr, at, r.latencySeconds() * sr, r.latencySeconds() * 1e3);
        CHECK(std::fabs(at - r.latencySeconds() * sr) <= 1.0, "peak at the stated latency");
        CHECK(std::abs(r.latencyHost() - (int)std::lround(r.latencySeconds() * sr)) == 0, "latencyHost rounds latencySeconds");
    }
}

// The internal/host ratio is not an integer at 44.1 kHz; counting is exact, so a minute shows no drift.
TEST(test_resampler_no_drift)
{
    Resampler r;
    r.prepare(44100);
    long long pushed = 0;
    const long long pops = 60LL * 44100;
    for (long long k = 0; k < pops; ++k) {
        for (int i = r.need(); i > 0; --i, ++pushed) r.push(0.0f);
        r.pop();
    }
    const long long want = (pops - 1) * 192000 / 44100 + 1;
    CHECK(std::llabs(pushed - want) <= 1, "pushes " + std::to_string(pushed) + " vs " + std::to_string(want));
}

TEST(test_resampler_odd_rates)
{
    for (double sr : { 22050.0, 384000.0 }) {
        const double a = resampledAmp(sr, 1000, 0.2);
        std::printf("     resampler @%.0f: 1 kHz at %+.3f dB\n", sr, 20 * std::log10(a));
        CHECK(std::isfinite(a) && std::fabs(20 * std::log10(a)) <= 0.5, "1 kHz level within 0.5 dB at " + std::to_string((int)sr));
    }
}

// ---------------------------------------------------------------- Simulated blocks: sources
#include "Blocks.h"
#include "Circuits.h"

namespace {
// Periods (ms) of a node's rising crossings through `level`, averaged after the first two cycles.
double periodMs(const std::vector<double>& y, double level)
{
    std::vector<double> r;
    for (size_t i = 1; i < y.size(); ++i)
        if (y[i - 1] < level && y[i] >= level) r.push_back((double)(i - 1) + (level - y[i - 1]) / (y[i] - y[i - 1]));
    if (r.size() < 4) return -1;
    return (r.back() - r[2]) / (double)(r.size() - 3) / kSimRate * 1000.0;
}

void printDcOp(const Circuit& c, const char* name)
{
    std::printf("     %s DC:", name);
    for (int n = 1; n < c.nodeCount(); ++n)
        if (c.nodeName(n).rfind("__", 0) != 0) std::printf(" %s=%.2f", c.nodeName(n).c_str(), c.v(n));
    std::printf("\n");
}

bool nodesWithin(const Circuit& c, double lo, double hi)
{
    for (int n = 1; n < c.nodeCount(); ++n)
        if (!std::isfinite(c.v(n)) || c.v(n) < lo || c.v(n) > hi) return false;
    return true;
}

const double kOscTargetMs[4] = { 0.8974, 1.2670, 3.3417, 2.10 }; // measured from the recordings (osc 4: fitted)
}

TEST(test_circuits_embedded)
{
    CHECK(!circuitText("sources").empty(), "sources netlist compiled in");
    CHECK(circuitText("nope").empty(), "unknown name is empty");
}

TEST(test_sources_dc_op)
{
    SourcesBlock s;
    std::string err;
    CHECK(s.prepare({}, &err), "prepare: " + err);
    CHECK(s.circuit().dcConverged(), "DC converged");
    printDcOp(s.circuit(), "sources");
    CHECK(s.hat() > 0.5 && s.hat() < 5.5 && s.cym() > 0.5 && s.cym() < 5.5, "op-amp outputs inside the rails");
}

TEST(test_sources_osc_periods)
{
    SourcesBlock s;
    s.prepare();
    std::vector<double> y[4];
    const int nodes[4] = { s.circuit().node("osc1"), s.circuit().node("osc2"), s.circuit().node("osc3"), s.circuit().node("osc4") };
    for (int i = 0; i < (int)(0.5 * kSimRate); ++i) {
        s.step();
        for (int k = 0; k < 4; ++k) y[k].push_back(s.circuit().v(nodes[k]));
    }
    for (int k = 0; k < 4; ++k) {
        const double p = periodMs(y[k], 3.0);
        std::printf("     osc%d: period %.4f ms (target %.4f, %+.2f%%)\n", k + 1, p, kOscTargetMs[k], 100 * (p / kOscTargetMs[k] - 1));
        CHECK_NEAR(p, kOscTargetMs[k], 0.005 * kOscTargetMs[k], "oscillator " + std::to_string(k + 1) + " within 0.5%");
    }
}

TEST(test_sources_noise_bits)
{
    SourcesBlock s;
    s.prepare();
    for (int i = 0; i < (int)kSimRate; ++i) s.step();
    NoiseRegister r;
    for (long long i = 0; i < s.clocks(); ++i) r.clock();
    CHECK(std::llabs(s.clocks() - 80000) <= 1, "80 kHz clock (" + std::to_string(s.clocks()) + " clocks in 1 s)");
    CHECK(s.registerState() == r.state, "register state matches NoiseRegister");
}

TEST(test_sources_bands)
{
    SourcesBlock s;
    s.prepare();
    const int n = (int)(0.1 * kSimRate);
    std::vector<float> hat(n), cym(n);
    double mh = 0, mc = 0;
    for (int i = 0; i < n; ++i) { s.step(); hat[i] = (float)s.hat(); cym[i] = (float)s.cym(); mh += hat[i]; mc += cym[i]; }
    for (int i = 0; i < n; ++i) { hat[i] -= (float)(mh / n); cym[i] -= (float)(mc / n); }
    const double fh = peakHz(hat, kSimRate, 2000, 15000), fc = peakHz(cym, kSimRate, 1000, 10000);
    std::printf("     sources: hat peak %.0f Hz, cym peak %.0f Hz\n", fh, fc);
    CHECK(fh >= 5500 && fh <= 8500, "hat energy at 5.5-8.5 kHz (recordings: 5.5-7.8)");
    CHECK(fc >= 2500 && fc <= 5000, "cym energy at 2.5-5 kHz (recordings: 3.3-3.9)");
}

// Noise held still: the hat output at 44.1 kHz holds only the oscillators' harmonics; everything more than
// 15 Hz from one stays 60 dB under the peak.
TEST(test_sources_alias)
{
    Circuit c;
    CHECK(c.load(circuitText("sources")), "load");
    c.reset();
    Resampler r;
    r.prepare(44100);
    const int nodes[4] = { c.node("osc1"), c.node("osc2"), c.node("osc3"), c.node("osc4") };
    std::vector<double> osc[4];
    std::vector<double> y;
    const int skip = 4410, n = 32768;   // 1.3 Hz bins: a harmonic's window leakage 15 Hz away is far under -60 dB
    while ((int)y.size() < skip + n) {
        for (int i = r.need(); i > 0; --i) {
            c.step();
            for (int k = 0; k < 4; ++k) osc[k].push_back(c.v(nodes[k]));
            r.push((float)c.v(c.node("hat")));
        }
        y.push_back(r.pop());
    }
    double f0[4];
    for (int k = 0; k < 4; ++k) f0[k] = 1000.0 / periodMs(osc[k], 3.0);
    double mean = 0;
    for (int i = 0; i < n; ++i) mean += y[skip + i];
    mean /= n;
    std::vector<double> mag;
    double peak = 0;
    for (int b = 1; b < n / 2; ++b) {
        double re = 0, im = 0;
        const double w = 2 * kPi * b / n;
        for (int i = 0; i < n; ++i) {
            const double h = 0.5 - 0.5 * std::cos(2 * kPi * i / n);
            re += h * (y[skip + i] - mean) * std::cos(w * i);
            im -= h * (y[skip + i] - mean) * std::sin(w * i);
        }
        mag.push_back(std::sqrt(re * re + im * im));
        peak = std::max(peak, mag.back());
    }
    double worst = -300, worstHz = 0;
    for (int b = 1; b < n / 2; ++b) {
        const double hz = b * 44100.0 / n;
        if (hz > 20000) break;
        bool harmonic = false;
        for (int k = 0; k < 4 && !harmonic; ++k) harmonic = std::fabs(hz - std::round(hz / f0[k]) * f0[k]) <= 15.0;
        if (harmonic) continue;
        const double db = 20 * std::log10(mag[b - 1] / peak + 1e-30);
        if (db > worst) { worst = db; worstHz = hz; }
    }
    std::printf("     sources alias: worst non-harmonic %.1f dB at %.0f Hz\n", worst, worstHz);
    CHECK(worst < -60, "non-harmonic energy under -60 dB");
}

// ---------------------------------------------------------------- Simulated blocks: voices
namespace {
struct BlockHit { double ms; const char* line; };

// One voice block driven by its own SourcesBlock at kSimRate, resampled to 44.1 kHz.
// probe: optional node whose voltage is also returned (at 44.1 kHz, sampled).
// A hit on line "CP" starts a clap train (fireClap). second: return the block's second output (the clap).
std::vector<float> renderBlock(const char* circuit, const std::vector<BlockHit>& hits, double seconds,
                               const char* probe = nullptr, std::vector<float>* probeOut = nullptr, bool second = false)
{
    SourcesBlock src;
    src.prepare();
    VoiceBlock v;
    std::string err;
    if (!v.prepare(circuit, {}, &err)) { std::printf("     prepare failed: %s\n", err.c_str()); return {}; }
    Resampler r;
    r.prepare(44100);
    const int pn = probe ? v.circuit().node(probe) : -1;
    long long t = 0;
    std::vector<float> y;
    const int n = (int)(seconds * 44100);
    for (int k = 0; k < n; ++k) {
        for (int i = r.need(); i > 0; --i, ++t) {
            for (const auto& h : hits)
                if (t == std::llround(h.ms * 0.001 * kSimRate)) {
                    if (std::string(h.line) == "CP") fireClap(v, ClapTiming {});
                    else v.fire(v.line(h.line));
                }
            src.step();
            const double i1 = v.step(src);
            r.push((float)(second ? v.current2() : i1));
        }
        y.push_back(r.pop());
        if (probeOut && pn > 0) probeOut->push_back((float)v.circuit().v(pn));
    }
    return y;
}

// enforce = false: a bound the faithful (untuned) netlist misses, ledgered as a ruling; it is printed as
// OUT OF BOUND and becomes a CHECK again after the user's listening round.
void checkBlockDecay(const char* name, const std::vector<float>& x, double dLo, double dHi, bool enforce = true)
{
    const double d = envDecayMs(x, 44100), t = onsetToPeakMs(x, 44100);
    std::printf("     %s: smoothed -20 dB %.1f ms (bound %.0f-%.0f), onset-to-peak %.1f ms, peak %.1f uA\n", name, d, dLo, dHi, t, 1e6 * peakAbs(x));
    if (enforce) CHECK(d >= dLo && d <= dHi, std::string(name) + " smoothed -20 dB decay");
    else if (d < dLo || d > dHi) std::printf("     OUT OF BOUND: %s smoothed -20 dB %.1f ms (bound %.0f-%.0f)\n", name, d, dLo, dHi);
}
}

TEST(test_metals_dc_op)
{
    VoiceBlock v;
    std::string err;
    CHECK(v.prepare("metals", {}, &err), "prepare: " + err);
    CHECK(v.circuit().dcConverged(), "DC converged");
    printDcOp(v.circuit(), "metals");
    CHECK(nodesWithin(v.circuit(), -1.0, 7.0), "every node within [-1, B1 + 1]");
}

TEST(test_ch_spec)
{
    const auto x = renderBlock("metals", { { 0, "CH" } }, 0.5);
    checkBlockDecay("ch", x, 52, 78);
    const double f = peakHz(std::vector<float>(x.begin(), x.begin() + 4410), 44100, 4000, 12000);
    std::printf("     ch: spectral peak %.0f Hz\n", f);
    CHECK(f >= 5500 && f <= 8500, "ch peak 5.5-8.5 kHz");
}

TEST(test_oh_spec)
{
    checkBlockDecay("oh", renderBlock("metals", { { 0, "OH" } }, 1.5), 535, 803);
}

TEST(test_cy_spec)
{
    const auto x = renderBlock("metals", { { 0, "CY" } }, 2.0);
    checkBlockDecay("cy", x, 278, 416);
    const double d20 = envDecayMs(x, 44100), d40 = envDecayMs(x, 44100, -40.0);
    const std::vector<float> late(x.begin() + 22050, x.begin() + 26460);
    const double f = peakHz(late, 44100, 2000, 6000);
    std::printf("     cy: -40 dB %.0f ms (bound 776-1164), late peak %.0f Hz\n", d40, f);
    CHECK(d40 >= 776 && d40 <= 1164, "cy smoothed -40 dB 776-1164 ms");
    CHECK(d40 >= 2.0 * d20, "cy two-stage: -40 dB time at least twice the -20 dB time");
    CHECK(f >= 2800 && f <= 4500, "cy keeps 2.8-4.5 kHz energy after 500 ms");
}

// A closed hat cuts an open hat's tail (Q4 discharging C8).
TEST(test_choke)
{
    std::vector<float> env;
    const auto x = renderBlock("metals", { { 0, "OH" }, { 50, "CH" } }, 0.5, "eoh", &env);
    const auto ohOnly = renderBlock("metals", { { 0, "OH" } }, 0.5);
    const double before = env[(int)(0.049 * 44100)], after = env[(int)(0.13 * 44100)];
    const double db = 20 * std::log10(rmsAt(x, 44100, 250) / rmsAt(ohOnly, 44100, 250));
    std::printf("     choke: C8 %.2f V -> %.2f V 80 ms after CH; 200 ms after CH %.1f dB vs OH alone\n", before, after, db);
    CHECK(after < 0.5 * before, "C8 discharging after a CH");
    CHECK(db <= -20.0, "choked OH at least 20 dB under OH alone 200 ms after the CH");
}

// Open on closed at the same step: the owner's manual's "Closed Hihat with Accent".
TEST(test_ch_plus_oh)
{
    const auto both = renderBlock("metals", { { 0, "CH" }, { 0, "OH" } }, 1.5);
    const auto ch = renderBlock("metals", { { 0, "CH" } }, 1.5);
    const auto oh = renderBlock("metals", { { 0, "OH" } }, 1.5);
    const double dBoth = envDecayMs(both, 44100), dCh = envDecayMs(ch, 44100), dOh = envDecayMs(oh, 44100);
    std::printf("     ch+oh: peak %.1f uA (ch %.1f), decay %.0f ms (ch %.0f, oh %.0f)\n", 1e6 * peakAbs(both), 1e6 * peakAbs(ch), dBoth, dCh, dOh);
    CHECK(peakAbs(both) > peakAbs(ch), "louder than a closed hat alone");
    CHECK(dBoth < dOh && dBoth > dCh, "shorter than an open hat, longer than a closed hat");
}

TEST(test_metals_leak)
{
    const auto rest = renderBlock("metals", {}, 0.5);
    const auto ch = renderBlock("metals", { { 0, "CH" } }, 0.5);
    const std::vector<float> tail(rest.begin() + 4410, rest.end());
    std::printf("     metals leak at rest: %.2e A peak, %.1f dB under a CH hit\n", peakAbs(tail), 20 * std::log10(peakAbs(tail) / peakAbs(ch) + 1e-30));
    CHECK(std::isfinite(peakAbs(tail)), "finite");
}

TEST(test_bd_dc_op)
{
    VoiceBlock v;
    std::string err;
    CHECK(v.prepare("bd", {}, &err), "prepare: " + err);
    CHECK(v.circuit().dcConverged(), "DC converged");
    printDcOp(v.circuit(), "bd");
    const auto& c = v.circuit();
    const double vbe = c.v(c.node("b10")) - c.v(c.node("e10")), vce = c.v(c.node("k10")) - c.v(c.node("e10"));
    std::printf("     bd: Q10 Vbe %.3f V, Vce %.3f V\n", vbe, vce);
    CHECK(vbe > 0.5 && vbe < 0.8 && vce > 0.3, "Q10 in its active region");
}

TEST(test_bd_spec)
{
    const auto x = renderBlock("bd", { { 0, "BD" } }, 0.5);
    checkBlockDecay("bd", x, 43, 65, false);   // untuned 41.6 ms: ledgered in Task 6
    std::printf("     bd: ring %.1f Hz (recording 50.47)\n", peakHz(x, 44100, 30, 200));
}

// The thump: C46 carries the trigger edge to the bus at once, before the ring's first peak.
TEST(test_bd_thump)
{
    const auto x = renderBlock("bd", { { 0, "BD" } }, 0.2);
    const int lat = (int)std::lround(Resampler().latencySeconds() * 44100);
    float first = 0;
    for (int i = 0; i < lat + 44; ++i) first = std::max(first, std::fabs(x[i]));
    int pk = 0;
    for (size_t i = 0; i < x.size(); ++i) if (std::fabs(x[i]) > std::fabs(x[pk])) pk = (int)i;
    std::printf("     bd thump: %.1f uA within 1 ms of the trigger; ring peak %.1f uA at %.1f ms\n", 1e6 * first, 1e6 * std::fabs(x[pk]), (pk - lat) / 44.1);
    CHECK(first > 0.05f * std::fabs(x[pk]), "the bus moves within 1 ms of the trigger");
    CHECK(pk - lat > 44, "the ring peaks later than that");
}

TEST(test_sd_dc_op)
{
    VoiceBlock v;
    std::string err;
    CHECK(v.prepare("sdcp", {}, &err), "prepare: " + err);
    CHECK(v.circuit().dcConverged(), "DC converged");
    printDcOp(v.circuit(), "sdcp");
    const auto& c = v.circuit();
    std::printf("     sd: Q11 Vbe %.3f V, Vce %.3f V\n", c.v(c.node("b11")) - c.v(c.node("e11")), c.v(c.node("k11")) - c.v(c.node("e11")));
    // Below oscillation: with no trigger the tone stage stays quiet.
    const auto rest = renderBlock("sdcp", {}, 1.0);
    const auto hit = renderBlock("sdcp", { { 0, "SD" } }, 0.3);
    const std::vector<float> late(rest.begin() + 22050, rest.end());
    std::printf("     sd at rest: %.2e A peak after 0.5 s (%.1f dB under a hit)\n", peakAbs(late), 20 * std::log10(peakAbs(late) / peakAbs(hit) + 1e-30));
    CHECK(peakAbs(late) < 1e-3f * peakAbs(hit), "no self-oscillation");
}

TEST(test_sd_spec)
{
    const auto x = renderBlock("sdcp", { { 0, "SD" } }, 0.5);
    checkBlockDecay("sd", x, 38, 56, false);   // untuned 58.9 ms: ledgered in Task 7
    std::printf("     sd: tone %.1f Hz (recording 245.6), onset-to-peak printed above (recording 2.5 ms)\n", peakHz(x, 44100, 150, 400));
}

TEST(test_cp_dc_op)
{
    VoiceBlock v;
    std::string err;
    CHECK(v.prepare("sdcp", {}, &err), "prepare: " + err);
    const auto& c = v.circuit();
    std::printf("     cp: Q24 Vbe %.3f V, Vce %.3f V\n", c.v(c.node("b24")), c.v(c.node("k24")));
    CHECK(c.v(c.node("b24")) > 0.5 && c.v(c.node("b24")) < 0.8 && c.v(c.node("k24")) > 0.3, "Q24 in its active region");
}

TEST(test_cp_spec)
{
    const auto x = renderBlock("sdcp", { { 0, "CP" } }, 0.5, nullptr, nullptr, true);
    checkBlockDecay("cp", x, 93, 139, false);   // untuned 72.2 ms: ledgered in Task 8
    std::printf("     cp: peak %.0f Hz (recording 951)\n", peakHz(x, 44100, 500, 2000));
    const auto sdOut = renderBlock("sdcp", { { 0, "CP" } }, 0.5);
    std::printf("     cp on the snare's output: %.1f dB under the clap\n", 20 * std::log10(peakAbs(sdOut) / peakAbs(x) + 1e-30));
}

TEST(test_cp_bursts)
{
    const auto x = renderBlock("sdcp", { { 0, "CP" } }, 0.5, nullptr, nullptr, true);
    const auto b = burstTimesMs(x, 44100);
    std::printf("     cp bursts at");
    for (double tt : b) std::printf(" %.1f", tt);
    std::printf(" ms from onset (recording: ~1.5, 12.2, 23.2)\n");
    CHECK(b.size() >= 3, "three bursts");
    if (b.size() >= 3) {
        CHECK(std::fabs((b[1] - b[0]) - 10.9) <= 1.0, "second burst 10.9 ms after the first");
        CHECK(std::fabs((b[2] - b[0]) - 22.0) <= 1.0, "third burst 22.0 ms after the first");
    }
}

// A clap retriggered mid-train restarts it: one train of three bursts after the retrigger, nothing stacked.
TEST(test_cp_retrigger_mid_burst)
{
    const auto x = renderBlock("sdcp", { { 0, "CP" }, { 15, "CP" } }, 0.5, nullptr, nullptr, true);
    bool ok = true;
    for (float v2 : x) ok = ok && std::isfinite(v2);
    CHECK(ok, "finite");
    const int at = (int)(0.015 * 44100) + (int)std::lround(Resampler().latencySeconds() * 44100);
    const std::vector<float> after(x.begin() + at, x.end());
    const auto b = burstTimesMs(after, 44100);
    CHECK(b.size() == 3, "exactly one train of three bursts after the retrigger (" + std::to_string(b.size()) + ")");
}

// ---------------------------------------------------------------- Renders (compare.py, mirror_check.py)
TEST(test_render_wavs)
{
    const auto dir = g_buildDir / "renders";
    std::filesystem::create_directories(dir);
    const int sr = 44100;
    {
        Sources src;
        src.prepare(sr);
        std::vector<float> hat(sr / 2), cym(sr / 2);
        for (size_t i = 0; i < hat.size(); ++i) { const auto f = src.next(); hat[i] = f.hat; cym[i] = f.cym; }
        writeWav16(dir / "sources_hat.wav", fullScale(hat), sr);
        writeWav16(dir / "sources_cym.wav", fullScale(cym), sr);
    }
    { Kick v; writeWav16(dir / "bd.wav", fullScale(renderHit(v, sr, sr / 2)), sr); }
    { Snare v; writeWav16(dir / "sd.wav", fullScale(renderHit(v, sr, sr / 2)), sr); }
    writeWav16(dir / "ch.wav", fullScale(renderMetals(sr, sr / 2, { { 0, 1, 0, 0 } })), sr);
    writeWav16(dir / "oh.wav", fullScale(renderMetals(sr, sr * 3 / 2, { { 0, 0, 1, 0 } })), sr);
    writeWav16(dir / "cy.wav", fullScale(renderMetals(sr, sr * 2, { { 0, 0, 0, 1 } })), sr);
    { Clap v; writeWav16(dir / "cp.wav", fullScale(renderHit(v, sr, sr / 2)), sr); }
    CHECK(std::filesystem::exists(dir / "sources_cym.wav"), "renders written");
}

int main(int argc, char** argv)
{
    // engine_tests.exe lives in build/<Config>/; renders go to build/renders.
    g_buildDir = std::filesystem::absolute(argv[0]).parent_path().parent_path();
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int ran = 0;
    for (auto& t : registry()) {
        if (filter && !std::strstr(t.name, filter)) continue;
        g_current = t.name;
        int before = g_failures;
        t.fn();
        ++ran;
        std::printf("%s %s\n", g_failures == before ? "ok  " : "FAIL", t.name);
    }
    if (g_failures) { std::printf("%d FAILURE(S) in %d test(s)\n", g_failures, ran); return 1; }
    std::printf("ALL PASS (%d tests)\n", ran);
    return 0;
}
