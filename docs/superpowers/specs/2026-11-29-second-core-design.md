# Def Box 110: the snare circuit on a second core (short design)

Date: 2026-11-29. Status: approved by the user 2026-11-29 ("starting with two cores that is. if the other sound modules need it,
let's apply the method to them as well. otherwise approved.").

## Intent

In FL Studio the plugin crackles once CPU use passes about 80%, which the snare plus the hi-hats reach together (user:
"each voice adds about 20% of CPU usage"). Measured per circuit kept busy: snare/clap about 40% of a core, any metal
about 36% (metals + their oscillators), BD about 2%. The user chose to move the snare/clap circuit to a second core,
"starting with two" (the audio thread plus one worker; the design leaves room for more later).

## Goals

- The snare/clap circuit (`sdcp`) runs on a worker thread, in parallel with the rest of the engine on the audio
  thread. Worst case per core drops from about 80% to about 40% for snare plus hats.
- **Output bit-identical** to today's single-thread render, at every block size.
- **Never worse than today:** if the worker hasn't started a block's snare work by the time the audio thread has
  finished its own, the audio thread does it itself (so a starved or missing worker costs only the speed-up).
- No allocation or locks on the audio thread; no busy worker when nothing plays.

## Other circuits (user: "if the other sound modules need it, let's apply the method to them as well")

The engine is split into three independent **paths**, each rendering a block into host-rate arrays: the snare/clap
path (`sdcp` and its own noise clock), the metals path (sources + metals, which listen to each other), and the BD
path. Any path can be handed to a worker with the same job handoff. Starting with two cores, the snare path goes to
the worker. **The metals path gets a second worker only if measurement shows the audio thread is then the
bottleneck** (block wall time with it on a worker at least 10% shorter in the busy case). BD (about 2% of a core)
stays on the audio thread.

## Non-goals
- Any change to the voices, the solver or the sound.

## Why it can run on its own

`sdcp.cir`'s only external input is the noise register (`NOISE N`): no VHAT/VCYM. The register is digital and keeps
clocking whether or not the oscillators are paused, its edges depend only on a phase accumulator (80 kHz at the
simulation rate), so a second copy, started together with the first, gives exactly the same edges. Its triggers
(SD, the clap's CPI/CPII train) are known at the start of each block from the engine's trigger queue.

## Design

- **`NoiseClock`** (Blocks.h): the register plus its phase accumulator, producing one `NoiseEdge` per simulation
  sample. `SourcesBlock` uses it (no behaviour change); the snare path owns a second one, reset together.
- **`VoiceBlock::step(const NoiseEdge&, double hat, double cym)`**: the existing `step(src)` calls it, so the snare
  block can be stepped without a `SourcesBlock`.
- **`Engine::process` in two phases per host block:**
  1. The snare/clap path (its noise clock, `sdcp`, its two resamplers, its triggers at their host offsets) renders
     the block into two per-sample arrays (SD and CP at the host rate) — on the worker. At the same time the audio
     thread renders sources, metals and BD the same way into their arrays.
  2. The audio thread then runs the output stage per sample (accents, balance, volume, separate outputs), exactly as
     today.
  The work per path and the order of operations inside each path are unchanged, so the samples are too.
- **Handoff:** one worker thread per engine, started in `prepare()`, stopped in the destructor. Per block the audio
  thread posts the job (an atomic state: idle → posted → taken → done) and wakes the worker (a C++20 binary
  semaphore); after its own phase-1 work it either takes the job itself (compare-and-swap posted → taken) or spins
  until the worker's done. The worker sleeps on the semaphore when idle, so it costs nothing in silence.
- **Worker priority (designer's call):** raised (Windows `THREAD_PRIORITY_TIME_CRITICAL`; Linux tries `SCHED_FIFO`
  and keeps the default if not allowed).
- **`Engine::setParallel(bool)`** (default on): off runs both paths on the audio thread — for tests and as a switch
  if a host ever misbehaves.
- Arrays sized for the largest block the host announces (`prepare`); a larger block is split internally.

## Tests

- Parallel vs single-thread render of every voice, busy pattern, block sizes 1, 64, 512, 1023: identical samples,
  main and every separate output.
- A worker that never starts (test hook): the audio thread steals every job; output identical.
- No allocation in `process()` with the worker on (the existing allocation counter).
- CPU: the busy engine case and `processor_smoke`'s three cases measured with the worker; guards raised to what's
  achieved with margin.
- The whole suite, on Windows and Linux.

## Done

Identical output; busy case and preset C1 measured faster than today; user tries it in FL Studio.

## Results (2026-11-29)

- Output bit-identical: a golden hash of the busy render (main plus BD and CP on their own outputs), captured before
  the split, matches with the worker on, off and stalled, at block sizes 1, 64, 512, 1023 and 2048; 20 consecutive
  runs of the worker tests pass with no hang.
- Speed (Windows, 48 kHz, 512-sample blocks): busy engine case 1.14x -> **2.2x**; processor: every voice every 250 ms
  1.2x -> **2.26x**, preset C1 1.62x -> **2.58x**, single hits 8.3x -> 11.2x; idle tail 474x (the worker sleeps).
- Metals on a third core: not needed. The two paths are balanced (one core 5.27 s, two cores 2.72 s for the busy
  6 s), so the snare path's half stays the wall time.
- Calls made: a counting semaphore (a wake-up left by a job the audio thread takes back must not overflow a binary
  one); the snare path renders in chunks of 512 host samples; guards at about 70-75% of the measured numbers.
- After the review: the worker joins the hosts' MMCSS "Pro Audio" band on Windows (a plain high priority if refused)
  and takes the audio thread's own scheduling on Linux; it copies the audio thread's floating-point control state
  (flush-to-zero) with each job; if waiting for it overruns a quarter of the chunk's duration three times, the engine
  goes back to one core until the next prepare() (never worse than one core); a failed thread start leaves the
  engine on one core. The golden hash is pinned per platform (MSVC x64, GCC x64 Linux), and every exactness test
  also compares against a single-thread render of the same run. Windows and Linux: ALL PASS (173 tests).
- After the user's report ("the CPU usage seems worse than before", FL Studio, 512-sample buffer): the late-worker
  rule fired whenever only the snare played (the audio thread then waits the snare's whole render, 3.9 ms against a
  2.7 ms budget), so after three such blocks the engine stayed on one core for the session, still paying the
  handoff. Fixed: a chunk is handed over only when both halves have work; a wait counts against the worker only
  when the chunk took longer than one thread would have (this thread's work plus the worker's measured render time,
  plus max(0.1 ms, 5% of the chunk)), and 64 good chunks in a row forgive one. Measured (Windows, share of one
  core on the audio thread): snare alone 2 s then busy 71.9% (one core) -> 45.4%; with uneven 32-512 blocks 71.2%
  -> 44.4%; busy at 64 samples 89.8% -> 48.1%; snare alone 38.0% -> 37.9%. Windows and Linux: ALL PASS (175 tests).

