#include "Engine.h"
#include <algorithm>

namespace defbox {

bool Engine::prepare(double sr, const Tuning& t, std::string* err)
{
    ready = false;
    const double simSr = std::clamp(t.simRate, 96000.0, 192000.0);
    if (!src.prepare(t.parts[Tuning::Sources], err, simSr)) return false;
    if (!bd.prepare("bd", t.parts[Tuning::Bd], err, simSr)) return false;
    if (!sdcp.prepare("sdcp", t.parts[Tuning::SdCp], err, simSr)) return false;
    if (!metals.prepare("metals", t.parts[Tuning::Metals], err, simSr)) return false;
    for (VoiceBlock* v : { &bd, &sdcp, &metals }) { v->setPulseMs(t.pulseMs); v->setReference(t.reference); }
    src.setReference(t.reference);
    lBD = bd.line("BD");
    lSD = sdcp.line("SD");
    lCH = metals.line("CH");
    lOH = metals.line("OH");
    lCY = metals.line("CY");
    clap = t.clap;
    for (auto& r : rs) r.prepare(sr, simSr);
    out.prepare(sr);
    queued = accents = 0;
    ready = true;
    return true;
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
    if (!ready) {                              // never prepared, or the last prepare() failed: silence
        std::fill(main, main + n, 0.0f);
        if (own) for (int k = 0; k < 4; ++k) if (own[k]) std::fill(own[k], own[k] + n, 0.0f);
        queued = 0;
        return;
    }
    for (int i = 0; i < n; ++i) {
        for (int q = 0; q < queued; ++q) {
            const auto& p = queue[q];
            if (std::min(p.offset, n - 1) != i) continue;
            if (p.mask & HBD) bd.fire(lBD);
            if (p.mask & HSD) sdcp.fire(lSD);
            if (p.mask & HCH) metals.fire(lCH);
            if (p.mask & HOH) metals.fire(lOH);
            if (p.mask & HCY) metals.fire(lCY);
            if (p.mask & HCP) fireClap(sdcp, clap);
            if ((p.mask & HAC) && accents < kQueue) accentIn[accents++] = latencySamples();
        }
        // The accent envelope starts when its step reaches the output, after the resampler's delay.
        for (int a = 0; a < accents;) {
            if (accentIn[a]-- <= 0) { out.accentHit(); accentIn[a] = accentIn[--accents]; }
            else ++a;
        }
        for (int k = rs[0].need(); k > 0; --k) {
            src.setPaused(metals.sleeping());
            src.step();
            const double vBd = bd.step(src), vSd = sdcp.step(src), vCp = sdcp.out2(), vM = metals.step(src);
            rs[OBD].push((float)(kVoltsToFloat * kPotToWiper * vBd));
            rs[OSD].push((float)(kVoltsToFloat * kPotToWiper * vSd));
            rs[OCP].push((float)(kVoltsToFloat * vCp));
            rs[OMetals].push((float)(kVoltsToFloat * kPotToWiper * vM));
        }
        float v[4];
        for (int k = 0; k < 4; ++k) v[k] = rs[k].pop();
        float g = 0;
        float m[4];                            // what reaches main: voices without their own output
        for (int k = 0; k < 4; ++k) m[k] = own && own[k] ? 0.0f : v[k];
        main[i] = out.process(m[OBD] + m[OSD], m[OMetals], m[OCP], &g);
        if (own)
            for (int k = 0; k < 4; ++k) if (own[k]) own[k][i] = v[k] * g;
    }
    queued = 0;
}

} // namespace defbox
