#include "Engine.h"
#include <algorithm>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#endif
#if defined(_M_X64) || defined(__x86_64__)
#include <immintrin.h>
#endif

namespace defbox {

bool Engine::prepare(double sr, const Tuning& t, std::string* err)
{
    ready = false;
    const double simSr = std::clamp(t.simRate, 96000.0, 192000.0);
    if (!snare) snare = std::make_unique<SnarePath>();
    if (!src.prepare(t.parts[Tuning::Sources], err, simSr)) return false;
    if (!bd.prepare("bd", t.parts[Tuning::Bd], err, simSr)) return false;
    if (!snare->sdcp.prepare("sdcp", t.parts[Tuning::SdCp], err, simSr)) return false;
    if (!metals.prepare("metals", t.parts[Tuning::Metals], err, simSr)) return false;
    for (VoiceBlock* v : { &bd, &snare->sdcp, &metals }) { v->setPulseMs(t.pulseMs); v->setReference(t.reference); }
    src.setReference(t.reference);
    snare->noise.reset();                       // in step with the sources block's own clock (reset by its prepare)
    snare->inc = NoiseClock::kClockHz / simSr;
    lBD = bd.line("BD");
    snare->lSD = snare->sdcp.line("SD");
    lCH = metals.line("CH");
    lOH = metals.line("OH");
    lCY = metals.line("CY");
    snare->clap = t.clap;
    for (Resampler* r : { &rsBd, &rsMet, &snare->rsSd, &snare->rsCp }) r->prepare(sr, simSr);
    if (!lane) lane = std::make_unique<Lane>(snare.get()); // the worker; idle until the first block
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
    for (int c0 = 0; c0 < n; c0 += kChunk) {
        const int len = std::min(kChunk, n - c0);
        // Phase 1: the paths render the chunk at the host rate (each path's work and order as before the split), the
        // snare path on the worker while this thread renders the rest.
        const bool par = parallel && lane;
        if (par) {
            lane->q = queue.data();
            lane->nq = queued;
            lane->c0 = c0;
            lane->len = len;
            lane->nBlock = n;
            lane->state.store(1, std::memory_order_release);
            lane->go.release();
        } else {
            snare->render(queue.data(), queued, c0, len, n);
        }
        renderMain(c0, len, n);
        if (par) {
            int posted = 1;
            if (lane->state.compare_exchange_strong(posted, 2, std::memory_order_acq_rel)) {
                snare->render(queue.data(), queued, c0, len, n); // the worker hasn't started it: do it here
            } else {
                for (int spin = 0; lane->state.load(std::memory_order_acquire) != 3; ++spin) {
#if defined(_M_X64) || defined(__x86_64__)
                    if (spin < 20000) { _mm_pause(); continue; }
#endif
                    std::this_thread::yield();
                }
            }
            lane->state.store(0, std::memory_order_relaxed);
        }
        // Phase 2: accents and the output stage, per sample.
        for (int j = 0; j < len; ++j) {
            const int i = c0 + j;
            for (int q = 0; q < queued; ++q) {
                const auto& p = queue[q];
                if (std::min(p.offset, n - 1) == i && (p.mask & HAC) && accents < kQueue) accentIn[accents++] = latencySamples();
            }
            // The accent envelope starts when its step reaches the output, after the resampler's delay.
            for (int a = 0; a < accents;) {
                if (accentIn[a]-- <= 0) { out.accentHit(); accentIn[a] = accentIn[--accents]; }
                else ++a;
            }
            const float v[4] = { bdv[(size_t)j], snare->sd[(size_t)j], snare->cp[(size_t)j], met[(size_t)j] };
            float g = 0;
            float m[4];                        // what reaches main: voices without their own output
            for (int k = 0; k < 4; ++k) m[k] = own && own[k] ? 0.0f : v[k];
            main[i] = out.process(m[OBD] + m[OSD], m[OMetals], m[OCP], &g);
            if (own)
                for (int k = 0; k < 4; ++k) if (own[k]) own[k][i] = v[k] * g;
        }
    }
    queued = 0;
}

Engine::Lane::Lane(SnarePath* p) : path(p), th([this] { run(); }) {}

Engine::Lane::~Lane()
{
    stop.store(true, std::memory_order_release);
    go.release();
    th.join();
}

void Engine::Lane::run()
{
    // Audio work: ask for a high priority (ignored where the system doesn't allow it).
#if defined(_WIN32)
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
#else
    sched_param sp {};
    sp.sched_priority = sched_get_priority_min(SCHED_FIFO) + 10;
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
#endif
    for (;;) {
        go.acquire();
        if (stop.load(std::memory_order_acquire)) return;
        if (stalled.load(std::memory_order_relaxed)) continue;
        int posted = 1;
        if (!state.compare_exchange_strong(posted, 2, std::memory_order_acq_rel)) continue; // taken back already
        path->render(q, nq, c0, len, nBlock);
        state.store(3, std::memory_order_release);
    }
}

void Engine::SnarePath::render(const Pending* q, int nq, int c0, int len, int nBlock)
{
    for (int j = 0; j < len; ++j) {
        const int i = c0 + j;
        for (int k = 0; k < nq; ++k) {
            if (std::min(q[k].offset, nBlock - 1) != i) continue;
            if (q[k].mask & HSD) sdcp.fire(lSD);
            if (q[k].mask & HCP) fireClap(sdcp, clap);
        }
        for (int k = rsSd.need(); k > 0; --k) {
            const NoiseEdge e = noise.step(inc);
            const double vSd = sdcp.step(e, 0.0, 0.0), vCp = sdcp.out2(); // sdcp has no VHAT / VCYM inputs
            rsSd.push((float)(kVoltsToFloat * kPotToWiper * vSd));
            rsCp.push((float)(kVoltsToFloat * vCp));
        }
        sd[(size_t)j] = rsSd.pop();
        cp[(size_t)j] = rsCp.pop();
    }
}

void Engine::renderMain(int c0, int len, int nBlock)
{
    for (int j = 0; j < len; ++j) {
        const int i = c0 + j;
        for (int q = 0; q < queued; ++q) {
            const auto& p = queue[q];
            if (std::min(p.offset, nBlock - 1) != i) continue;
            if (p.mask & HBD) bd.fire(lBD);
            if (p.mask & HCH) metals.fire(lCH);
            if (p.mask & HOH) metals.fire(lOH);
            if (p.mask & HCY) metals.fire(lCY);
        }
        for (int k = rsBd.need(); k > 0; --k) {
            src.setPaused(metals.sleeping());
            src.step();
            const double vBd = bd.step(src), vM = metals.step(src);
            rsBd.push((float)(kVoltsToFloat * kPotToWiper * vBd));
            rsMet.push((float)(kVoltsToFloat * kPotToWiper * vM));
        }
        bdv[(size_t)j] = rsBd.pop();
        met[(size_t)j] = rsMet.pop();
    }
}

} // namespace defbox
