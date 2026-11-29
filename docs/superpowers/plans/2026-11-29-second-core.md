# Snare Circuit on a Second Core Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Run the snare/clap circuit on a worker thread in parallel with the rest of the engine, with output bit-identical to today's single-thread render.

**Architecture:** `Engine::process` becomes three independent paths (snare/clap, metals+sources, BD) that each render a chunk of up to 512 host samples into host-rate arrays, then the output stage mixes them per sample as today. The snare path owns its own copy of the noise register's clock. A worker thread (one per engine, held on the heap so `Engine` stays movable) renders the snare path; the audio thread steals the job if the worker hasn't started it in time.

**Tech Stack:** C++20 (`std::thread`, `std::binary_semaphore`, `std::atomic`), MSVC and GCC; the existing test harness.

**Spec:** `docs/superpowers/specs/2026-11-29-second-core-design.md` (approved 2026-11-29).

## Global Constraints

- Output bit-identical to the single-thread render at every block size (main and every separate output).
- No allocation or locks on the audio thread; the worker sleeps on a semaphore when idle.
- Never worse than today: the audio thread takes a posted job itself when the worker hasn't taken it.
- Two cores first (audio thread + one worker for the snare path); the metals path gets a worker only if it shortens the busy block's wall time by at least 10%.
- CPU tests run with nothing else building; delete old exes before claiming a pass; preserve line endings.

## Review Focus

