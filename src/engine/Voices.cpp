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

namespace metals {
// Circuit start: CH R53 33k x C7 0.47uF = 15.5 ms; OH R20 470k x C8 1uF = 470 ms; CY short 10 ms;
// CY long C18 1uF x R44 680k = 680 ms then R45 33k x C21 1uF = 33 ms; HP C22/C24 ~3 kHz. Peaks are
// relative to CH (1). Fitted jointly to CH, OH and CY (loss 76.8, with SourceParams' filters, noise weight
// and osc4 period): CH smoothed -20 dB 64.1 ms (rec 65.0), centroid 10.9 kHz (10.6), first-100 ms peak
// 7800 Hz (7798), band distance 13.0 dB (the recording has a low floor, -30..-45 dB under 1.6 kHz, that the
// shared thump does not reproduce); OH 662 ms (669), 11.2 kHz (11.1), 4.1 dB, -40 dB 1205 ms (888);
// CY -20 dB 345 ms (347), -40 dB 952 ms (966), 10.3 kHz (10.5), 6.2 dB, 500-600 ms peak 3344 Hz (3344).
// Choke values are designer's calls (no recording covers them): R19 x C8 = 82 ms would leave OH at
// ~60%, contradicting the owner's manual (OH + CH = closed hat). 35 ms: OH under 10% within 80 ms of a CH
// yet lingering a little past the CH, so OH + CH is a louder, slightly longer closed hat.
constexpr double tauCh = 22.49, tauOh = 282.86, tauCs = 19.113, tauL1 = 320.96, tauL2 = 160.55, atkChMs = 1.7658,
                 atkOhMs = 0.83401, atkCyMs = 0.76226, hpHz = 12918.0, hpLHz = 2346.8, chokeMs = 35.0,
                 thumpLpHz = 19.197, thumpCapMs = 45.925;
constexpr float pkOh = 0.70715f, pkCs = 1.1517f, vcaG = 0.83548f, gate = 0.0024178f, gateL = 0.24095f, mixL = 0.34943f,
                chokeThr = 0.03f, wL = 0.24269f, thumpMix = 0.20543f, rise = 1.5307f;
}

namespace clap {
// Circuit start: burst R108 10k x C48 0.47uF = 4.7 ms; tail ~150 ms (C50); Q24 band-pass ~1 kHz.
// CPI pulse spacing pinned to the recording's burst peaks (10.9, 22.0 ms); CPII with the third
// (reading of "CP TRIG"). Fitted (loss 52.8): peak 956 Hz (rec 951), centroid 3.3 kHz (3.5),
// smoothed -20 dB 107 ms (116), -40 dB 222 ms (335), onset-to-peak 12.3 ms (12.2), band distance 3.9 dB.
constexpr double bpHz = 995.16, bpQ = 2.6311, burstMs = 1.8118, tailMs = 52.464, t2Ms = 10.9, t3Ms = 21.961,
                 attackMs = 0.84217;
constexpr float tailLevel = 0.14167f, vcaG = 1.7716f, drive = 0.27192f, firstLevel = 0.50151f;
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

// Metals ------------------------------------------------------------------------------------------
namespace {
float decayK(double sr, double ms) { return (float)std::exp(-1.0 / (ms * 0.001 * sr)); }
double tauToHz(double ms) { return 1000.0 / (2.0 * 3.14159265358979323846 * ms); }
}

void Metals::prepare(double sr)
{
    kCh = decayK(sr, metals::tauCh); kOh = decayK(sr, metals::tauOh); kCs = decayK(sr, metals::tauCs);
    kL1 = decayK(sr, metals::tauL1); kChoke = decayK(sr, metals::chokeMs);
    atkCh.set(sr, tauToHz(metals::atkChMs));
    atkOh.set(sr, tauToHz(metals::atkOhMs));
    atkCs.set(sr, tauToHz(metals::atkCyMs));
    l2.set(sr, tauToHz(metals::tauL2));
    hp.set(sr, hzToTauMs(metals::hpHz));
    hpL.set(sr, hzToTauMs(metals::hpLHz));
    vcaNorm = std::tanh(metals::vcaG * (1.0f - metals::gate));
    thLp.set(sr, metals::thumpLpHz);
    thCap.set(sr, metals::thumpCapMs);
    pulseLen = pulseSamples(sr);

    // Calibrate: a lone closed hat peaks at kLevel.
    outGain = 1.0f;
    Sources src;
    src.prepare(sr);
    reset();
    trigger(true, false, false);
    float peak = 1e-9f;
    for (int i = 0, n = (int)(0.4 * sr); i < n; ++i) peak = std::max(peak, std::fabs(next(src.next())));
    outGain = kLevel / peak;
    reset();
}

void Metals::trigger(bool c, bool o, bool y)
{
    if (c || o || y) pulseLeft = pulseLen;
    if (c) ch = 1.0f;
    if (o) oh = metals::pkOh;
    if (y) { cs = metals::pkCs; l1 = 1.0f; }
}

float Metals::vca(float a) const
{
    return std::tanh(metals::vcaG * std::max(0.0f, a - metals::gate)) / vcaNorm;
}

float Metals::next(const SourceFrame& f)
{
    const float p = pulseLeft > 0 ? (--pulseLeft, 1.0f) : 0.0f;
    const float th = thCap.process(thLp.process(edge.process(p, metals::rise)));
    const float a = atkCh.process(ch) + atkOh.process(oh) + atkCs.process(cs) + metals::wL * l1;
    const bool choking = ch > metals::chokeThr;
    ch *= kCh; oh *= choking ? kOh * kChoke : kOh; cs *= kCs;
    const float v2 = l2.process(l1);
    l1 *= kL1;
    const float lg = std::max(0.0f, v2 - metals::gateL) / (1.0f - metals::gateL);
    return outGain * (hp.process(f.hat * vca(a)) + metals::mixL * hpL.process(f.cym * lg) + metals::thumpMix * th);
}

void Metals::reset()
{
    ch = oh = cs = l1 = 0; pulseLeft = 0; edge.reset();
    atkCh.reset(); atkOh.reset(); atkCs.reset(); l2.reset(); hp.reset(); hpL.reset(); thLp.reset(); thCap.reset();
}

// Clap --------------------------------------------------------------------------------------------
void Clap::prepare(double sr)
{
    pulseLen = pulseSamples(sr);
    level = kLevel; drive = clap::drive; thumpMix = 0.0f; coreSign = 1.0f;
    bp.bandpass(sr, clap::bpHz, clap::bpQ);
    attack.set(sr, tauToHz(clap::attackMs));
    kB = decayK(sr, clap::burstMs); kT = decayK(sr, clap::tailMs);
    s2 = (int)std::lround(clap::t2Ms * 0.001 * sr);
    s3 = (int)std::lround(clap::t3Ms * 0.001 * sr);
    calibrate(*this, sr);
}

VoiceBase::Parts Clap::parts(const SourceFrame& f)
{
    if (t >= 0) {
        if (t == 0) burst = clap::firstLevel;            // CPI
        if (t == s2 || t == s3) burst = 1.0f;
        if (t == s3) tail = clap::tailLevel;              // CPII
        t = t >= s3 ? -1 : t + 1;
    }
    const float e = attack.process(burst + tail);
    burst *= kB; tail *= kT;
    const float vca = std::tanh(clap::vcaG * e) / std::tanh(clap::vcaG);
    return { 0.0f, bp.process(f.noise * vca), 0.0f, 0.0f, 0.0f };
}

void Clap::reset() { t = -1; burst = tail = 0; bp.reset(); attack.reset(); }

} // namespace defbox
