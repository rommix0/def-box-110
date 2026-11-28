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
    const double grid = 2.0 * clockHz;
    step = grid / sr;
    constexpr double kButter8Q[4] = { 0.50980, 0.60134, 0.89998, 2.56292 };
    for (int i = 0; i < 4; ++i) lp[i].lowpass(grid, 16000.0, kButter8Q[i]);
    reset();
}

void NoiseSource::reset()
{
    reg = {};
    pos = 0;
    level = (reg.state >> 17) ? 1.0f : -1.0f;
    prevY = curY = 0;
    half = 0;
    nClocks = 0;
    for (auto& f : lp) f.reset();
}

void NoiseSource::tick()
{
    if (++half == 2) { half = 0; level = reg.clock() ? 1.0f : -1.0f; ++nClocks; }
    float y = level;
    for (auto& f : lp) y = f.process(y);
    prevY = curY;
    curY = y;
}

float NoiseSource::next()
{
    pos += step;
    while (pos >= 1.0) { pos -= 1.0; tick(); }
    return prevY + (curY - prevY) * (float)pos;
}

void Sources::prepare(double sr, const SourceParams& p)
{
    params = p;
    for (int i = 0; i < 4; ++i) { osc[i] = {}; osc[i].set(sr, p.periodMs[i], 0.25 * i); }
    noise.prepare(sr, p.noiseHz);
    hatBp.bandpassMatched(sr, p.hatBpHz, p.hatBpQ); // broad and high: matched, so every rate sounds alike
    cymBp.bandpassMatched(sr, p.cymBpHz, p.cymBpQ);
    hatHp.set(sr, 1000.0 / (2.0 * kPi * p.hatHpHz));
    cymHp.set(sr, 1000.0 / (2.0 * kPi * p.cymHpHz));
    reset();
}

void Sources::reset()
{
    for (auto& o : osc) o.reset();
    noise.reset();
    hatBp.reset(); cymBp.reset(); hatHp.reset(); cymHp.reset();
}

SourceFrame Sources::next()
{
    float o[5];
    for (int i = 0; i < 4; ++i) o[i] = osc[i].next();
    o[4] = noise.next();
    float h = 0, c = 0;
    for (int i = 0; i < 5; ++i) { h += params.hatMix[i] * o[i]; c += params.cymMix[i] * o[i]; }
    return { hatBp.process(hatHp.process(h)), cymBp.process(cymHp.process(c)), o[4] };
}

} // namespace defbox
