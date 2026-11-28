#include "Output.h"
#include <cmath>

namespace defbox {

void OutputStage::prepare(double sr)
{
    smoothK = (float)(1.0 - std::exp(-1.0 / (0.010 * sr)));
    envK = (float)std::exp(-1.0 / (0.047 * sr)); // R99 100k x C57 0.47uF
    env = 0;
    b = tb; a = ta; v = tv;
    snap = true;
}

void OutputStage::setControls(float balance01, float accent01, float volume01)
{
    tb = balance01; ta = accent01; tv = volume01;
    if (snap) { b = tb; a = ta; v = tv; snap = false; }
}

float OutputStage::process(float drums, float metals, float clap, float* ownGain)
{
    b += smoothK * (tb - b); a += smoothK * (ta - a); v += smoothK * (tv - v);
    const float gv = (1.0f + 2.0f * a * env) * v * v;
    env *= envK;
    if (ownGain) *ownGain = gv;
    const float y = gv * (2.0f * (1.0f - b) * drums + 2.0f * b * metals + clap), m = std::fabs(y);
    return m <= 0.8f ? y : std::copysign(0.8f + 0.2f * std::tanh((m - 0.8f) / 0.2f), y);
}

} // namespace defbox
