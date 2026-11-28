#include "Sources.h"
#include <algorithm>
#include <cmath>

namespace defbox {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

void SquareOsc::set(double sr, double periodMs, double phase0)
{
    const double f0 = 1000.0 / periodMs;
    inc = f0 / sr;
    const double fMax = std::min(20000.0, 0.45 * sr);
    kMax = std::max(1, (int)(fMax / f0));
    if (!started) { phase = phaseStart = phase0 - std::floor(phase0); started = true; }
}

float SquareOsc::next()
{
    // (4/pi) * sum over odd k of sin(k phi) / k, with e^{ik phi} stepped by e^{2i phi}.
    const double ph = 2.0 * kPi * phase;
    const double c = std::cos(ph), s = std::sin(ph);
    const double c2 = c * c - s * s, s2 = 2.0 * s * c;
    double zc = c, zs = s, sum = 0.0;
    for (int k = 1; k <= kMax; k += 2) {
        sum += zs / k;
        const double nc = zc * c2 - zs * s2;
        zs = zs * c2 + zc * s2;
        zc = nc;
    }
    phase += inc;
    if (phase >= 1.0) phase -= 1.0;
    return (float)(4.0 / kPi * sum);
}

void NoiseSource::prepare(double sr, double clockHz)
{
    inc = clockHz / sr;
    reset();
}

void NoiseSource::reset()
{
    reg = {};
    pos = 0;
    level = held = (reg.state >> 17) ? 1.0f : -1.0f;
    nClocks = 0;
}

float NoiseSource::next()
{
    // Advance one sample. Every clock inside it is a step of height h at x samples before now;
    // polyBLEP spreads it over the previous sample (held) and this one.
    pos += inc;
    float now = 0.0f; // corrections for this sample
    while (pos >= 1.0) {
        pos -= 1.0;
        const float newLevel = reg.clock() ? 1.0f : -1.0f;
        const float h = newLevel - level;
        level = newLevel;
        ++nClocks;
        const float x = (float)(pos / inc); // 0..1: how long ago the edge was, in samples
        held += h * 0.5f * x * x;
        now -= h * 0.5f * (1.0f - x) * (1.0f - x);
    }
    const float out = held;
    held = level + now;
    return out;
}

void Sources::prepare(double sr, const SourceParams& p)
{
    params = p;
    for (int i = 0; i < 4; ++i) { osc[i] = {}; osc[i].set(sr, p.periodMs[i], 0.25 * i); }
    noise.prepare(sr, p.noiseHz);
    hatBp.bandpass(sr, p.hatBpHz, p.hatBpQ);
    cymBp.bandpass(sr, p.cymBpHz, p.cymBpQ);
    noiseLp1.lowpass(sr, 18000.0, 0.7071);
    noiseLp2.lowpass(sr, 18000.0, 0.7071);
    hatHp.set(sr, 1000.0 / (2.0 * kPi * p.hatHpHz));
    cymHp.set(sr, 1000.0 / (2.0 * kPi * p.cymHpHz));
    reset();
}

void Sources::reset()
{
    for (auto& o : osc) o.reset();
    noise.reset();
    hatBp.reset(); cymBp.reset(); hatHp.reset(); cymHp.reset(); noiseLp1.reset(); noiseLp2.reset();
}

SourceFrame Sources::next()
{
    float o[5];
    for (int i = 0; i < 4; ++i) o[i] = osc[i].next();
    o[4] = noise.next();
    float h = 0, c = 0;
    for (int i = 0; i < 5; ++i) { h += params.hatMix[i] * o[i]; c += params.cymMix[i] * o[i]; }
    return { hatBp.process(hatHp.process(h)), cymBp.process(cymHp.process(c)), noiseLp2.process(noiseLp1.process(o[4])) };
}

} // namespace defbox
