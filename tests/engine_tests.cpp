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
