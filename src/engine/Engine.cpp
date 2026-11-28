#include "Engine.h"
#include <algorithm>

namespace defbox {

void Engine::prepare(double sr)
{
    src.prepare(sr);
    kick.prepare(sr); snare.prepare(sr); metals.prepare(sr); clap.prepare(sr);
    out.prepare(sr);
    queued = 0;
}

bool Engine::trigger(uint8_t mask, int offset)
{
    if (queued >= kQueue) return false;
    queue[queued++] = { std::max(0, offset), mask };
    return true;
}

void Engine::setControls(float balance, float accent, float volume) { out.setControls(balance, accent, volume); }

void Engine::process(float* main, float* const* own, int n)
{
    for (int i = 0; i < n; ++i) {
        for (int q = 0; q < queued; ++q) {
            const auto& p = queue[q];
            if (std::min(p.offset, n - 1) != i) continue;
            if (p.mask & HBD) kick.trigger();
            if (p.mask & HSD) snare.trigger();
            if (p.mask & (HCH | HOH | HCY)) metals.trigger(p.mask & HCH, p.mask & HOH, p.mask & HCY);
            if (p.mask & HCP) clap.trigger();
            if (p.mask & HAC) out.accentHit();
        }
        const SourceFrame f = src.next();
        const float bd = kick.next(f), sd = snare.next(f), m = metals.next(f), cp = clap.next(f);
        float g = 0;
        main[i] = out.process(bd + sd, m, cp, &g);
        if (own) {
            if (own[OBD]) own[OBD][i] = bd * g;
            if (own[OSD]) own[OSD][i] = sd * g;
            if (own[OCP]) own[OCP][i] = cp * g;
            if (own[OMetals]) own[OMetals][i] = m * g;
        }
    }
    queued = 0;
}

} // namespace defbox
