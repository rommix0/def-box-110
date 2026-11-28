#include "Voices.h"
#include <algorithm>
#include <cmath>

namespace defbox {

namespace {
constexpr double kPulseMs = 1.0; // CPU trigger lines: active-low 1 ms pulses

// Every voice peaks at this level at Balance centre until the levels are chosen by ear.
constexpr float kLevel = 0.5f;

// Constants fitted to the reference recordings with tools/voicefit.py (loss: 1/3-octave spectrum,
// smoothed -20 / -40 dB decay, centroid, pitch, band envelopes over 80 ms, 1 ms attack envelope,
// onset-to-peak), each pitch held to its recording.
namespace kick {
// Circuit start: shaping R68 68k x C44 22nF (tau 1.5 ms, 106 Hz); everything below is fitted.
// The recording dips -0.29, then its first lobe (+0.92) lasts 4 ms and the next ones 9 and 10.5 ms:
// the ring's pitch starts at (1 + sweep) x hz and falls with sweepMs. rise: the trigger's rising
// edge relative to its falling edge. The free fit puts the dip on the pulse's release (thumpMix < 0,
// rise 3.6); forcing it onto the falling edge, as the circuit suggests, fitted worse (loss 27.8 vs
// 23.5, onset-to-peak 10.7 ms vs 9.6). Fit: ring 51 Hz (rec 50), smoothed -20 dB 54.5 ms (54.1),
// -40 dB 112 ms (109), onset-to-peak 9.7 ms (9.6), band distance 7.9 dB (high bands 10-16 dB low).
constexpr double hz = 50.372, tauMs = 18.646, shapeHz = 368.48, thumpCapMs = 35.252, edgeLpHz = 5845.6,
                 bodyHz = 288.71, bodyTauMs = 4.9952, sweep = 1.1047, sweepMs = 8.0571;
constexpr float drive = 0.6506f, thumpMix = -0.19236f, rise = 3.5923f, bodyMix = -0.40993f;
}

namespace snare {
// Circuit start: tone 248 Hz; noise envelope R105 15k x C52 1uF = 15 ms; noise high-passes C32/C33
// (~1 kHz) and C37 6.8nF / R85 5.6k (4.2 kHz); swing VCA tanh(g e) / tanh(g). Fitted (loss 22.5):
// tone 246 Hz (rec 246), centroid 8.3 kHz (8.8), smoothed -20 dB 47.6 ms (47.1), -40 dB 111 ms (134),
// onset-to-peak 2.2 ms (2.5), band distance 6.1 dB.
constexpr double hz = 244.58, toneTauMs = 9.339, shapeHz = 415.57, noiseTauMs = 26.141, attackMs = 2.8118,
                 hp1Hz = 27.366, hp2Hz = 1278.2, thumpCapMs = 16.308, edgeLpHz = 181.47;
constexpr float toneMix = 1.6728f, vcaG = 0.39529f, drive = 0.10345f, thumpMix = 0.20423f, rise = 1.7121f;
}
}

int pulseSamples(double sr) { return (int)std::lround(kPulseMs * 0.001 * sr); }

// Three offline passes over one hit: normalise each part, then the core mix, then the output.
template <class V> void calibrate(V& v, double sr)
{
    const int n = (int)(0.4 * sr);
    v.partGain = { 1, 1, 1, 1, 1 };
    v.coreGain = v.outGain = 1.0f;
    v.driveNorm = std::tanh(v.drive);
    Sources src;

    VoiceBase::Parts peak {};
    src.prepare(sr); v.reset(); v.trigger();
    for (int i = 0; i < n; ++i) {
        const auto p = v.parts(src.next());
        for (int k = 0; k < VoiceBase::kMaxParts; ++k) peak[k] = std::max(peak[k], std::fabs(p[k]));
    }
    for (int k = 0; k < VoiceBase::kMaxParts; ++k) v.partGain[k] = peak[k] > 0 ? 1.0f / peak[k] : 0.0f;

    float corePeak = 1e-9f;
    src.prepare(sr); v.reset(); v.trigger();
    for (int i = 0; i < n; ++i) corePeak = std::max(corePeak, std::fabs(v.core(v.parts(src.next()))));
    v.coreGain = 1.0f / corePeak;

    float outPeak = 1e-9f;
    src.prepare(sr); v.reset(); v.trigger();
    for (int i = 0; i < n; ++i) outPeak = std::max(outPeak, std::fabs(v.next(src.next())));
    v.outGain = v.level / outPeak;
    v.reset();
}

float VoiceBase::pulse()
{
    if (pulseLeft <= 0) return 0.0f;
    --pulseLeft;
    return 1.0f;
}

float VoiceBase::finish(float core, float thumpRaw) const
{
    return outGain * (coreSign * std::tanh(drive * coreGain * core) / driveNorm + thumpMix * partGain[0] * thumpRaw);
}

// Kick --------------------------------------------------------------------------------------------
void Kick::prepare(double sr)
{
    pulseLen = pulseSamples(sr);
    level = kLevel; drive = kick::drive; thumpMix = kick::thumpMix; coreSign = 1.0f;
    shape.set(sr, kick::shapeHz);
    edgeLp.set(sr, kick::edgeLpHz);
    thumpCap.set(sr, kick::thumpCapMs);
    ring.set(sr, kick::hz, kick::tauMs);
    ringR = std::exp(-1.0 / (kick::tauMs * 0.001 * sr));
    ringW = 2.0 * 3.14159265358979323846 * kick::hz / sr;
    sweepK = std::exp(-1.0 / (kick::sweepMs * 0.001 * sr));
    sweepStart = kick::sweep;
    body.set(sr, kick::bodyHz, kick::bodyTauMs);
    calibrate(*this, sr);
}

VoiceBase::Parts Kick::parts(const SourceFrame&)
{
    const float p = pulse();
    const float e = edge.process(p, kick::rise);
    if (sweep > 1e-6) { ring.a1 = 2.0 * ringR * std::cos(ringW * (1.0 + sweep)); sweep *= sweepK; }
    const float s = shape.process(p);
    return { thumpCap.process(edgeLp.process(e)), ring.process(s), body.process(s), 0.0f, 0.0f };
}

float Kick::core(const Parts& p) const { return partGain[1] * p[1] + kick::bodyMix * partGain[2] * p[2]; }

void Kick::reset()
{
    pulseLeft = 0; sweep = 0; edge.reset();
    shape.reset(); edgeLp.reset(); thumpCap.reset(); ring.reset(); body.reset();
}

// Snare -------------------------------------------------------------------------------------------
namespace {
double hzToTauMs(double hz) { return 1000.0 / (2.0 * 3.14159265358979323846 * hz); }
}

void Snare::prepare(double sr)
{
    pulseLen = pulseSamples(sr);
    level = kLevel; drive = snare::drive; thumpMix = snare::thumpMix; coreSign = 1.0f;
    shape.set(sr, snare::shapeHz);
    edgeLp.set(sr, snare::edgeLpHz);
    attack.set(sr, 1000.0 / (2.0 * 3.14159265358979323846 * snare::attackMs));
    thumpCap.set(sr, snare::thumpCapMs);
    hp1.set(sr, hzToTauMs(snare::hp1Hz));
    hp2.set(sr, hzToTauMs(snare::hp2Hz));
    tone.set(sr, snare::hz, snare::toneTauMs);
    envK = (float)std::exp(-1.0 / (snare::noiseTauMs * 0.001 * sr));
    calibrate(*this, sr);
}

VoiceBase::Parts Snare::parts(const SourceFrame& f)
{
    const float p = pulse();
    const float e = edge.process(p, snare::rise);
    const float a = attack.process(env);
    env *= envK;
    const float vca = std::tanh(snare::vcaG * a) / std::tanh(snare::vcaG);
    const float n = hp2.process(hp1.process(f.noise)) * vca;
    return { thumpCap.process(edgeLp.process(e)), tone.process(shape.process(p)), n, 0.0f, 0.0f };
}

float Snare::core(const Parts& p) const { return snare::toneMix * partGain[1] * p[1] + partGain[2] * p[2]; }

void Snare::reset()
{
    pulseLeft = 0; env = 0; edge.reset();
    shape.reset(); edgeLp.reset(); attack.reset(); thumpCap.reset(); hp1.reset(); hp2.reset(); tone.reset();
}

} // namespace defbox
