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
    a1 = 2.0 * r * std::cos(2.0 * kPi * std::min(hz, 0.45 * sr) / sr);
    a2 = r * r;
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

void Biquad::bandpassMatched(double sr, double hz, double q)
{
    const double w0 = 2.0 * kPi * std::min(hz, 0.45 * sr) / sr, z = 1.0 / (2.0 * q);
    const double e = std::exp(-z * w0);
    const double d1 = z <= 1.0 ? 2.0 * e * std::cos(std::sqrt(1.0 - z * z) * w0) : 2.0 * e * std::cosh(std::sqrt(z * z - 1.0) * w0);
    const double c1 = -d1, c2 = e * e; // denominator 1 + c1 z^-1 + c2 z^-2
    const double A0 = (1 + c1 + c2) * (1 + c1 + c2), A1 = (1 - c1 + c2) * (1 - c1 + c2), A2 = -4.0 * c2;
    const double p1 = std::sin(w0 / 2) * std::sin(w0 / 2), p0 = 1.0 - p1, p2 = 4.0 * p0 * p1;
    const double x = (sr / 2.0) / hz, hn = (x / q) * (x / q) / ((1 - x * x) * (1 - x * x) + (x / q) * (x / q));
    const double B1 = A1 * hn, B2 = (A0 * p0 + A1 * p1 + A2 * p2 - B1 * p1) / p2;
    const double r = std::sqrt(std::max(0.0, B1 / 4.0 + B2)), h = std::sqrt(B1) / 2.0;
    b0 = (float)((h + r) / 2.0); b2 = (float)((h - r) / 2.0); b1 = -(b0 + b2);
    a1 = (float)c1; a2 = (float)c2;
}

void OnePoleHP::set(double sr, double tauMs)
{
    const double ad = std::exp(-1.0 / (tauMs * 0.001 * sr));
    const double x = kPi * sr * tauMs * 0.001;          // (sr / 2) / fc
    const double nyq = x / std::sqrt(1.0 + x * x);      // analog magnitude at Nyquist
    a = (float)ad;
    g = (float)(nyq * (1.0 + ad) / 2.0);                // digital magnitude at Nyquist is 2g / (1 + a)
}

void OnePoleLP::set(double sr, double hz) { k = (float)(1.0 - std::exp(-2.0 * kPi * hz / sr)); }

void Decay::set(double sr, double tauMs, float gateLevel)
{
    k = (float)std::exp(-1.0 / (tauMs * 0.001 * sr));
    gate = gateLevel;
}

} // namespace defbox
