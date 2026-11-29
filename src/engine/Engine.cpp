#include "Engine.h"
#include <algorithm>
#include <chrono>
#include <system_error>
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <avrt.h>
#if defined(_MSC_VER)
#pragma comment(lib, "avrt.lib")
#endif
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
    if (!lane) {                               // the worker; idle until the first block
        try { lane = std::make_unique<Lane>(snare.get()); }
        catch (const std::system_error&) { lane.reset(); } // no thread to be had: everything on this thread
    }
    hostSr = sr;
    degraded = false;
    overruns = goodRun = 0;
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
        // Hand the snare path over only when both halves have work in this chunk: otherwise one thread would just
        // wait for the other.
        uint8_t hits = 0;
        for (int q = 0; q < queued; ++q) {
            const int at = std::min(queue[q].offset, n - 1);
            if (at >= c0 && at < c0 + len) hits |= queue[q].mask;
        }
        const bool snareWork = !snare->sdcp.sleeping() || (hits & (HSD | HCP));
        const bool mainWork = !bd.sleeping() || !metals.sleeping() || (hits & (HBD | HCH | HOH | HCY));
        const bool par = parallelActive() && snareWork && mainWork;
        const auto tPost = std::chrono::steady_clock::now();
        if (par) {
#if !defined(_WIN32)
            if (!schedSent) {                  // hand the worker this (audio) thread's scheduling, once
                sched_param sp {};
                int policy = 0;
                if (pthread_getschedparam(pthread_self(), &policy, &sp) == 0) {
                    lane->schedPolicy = policy;
                    lane->schedPriority = sp.sched_priority;
                    lane->schedKnown.store(true, std::memory_order_release);
                }
                schedSent = true;
            }
#endif
#if defined(_M_X64) || defined(__x86_64__)
            lane->csr = _mm_getcsr();          // flush-to-zero etc.: the worker computes as this thread does
#endif
            ++nPosted;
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
        const auto tMain = std::chrono::steady_clock::now();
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
                // Late: the chunk took longer than one thread would have (this thread's work plus the worker's own
                // render time), beyond a margin for the wake-up. A worker that keeps running late (starved by the
                // host's own threads) costs more than it gives: one core until the next prepare().
                const auto end = std::chrono::steady_clock::now();
                const double wall = std::chrono::duration<double>(end - tPost).count();
                const double mine = std::chrono::duration<double>(tMain - tPost).count();
                const double margin = std::max(1e-4, 0.05 * len / hostSr);
                if (wall > mine + lane->workSec + margin) {
                    goodRun = 0;
                    if (++overruns >= kMaxOverruns) degraded = true;
                } else if (overruns > 0 && ++goodRun >= kForgive) {
                    --overruns;
                    goodRun = 0;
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
    // The band audio hosts run their own threads in (MMCSS "Pro Audio"); a plain high priority if that's refused.
    DWORD task = 0;
    if (HANDLE h = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task)) AvSetMmThreadPriority(h, AVRT_PRIORITY_HIGH);
    else SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
#else
    bool schedSet = false;                      // the audio thread's own scheduling, once it is known
#endif
    for (;;) {
        go.acquire();
        if (stop.load(std::memory_order_acquire)) return;
        if (stalled.load(std::memory_order_relaxed)) continue;
        int posted = 1;
        if (!state.compare_exchange_strong(posted, 2, std::memory_order_acq_rel)) continue; // taken back already
#if !defined(_WIN32)
        if (!schedSet && schedKnown.load(std::memory_order_acquire)) {
            sched_param sp {};
            sp.sched_priority = schedPriority;
            pthread_setschedparam(pthread_self(), schedPolicy, &sp); // ignored where not allowed
            schedSet = true;
        }
#endif
#if defined(_M_X64) || defined(__x86_64__)
        if (_mm_getcsr() != csr) _mm_setcsr(csr);
#endif
        if (const int ms = delayMs.load(std::memory_order_relaxed)) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
        const auto t0 = std::chrono::steady_clock::now();
        path->render(q, nq, c0, len, nBlock);
        workSec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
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