1. Blocks larger than 512 samples, and blocks of 1 sample: chunking keeps trigger offsets (clamped to the whole block's last sample) and accent timing exact (Task 2 `test_paths_match_golden` at 1, 64, 512, 1023, 2048).
2. The worker never runs (thread starved or not created): every job is stolen, output identical, no deadlock (Task 3 `test_parallel_worker_stalled`).
3. `prepare()` called again (sample-rate change) while the worker exists, and engine destruction while idle: no race, no leak (Task 3 `test_parallel_reprepare_and_destroy`).
4. A moved `Engine` (tests return engines by value): the worker refers only to heap state (Task 3 `test_parallel_engine_moved`).
5. Silence: the worker isn't spinning when nothing plays (Task 3: the worker blocks on the semaphore; checked by reading the code in review, and the idle-tail CPU test stays green).

---

### Task 1: Golden render, noise clock and a source-free step

**Files:** `src/engine/Blocks.h/.cpp`, `tests/engine_tests.cpp`

**Interfaces:**
- Produces: `struct NoiseClock { NoiseRegister reg; double phase = 0, level; NoiseEdge step(double inc); void reset(); }` used by `SourcesBlock::step()` (no behaviour change); `double VoiceBlock::step(const NoiseEdge& e, double hat, double cym)` — today's body; `step(const SourcesBlock& src)` calls it with `src.edge(), src.hat(), src.cym()`.

- [ ] **Step 1:** Test `test_engine_golden_busy`: an engine at 48 kHz, every voice accented every 12000 samples, 2 s, blocks of 512, main and all four separate outputs: FNV-1a 64 of the float bytes equals a constant captured from the build before this plan (run once, paste the value, commit the test first). Also `test_engine_golden_blocks`: the same render at block sizes 1, 64, 1023, 2048 gives the same hash.
- [ ] **Step 2:** Run both — Expected: PASS (they pin today's output).
- [ ] **Step 3:** Refactor to `NoiseClock` and the new `step` overload.
- [ ] **Step 4:** Run the golden tests and the whole suite — Expected: ALL PASS (busy CPU aside, which must stay >= 1.0x).
- [ ] **Step 5:** Commit `refactor(blocks): noise clock; voice step without a sources block (golden render pinned)`.

### Task 2: Engine in three paths, single-threaded

**Files:** `src/engine/Engine.h/.cpp`

**Interfaces:**
- Produces (private): `struct SnarePath { NoiseClock noise; VoiceBlock sdcp; Resampler rsSd, rsCp; int lSD; ClapTiming clap; float sd[kChunk], cp[kChunk]; void render(const Pending* q, int nq, int c0, int len, int nBlock); }` held in `std::unique_ptr<SnarePath>`; the metals path (sources + metals + `rs[OMetals]`) and the BD path (`bd`, `rs[OBD]`) render into `float met[kChunk], bdv[kChunk]` on the audio thread; `kChunk = 512`. `render` fires its triggers at host sample `i` when `std::min(p.offset, nBlock - 1) == i` (queue order), steps `rsX.need()` simulation samples per host sample, then pops.
- Phase 2 per host sample: accents (enqueue at the trigger's clamped offset, count down, `accentHit`) and `out.process` exactly as today.

- [ ] **Step 1:** Run the golden tests — Expected: PASS before the change (they are the guard).
- [ ] **Step 2:** Implement the split and the chunk loop.
- [ ] **Step 3:** Run golden + whole suite — Expected: ALL PASS. Record `test_cpu_busy` (single-threaded, should be unchanged within noise).
- [ ] **Step 4:** Commit `refactor(engine): three paths rendering in chunks (output unchanged)`.

### Task 3: The worker

**Files:** `src/engine/Engine.h/.cpp` (or `src/engine/Worker.h/.cpp` if it grows), `tests/engine_tests.cpp`

**Interfaces:**
- Produces: `void Engine::setParallel(bool on)` (default true); test hook `void Engine::setWorkerStalled(bool)` (the worker never takes jobs); a `Lane` (heap) with `std::thread`, `std::binary_semaphore go{0}`, `std::atomic<int> state` (0 idle, 1 posted, 2 taken, 3 done), the job's arguments, `bool stop`. Audio thread: copy the chunk's snare triggers into the lane, `state = posted`, `go.release()`, render metals + BD, then `CAS(posted → taken)` and render the snare path itself on success, else spin (`_mm_pause` / `std::this_thread::yield` after a few thousand spins) until `state == done`. Worker: `go.acquire()`, `CAS(posted → taken)`, render, `state = done`. Priority raised once at thread start (Windows `SetThreadPriority(TIME_CRITICAL)`; Linux `pthread_setschedparam(SCHED_FIFO)` ignored on failure). Created in `prepare()` if absent; destructor sets `stop`, releases, joins.

- [ ] **Step 1: Write the failing tests:** `test_parallel_matches_golden` (parallel on: same hashes as Task 1 at every block size), `test_parallel_worker_stalled` (stalled: same hashes, finishes), `test_parallel_reprepare_and_destroy` (prepare at 48k, render, prepare at 96k, render, destroy; then a fresh engine at 96k renders identically to the re-prepared one), `test_parallel_engine_moved` (an engine returned by value renders the golden hash), `test_parallel_no_alloc` (the allocation counter is unchanged over 100 blocks after the first).
- [ ] **Step 2:** Run — Expected: build FAIL (no `setParallel`).
- [ ] **Step 3:** Implement the lane.
- [ ] **Step 4:** Run the new tests 20 times in a row (`for i in $(seq 20)`) — Expected: ALL PASS every time; then the whole suite.
- [ ] **Step 5:** Commit `perf(engine): the snare path on a worker thread (bit-identical, stolen when late)`.

### Task 4: Measure, metals lane if it pays, lock in

- [ ] **Step 1:** Measure `test_cpu_busy` and `processor_smoke`'s three cases with parallel on and off; record.
- [ ] **Step 2:** Try the metals path on a second lane (same mechanism); keep it only if the busy block's wall time drops by at least 10%; record either way.
- [ ] **Step 3:** Raise the CPU guards to the achieved numbers with margin; README "Known limits" and the spec's Results.
- [ ] **Step 4:** Clean rebuild, whole suite, smoke, dist, icon; Linux via `linux110.sh`.
- [ ] **Step 5:** Commit `perf: second core results; guards and docs`.
