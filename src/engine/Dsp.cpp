#include "Dsp.h"
#include <algorithm>
#include <cmath>

namespace defbox {

namespace {
constexpr double kPi = 3.14159265358979323846;

struct Rbj { double c, al, a0; };
Rbj rbj(double sr, double hz, double q)
{
    const double w = 2.0 * kPi * std::min(hz, 0.45 * sr) / sr;
    const double al = std::sin(w) / (2.0 * q);
    return { std::cos(w), al, 1.0 + al };
}
}

void Resonator::set(double sr, double hz, double tauMs)
{
    const double r = std::exp(-1.0 / (tauMs * 0.001 * sr));
    a1 = (float)(2.0 * r * std::cos(2.0 * kPi * std::min(hz, 0.45 * sr) / sr));
    a2 = (float)(r * r);
}

void Biquad::highpass(double sr, double hz, double q)
{
    const auto [c, al, a0] = rbj(sr, hz, q);
    b0 = (float)((1.0 + c) / 2.0 / a0); b1 = (float)(-(1.0 + c) / a0); b2 = b0;
    a1 = (float)(-2.0 * c / a0); a2 = (float)((1.0 - al) / a0);
}

void Biquad::lowpass(double sr, double hz, double q)
{
    const auto [c, al, a0] = rbj(sr, hz, q);
    b0 = (float)((1.0 - c) / 2.0 / a0); b1 = (float)((1.0 - c) / a0); b2 = b0;
    a1 = (float)(-2.0 * c / a0); a2 = (float)((1.0 - al) / a0);
}

void Biquad::bandpass(double sr, double hz, double q)
{
    const auto [c, al, a0] = rbj(sr, hz, q);
    b0 = (float)(al / a0); b1 = 0; b2 = -b0;
    a1 = (float)(-2.0 * c / a0); a2 = (float)((1.0 - al) / a0);
}

void OnePoleHP::set(double sr, double tauMs)
{
    const double rc = tauMs * 0.001, dt = 1.0 / sr;
    a = (float)(rc / (rc + dt));
}

void OnePoleLP::set(double sr, double hz) { k = (float)(1.0 - std::exp(-2.0 * kPi * hz / sr)); }

void Decay::set(double sr, double tauMs, float gateLevel)
{
    k = (float)std::exp(-1.0 / (tauMs * 0.001 * sr));
    gate = gateLevel;
}

} // namespace defbox
