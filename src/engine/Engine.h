#pragma once
#include "Blocks.h"
#include "Output.h"
#include "Resampler.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <semaphore>
#include <thread>
#include <string>
#include <vector>

namespace defbox {

// Trigger lines, as the CPU fires them on a step. HAC fires the accent envelope only.
enum Hit : uint8_t { HBD = 1, HSD = 2, HCH = 4, HOH = 8, HCY = 16, HCP = 32, HAC = 64 };
// Separate outputs. CH, OH and CY share one (they share VCA Q7).
enum Out { OBD, OSD, OCP, OMetals };

// Part overrides and timings, for the tuner and tests. prepare() copies it.
struct Tuning {
    enum Block { Sources, Bd, SdCp, Metals, kBlocks };
    std::vector<PartOverride> parts[kBlocks];  // per netlist: sources, bd, sdcp (snare and clap), metals
    // CPU trigger pulse, 0.5-10 ms: 1.33 ms, from the kick recording (its pulse-end edge sits 1.33 ms after onset;
    // the drawing says 1 ms). The clap's train has its own width (ClapTiming).
    double pulseMs = 1.33;
    ClapTiming clap;
    bool reference = false;                    // true: every CPU optimisation off (null tests)
    double simRate = kSimRate;                 // every block's simulation rate, Hz (96-192 kHz: above the noise register's 80 kHz clock)
};

// The voicing board, simulated: the cymbal source and the voice blocks at Tuning::simRate, each output resampled to
// the host rate, then the output stage. No JUCE; no allocation in process().
class Engine {
public:
    // Loads every netlist (allocates). false, with "<circuit>: line N: ..." in *err, if one fails; the engine then
    // plays silence until a prepare() succeeds.
    bool prepare(double sr, const Tuning& t = {}, std::string* err = nullptr);
    bool trigger(uint8_t mask, int offset);    // for the next process(); false when the queue is full
    void setControls(float balance, float accent, float volume);
    // own: 4 separate outputs (Out order); own or any own[i] may be nullptr. A voice with its own output leaves main.
    // Separate outputs carry accent and volume, not balance.
    void process(float* main, float* const* own, int n);
    int latencySamples() const { return rsBd.latencyHost(); } // resampler delay, host samples

    static constexpr int kQueue = 512;          // steps, key hits and MIDI hits in one block
    // Bus volts to the output stage's units. The drum and metals buses reach the wiper (where the clap joins)
    // through VR2's halves: about 0.4 at balance centre (10k into about 6.8k). kVoltsToFloat: the loudest single
    // voice peaks near 0.5 in main at volume 1, balance centre.
    static constexpr double kPotToWiper = 0.4, kVoltsToFloat = 1.0;

    static constexpr int kChunk = 512;         // host samples the paths render at a time

    // The snare path runs on a worker thread (on by default); off runs everything on the calling thread. Either
    // way the output is identical.
    void setParallel(bool on) { parallel = on; }
    // The worker is in use: parallel, the thread exists, and it hasn't run late kMaxOverruns times (a chunk that took
    // longer than this thread's work plus the worker's own render time, plus a margin; each kForgive good chunks in
    // a row forgive one). A late worker sends the engine back to one core until the next prepare(). Chunks where
    // only one half has work aren't handed over at all.
    bool parallelActive() const { return parallel && lane && !degraded; }
    void setWorkerStalled(bool s) { if (lane) lane->stalled = s; } // tests: the worker never takes a job
    void setWorkerDelayMs(int ms) { if (lane) lane->delayMs = ms; } // tests: the worker sleeps after taking a job
    long long jobsPosted() const { return nPosted; } // tests: chunks handed to the worker
    static constexpr int kMaxOverruns = 3, kForgive = 64;

private:
    struct Pending { int offset; uint8_t mask; };
    // The snare/clap circuit with its own copy of the noise clock (its only input), its triggers and its two
    // resamplers: renders a chunk on its own, so it can run on another thread.
    struct SnarePath {
        NoiseClock noise;
        double inc = 0;                        // noise clock increment per simulation sample
        VoiceBlock sdcp;
        Resampler rsSd, rsCp;
        int lSD = -1;
        ClapTiming clap;
        std::array<float, kChunk> sd {}, cp {};
        // Host samples c0 .. c0 + len - 1 of a block of nBlock samples; triggers fire where their offset (clamped to
        // the block) falls, in queue order.
        void render(const Pending* q, int nq, int c0, int len, int nBlock);
    };
    void renderMain(int c0, int len, int nBlock); // BD and the metals with their sources, into bdv and met
    // A worker thread for the snare path (heap-held, so the engine can move). Job states: 0 idle, 1 posted, 2 taken
    // (by the worker or, when it is late, by the audio thread), 3 done. The worker sleeps on the semaphore.
    struct Lane {
        explicit Lane(SnarePath* p);
        ~Lane();                               // stops and joins the worker
        void run();
        SnarePath* path;
        const Pending* q = nullptr;
        int nq = 0, c0 = 0, len = 0, nBlock = 0;
        std::atomic<int> state { 0 };
        std::atomic<bool> stop { false }, stalled { false };
        std::atomic<int> delayMs { 0 };
        double workSec = 0;                    // the worker's render time for the last job (read after done)
        unsigned csr = 0;                      // the audio thread's floating-point control state (x86 MXCSR)
        // The audio thread's scheduling (POSIX), copied to the worker once known.
        std::atomic<bool> schedKnown { false };
        int schedPolicy = 0, schedPriority = 0;
        std::counting_semaphore<1 << 30> go { 0 }; // counting: a wake-up left by a stolen job is harmless
        std::thread th;                        // last: starts once everything above exists
    };
    bool parallel = true, degraded = false;
    int overruns = 0, goodRun = 0;
    long long nPosted = 0;
    double hostSr = 48000.0;
    bool schedSent = false;
    std::unique_ptr<SnarePath> snare;
    std::array<float, kChunk> bdv {}, met {};
    std::unique_ptr<Lane> lane;                // after snare: destroyed (joined) before it
    std::array<Pending, kQueue> queue {};
    int queued = 0;
    bool ready = false;                        // the last prepare() succeeded
    std::array<int, kQueue> accentIn {};       // host samples until a queued accent starts (resampler latency)
    int accents = 0;
    SourcesBlock src;
    VoiceBlock bd, metals;
    int lBD = -1, lCH = -1, lOH = -1, lCY = -1;
    Resampler rsBd, rsMet;
    OutputStage out;
};

} // namespace defbox
