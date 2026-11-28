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
    // At 192 kHz each clock spans 2.4 samples, so the sample nearest the middle of each clock
    // period is clear of the band-limited edges. With the one sample of latency, the n-th
    // output (0-based) is the signal at time n / sr.
    const double sr = 192000.0;
    NoiseSource src;
    src.prepare(sr, 80000.0);
    std::vector<float> y((size_t)(0.1 * sr) + 4);
    for (auto& s : y) s = src.next();
    NoiseRegister ref;
    int bad = 0, n = 0;
    for (int k = 1; k < 7990; ++k) {
        const int bit = ref.clock(); // level from clock k until clock k+1
        const size_t j = (size_t)std::lround((k + 0.5) / 80000.0 * sr);
        bad += (y[j] > 0) != (bit == 1);
        ++n;
    }
    CHECK(bad == 0, std::to_string(bad) + " of " + std::to_string(n) + " clocks with the wrong sign at 192 kHz");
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

TEST(test_sources_bands)
{
    for (double sr : { 44100.0, 96000.0 }) {
        Sources src;
        src.prepare(sr);
        // 0.1 s: peakHz steps 10 Hz above 2 kHz, so each partial's main lobe must be wider than
        // that (at 0.5 s a lobe is ~8 Hz wide and the grid can straddle the strongest partial).
        const int n = (int)(0.1 * sr);
        std::vector<float> hat(n), cym(n);
        for (int i = 0; i < n; ++i) { const auto f = src.next(); hat[i] = f.hat; cym[i] = f.cym; }
        const double fh = peakHz(hat, sr, 2000, 15000), fc = peakHz(cym, sr, 1000, 10000);
        std::printf("     sources @%.0f: IC5a peak %.0f Hz, IC5b peak %.0f Hz\n", sr, fh, fc);
        CHECK(fh >= 5500 && fh <= 8500, "IC5a energy at 5.5-8.5 kHz (recordings: 5.5-7.8)");
        CHECK(fc >= 2800 && fc <= 4500, "IC5b energy at 2.8-4.5 kHz (cymbal: 3.3-3.9)");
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

TEST(test_bd_spec)
{
    Kick v;
    const auto x = renderHit(v, 44100, 22050);
    const double f = peakHz(x, 44100, 40, 200), d = envDecayMs(x, 44100), t = onsetToPeakMs(x, 44100);
    std::printf("     bd: ring %.1f Hz (ref %.1f), smoothed decay %.1f ms (ref 54), onset-to-peak %.1f ms (ref 9.6)\n", f, kBdRefHz, d, t);
    CHECK(std::fabs(f - kBdRefHz) <= 0.04 * kBdRefHz, "ring within 4% of the recording");
    CHECK(d >= 43 && d <= 65, "smoothed -20 dB decay 43-65 ms");
    CHECK(t >= 8.6 && t <= 10.6, "onset-to-peak 8.6-10.6 ms");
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

TEST(test_sd_spec)
{
    Snare v;
    const auto x = renderHit(v, 44100, 22050);
    const double f = peakHz(x, 44100, 150, 400), d = envDecayMs(x, 44100), t = onsetToPeakMs(x, 44100);
    std::printf("     sd: tone %.1f Hz (ref 245.6), smoothed decay %.1f ms (ref 47), onset-to-peak %.1f ms (ref 2.5)\n", f, d, t);
    CHECK(f >= 238 && f <= 258, "tone 238-258 Hz");
    CHECK(d >= 38 && d <= 56, "smoothed -20 dB decay 38-56 ms");
    CHECK(t >= 1.5 && t <= 3.5, "onset-to-peak 1.5-3.5 ms");
}

TEST(test_sd_rates) { checkRates<Snare>("sd", 0.5); }
TEST(test_sd_retrigger) { checkRetrigger<Snare>("sd"); }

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
