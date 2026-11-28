#include "Blocks.h"
#include "Circuits.h"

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

} // namespace defbox
