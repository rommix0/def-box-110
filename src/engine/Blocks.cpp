#include "Blocks.h"
#include "Circuits.h"
#include <algorithm>
#include <cmath>

namespace defbox {

bool SourcesBlock::prepare(const std::vector<PartOverride>& ov, std::string* err)
{
    std::string e;
    if (!c.load(circuitText("sources"), kSimRate, ov, &e)) { if (err) *err = "sources: " + e; return false; }
    nHat = c.node("hat");
    nCym = c.node("cym");
    noiseSrc = c.source("N");
    if (nHat < 0 || nCym < 0 || noiseSrc < 0) { if (err) *err = "sources: needs nodes hat, cym and NOISE N"; return false; }
    reset();
    return true;
}

void SourcesBlock::reset()
{
    reg = {};
    phase = 0;
    nClocks = 0;
    lastEdge = {};
    level = (reg.state >> 17) ? kRail : 0.0;
    c.setSource(noiseSrc, level);
    c.reset();
}

void SourcesBlock::step()
{
    constexpr double inc = kClockHz / kSimRate;
    lastEdge = {};
    phase += inc;
    if (phase >= 1.0) {
        phase -= 1.0;
        level = reg.clock() ? kRail : 0.0;
        ++nClocks;
        lastEdge = { true, level, phase / inc };   // the clock came phase / inc samples before this sample
        c.setSource(noiseSrc, level, lastEdge.frac);
    }
    c.step();
}

bool VoiceBlock::prepare(std::string_view circuit, const std::vector<PartOverride>& ov, std::string* err)
{
    const std::string_view text = circuitText(circuit);
    std::string e;
    if (text.empty()) { if (err) *err = std::string(circuit) + ": no such circuit"; return false; }
    if (!c.load(text, kSimRate, ov, &e)) { if (err) *err = std::string(circuit) + ": " + e; return false; }
    nOut = c.node("out");
    if (nOut < 0) { if (err) *err = std::string(circuit) + ": needs an \"out\" node"; return false; }
    sHat = c.source("VHAT");
    sCym = c.source("VCYM");
    sNoise = c.source("N");
    const double rs = c.value("RSENSE");
    if (!(rs > 0)) { if (err) *err = std::string(circuit) + ": needs RSENSE from out to ground"; return false; }
    gSense = 1.0 / rs;
    nOut2 = c.node("out2");
    gSense2 = 0;
    if (nOut2 >= 0) {
        const double rs2 = c.value("RSENSE2");
        if (!(rs2 > 0)) { if (err) *err = std::string(circuit) + ": out2 needs RSENSE2 to ground"; return false; }
        gSense2 = 1.0 / rs2;
    }
    idle.resize(c.sourceCount());
    for (int i = 0; i < c.sourceCount(); ++i) idle[i] = c.sourceValue(i);
    active.assign(c.sourceCount(), 0);
    want.assign(c.sourceCount(), 0);
    reset();
    return true;
}

void VoiceBlock::reset()
{
    for (int i = 0; i < c.sourceCount(); ++i) { active[i] = 0; c.setSource(i, idle[i]); }
    if (sNoise >= 0) c.setSource(sNoise, SourcesBlock::kRail);   // the register's seed has Q18 high
    nPend = 0;
    t = 0;
    i2 = 0;
    asleep = false;
    quiet = 0;
    lastNoise = SourcesBlock::kRail;
    c.reset();
}

int VoiceBlock::line(std::string_view name) const { return c.source(name); }

void VoiceBlock::wake()
{
    // Back to the DC operating point with the inputs as they are now.
    for (int i = 0; i < c.sourceCount(); ++i) { active[i] = 0; c.setSource(i, idle[i]); }
    if (sHat >= 0) c.setSource(sHat, lastHat);
    if (sCym >= 0) c.setSource(sCym, lastCym);
    if (sNoise >= 0) c.setSource(sNoise, lastNoise);
    c.reset();
    asleep = false;
    quiet = 0;
}

void VoiceBlock::fire(int ln, double delayMs)
{
    if (ln < 0) return;
    if (asleep) wake();
    if (nPend == kPending) { std::copy(pend + 1, pend + kPending, pend); --nPend; }
    const long long start = t + std::llround(delayMs * 0.001 * kSimRate);
    pend[nPend++] = { ln, start, start + std::max(1LL, std::llround(pulseMs * 0.001 * kSimRate)) };
}

void VoiceBlock::cancel(int ln)
{
    int keep = 0;
    for (int i = 0; i < nPend; ++i) if (pend[i].line != ln || pend[i].start <= t) pend[keep++] = pend[i];
    nPend = keep;
}

void fireClap(VoiceBlock& v, const ClapTiming& t)
{
    const int cpi = v.line("CPI"), cpii = v.line("CPII");
    v.cancel(cpi);
    v.cancel(cpii);
    for (double ms : t.cpiMs) v.fire(cpi, ms);
    v.fire(cpii, t.cpiiMs);
}

void VoiceBlock::setPulseMs(double ms) { pulseMs = std::clamp(ms, 0.5, 10.0); }

double VoiceBlock::step(const SourcesBlock& src)
{
    lastHat = src.hat();
    lastCym = src.cym();
    if (const NoiseEdge e = src.edge(); e.fired) lastNoise = e.volts;
    if (asleep) { ++t; i2 = 0; return 0.0; }
    // Lines: low while any pending pulse covers this sample.
    std::fill(want.begin(), want.end(), 0);
    for (int i = 0; i < nPend; ++i) if (pend[i].start <= t && t < pend[i].end) want[pend[i].line] = 1;
    for (size_t i = 0; i < want.size(); ++i)
        if (want[i] != active[i]) { c.setSource((int)i, want[i] ? 0.0 : idle[i]); active[i] = want[i]; }
    int keep = 0;
    for (int i = 0; i < nPend; ++i) if (pend[i].end > t + 1) pend[keep++] = pend[i];
    nPend = keep;
    if (sHat >= 0) c.setSource(sHat, src.hat());
    if (sCym >= 0) c.setSource(sCym, src.cym());
    if (sNoise >= 0) { const NoiseEdge e = src.edge(); if (e.fired) c.setSource(sNoise, e.volts, e.frac); }
    c.step();
    ++t;
    i2 = nOut2 >= 0 ? c.v(nOut2) * gSense2 : 0.0;
    const double i1 = c.v(nOut) * gSense;
    if (!reference) {
        quiet = (nPend == 0 && std::fabs(i1) < kQuietAmps && std::fabs(i2) < kQuietAmps) ? quiet + 1 : 0;
        if (quiet > (long long)(kQuietMs * 0.001 * kSimRate)) asleep = true;
    }
    return i1;
}

} // namespace defbox
