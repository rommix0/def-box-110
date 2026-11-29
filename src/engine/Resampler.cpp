#include "Resampler.h"
#include <algorithm>
#include <cmath>

namespace defbox {

namespace {
constexpr double kPi = 3.14159265358979323846;

double besselI0(double x)
{
    double sum = 1, term = 1;
    for (int k = 1; k < 50; ++k) {
        term *= (x / (2 * k)) * (x / (2 * k));
        sum += term;
        if (term < 1e-12 * sum) break;
    }
    return sum;
}
}

void Resampler::prepare(double sr, double inSr)
{
    hostSr = sr;
    outN = std::max(1LL, (long long)std::llround(sr));
    inN = std::max(1LL, (long long)std::llround(inSr));
    // Passband to 20 kHz, 80 dB down from 22.05 kHz; under a 44.1 kHz host both scale with it (to 0.4535 of the
    // host rate and its Nyquist). Cutoff halfway; the length grows as the transition narrows (480 taps at 192 kHz
    // for 2.05 kHz). Kaiser beta for 80 dB.
    const double pass = std::min(20000.0, 0.4535 * sr), stop = std::min(22050.0, 0.5 * sr);
    taps = std::clamp((int)std::lround(480.0 * inSr / 192000.0 * 2050.0 / (stop - pass)), 2, kRing - 16);
    const double fc = 0.5 * (pass + stop) / (double)inN, beta = 0.1102 * (80.0 - 8.7), half = taps / 2.0;
    table.assign((size_t)taps * kPhases + 1, 0.0f);
    for (size_t j = 0; j < table.size(); ++j) {
        const double t = (double)j / kPhases - half;          // input samples from the kernel's centre
        const double sinc = t == 0 ? 1.0 : std::sin(2 * kPi * fc * t) / (2 * kPi * fc * t);
        const double r = t / half;
        const double w = std::fabs(r) >= 1 ? 0.0 : besselI0(beta * std::sqrt(1 - r * r)) / besselI0(beta);
        table[j] = (float)(2 * fc * sinc * w);
    }
    ring.assign(kRing, 0.0f);
    reset();
}

void Resampler::reset()
{
    std::fill(ring.begin(), ring.end(), 0.0f);
    k = pushed = 0;
    zeros = taps;
}

// Output k sits at input time t_k = k * in / host, and is the filtered input at t_k - taps / 2:
// it uses inputs floor(t_k) - taps + 1 ... floor(t_k).
int Resampler::need() const
{
    const long long last = k * inN / outN;
    return (int)std::max(0LL, last + 1 - pushed);
}

void Resampler::push(float x)
{
    ring[(size_t)(pushed++ & (kRing - 1))] = x;
    zeros = x == 0.0f ? zeros + 1 : 0;
}

float Resampler::pop()
{
    const long long num = k * inN;
    const long long base = num / outN;
    const double frac = (double)(num % outN) / (double)outN;
    ++k;
    if (zeros >= taps) return 0.0f;          // the whole window is silence (a sleeping block)
    // Tap for input base - j sits at kernel position (j + frac) from the causal end.
    double acc = 0;
    for (int j = 0; j < taps; ++j) {
        const long long i = base - j;
        if (i < 0) break;
        const double pos = (j + frac) * kPhases;
        const int p = (int)pos;
        const double f = pos - p;
        const double hv = table[p] + f * (table[p + 1] - table[p]);
        acc += hv * ring[(size_t)(i & (kRing - 1))];
    }
    return (float)acc;
}

double Resampler::latencySeconds() const { return (taps / 2.0) / (double)inN; }
int Resampler::latencyHost() const { return (int)std::lround(latencySeconds() * hostSr); }

} // namespace defbox
