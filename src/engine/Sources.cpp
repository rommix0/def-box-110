#include "Sources.h"

namespace defbox {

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

} // namespace defbox
