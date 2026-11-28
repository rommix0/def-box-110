# Def Box 110 Circuit-Simulated Voices Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the fitted voices with a simulation of the DR-110's voicing-board circuits (all six voices plus the cymbal source), keeping the engine interface and output stage, ready for the user's first A/B listening round.

**Architecture:**
- A small modified-nodal-analysis solver (`Circuit`) reads SPICE-like netlists and steps them at a fixed 192 kHz.
  - Trapezoidal capacitors, Ebers-Moll transistors, Shockley diodes, a one-pole op-amp, and Newton per sample.
  - Special elements: trigger lines, band-limited noise steps and 4069 gates.
- The board is cut into five blocks: Sources, Metals, BD, SD and CP. Each block is one netlist, compiled into the binary.
- One linear-phase resampler per output converts 192 kHz to the host rate. The behavioural `OutputStage` from piece 1 mixes the outputs unchanged.
- Python tunes part values within tolerance by driving a C++ command-line renderer.

**Tech Stack:** C++20, CMake 3.22+, MSVC (VS 2022), Python 3 with numpy and scipy (`python -P`).

**Spec:** `docs/superpowers/specs/2026-11-28-circuit-voices-design.md` (approved 2026-11-28). It builds on `docs/superpowers/specs/2026-11-28-voices-design.md`, whose "Source material" section is the reading of the schematic. Read both before any task. Part references (R, C, Q, D numbers) are the voicing board's, in `../DR-110/dr110b.gif`.

## Global Constraints

- Work on branch `circuit` in `defbox110/` (branched from `voices`). The user lands it by saying "Merge it": fast-forward into `main`, clean rebuild, all tests, delete the branch. Never merge without that.
- No JUCE. CMake builds `defbox_engine`, `engine_tests` and `voicesim` only.
- No "Boss", "Roland", "Dr. Rhythm" or "DR-110" in anything user-visible. Engine comments and netlists may cite part numbers.
- The netlists live in the repo (user's call). The manuals, schematic images and any crops or traces of them, the waveform page and the recordings stay outside it. Crops go to the session scratchpad, never into `defbox110/`.
- Tools read the recordings from `../DR-110/samples_ref` (override with `DEFBOX_REF`).
- Real-time safe: no allocation, locks or I/O in `Engine::process` or anything it calls. Parsing and allocation happen in `prepare`.
- Fixed internal rate `kSimRate = 192000.0`. The same sound at every host rate from 44.1 to 192 kHz.
- Noise register (kept from piece 1):
  - taps Q18 XOR Q13, seed `0x3FFFF`, clocked at 80 kHz;
  - first 64 bits `0xffff8003e01ff8f8`; cycle 32,767.
- Oscillator target periods: 0.8974, 1.2670, 3.3417 and 2.10 ms (oscillators 1-4), each within 0.5%.
- CPU trigger pulse: active-low, default 1 ms, tunable 0.5-10 ms, one width for all lines. Clap CPI pulses at 0 / 10.9 / 22.0 ms.
- Tuning moves only:
  - resistors ±5%, film caps ±5-10%, electrolytics ±20%;
  - βF 70-400 and Is;
  - values the schematic doesn't give, in a range written next to them.
  - Tuned lines keep the drawn value in a comment: `; drawn 0.047u, +3.6% (tolerance 5%)`.
- No fudge stages outside the circuit. A change beyond tolerance is a by-ear departure, written in the spec.
- The first listening round uses schematic values, except the oscillator periods, which are tuned first.
- CPU budget: all voices at once render ≥ 10x real time at 48 kHz (Release, this machine). Every optimisation's null test is ≥ 60 dB under each voice's peak.
- Separate outputs, in this order: `OBD, OSD, OCP, OMetals`.
- Build (from `defbox110/`; delete the old exes first so a failed build can't report a stale pass):
  ```
  cmake -S . -B build -G "Visual Studio 17 2022" -A x64
  rm -f build/Release/engine_tests.exe build/Release/voicesim.exe; cmake --build build --config Release --target engine_tests voicesim -- -m   # voicesim from Task 10 on
  build/Release/engine_tests.exe [name-filter]
  ```
- Python tools run as `python -P tools/<tool>.py`, never `-I`. Write long edit scripts to a file, not a bash heredoc.
- Commit after every task, with conventional messages (`feat(engine): ...`, `test: ...`, `tools: ...`).

## Review Focus

1. **Retrigger storm:** every line fired every 10 host samples for 1 s. Expect Newton to stay bounded: main finite and in [-1, 1], every block's node voltages within the rails ±1 V. Test in Task 9.
2. **A bad netlist line:** the embedded netlist that fails to parse. Expect `Engine::prepare` to return false with the circuit name and line number, never a silent engine. Tests in Tasks 1 and 9.
3. **Long run at 44.1 kHz:** the internal/host ratio isn't an integer. Expect no drift: after 1 hour of host samples, internal samples pushed = round(N × 192000 / 44100) ± 1. Test in Task 3.
4. **Denormals in decaying tails:** a decayed OH+CY tail must not slow the solver down. Expect the last 2 s of a 10 s tail to render as fast as the budget. Test in Task 11.
5. **A host rate outside 44.1-192 kHz** (22.05 or 384 kHz): expect `prepare` to succeed and the output to stay finite. Test in Task 3.

---

### Task 1: The circuit solver

**Files:**
- Create: `src/engine/Circuit.h`, `src/engine/Circuit.cpp`
- Modify: `tests/engine_tests.cpp` (new section "Circuit solver")

**Interfaces:**
- Produces (namespace `defbox`):
  ```cpp
  constexpr double kSimRate = 192000.0;
  struct PartOverride { std::string name; double value; };   // R ohms, C farads, Q: betaF, D: Is, INV: vth
  class Circuit {
  public:
      // Parses, applies overrides, builds the solver at sample rate sr. Allocates. On failure returns false and
      // sets *err to "line N: <reason>".
      bool load(std::string_view netlist, double sr = kSimRate, const std::vector<PartOverride>& ov = {}, std::string* err = nullptr);
      void reset();                         // DC operating point (caps open), then companion history from it
      void step();                          // one sample
      double v(int node) const;             // node 0 is ground
      int node(std::string_view name) const;     // -1 if absent
      int source(std::string_view name) const;   // V, TRIG or NOISE element; -1 if absent
      void setSource(int idx, double volts, double frac = 0.0); // frac: see Task 2
      double value(std::string_view part) const; // value after overrides; NaN if absent
      bool dcConverged() const;
      long long iterations() const;         // Newton iterations since load
      long long capHits() const;            // samples where Newton hit its iteration cap
  };
  ```
- **Netlist grammar** (one element per line; `*` starts a comment line, `;` starts an inline comment):
  - Values take the SPICE suffixes `f p n u m k meg`.
  - Node `0` is ground; other node names are free text.

  | Line | Meaning |
  |---|---|
  | `R<name> a b value` | resistor |
  | `C<name> a b value` | capacitor (trapezoidal) |
  | `D<name> anode cathode [model]` | diode, default model `D` |
  | `Q<name> c b e NPN\|PNP` | Ebers-Moll transistor |
  | `V<name> plus minus volts` | DC source (`setSource` may change it) |
  | `X<name> inp inn out OPAMP` | op-amp half |
  | `.model NAME key=value ...` | overrides model defaults |

- **Model defaults:**
  - `NPN`/`PNP`: `is=1e-14 bf=200 br=4`.
  - `D`: `is=2.5e-9 n=1.75`.
  - `OPAMP`: `a0=1e5 gbw=3e6 vlo=0.7 vhi=5.3` (output limits for a 6 V supply; a netlist whose rail differs sets them in its `.model` line).
  - Vt = 25.85 mV.

- [ ] **Step 1: Write the failing tests**
  ```cpp
  TEST(test_circuit_parse_error) {
      Circuit c; std::string err;
      CHECK(!c.load("R1 a 0 1k\nZ9 a b 3\n", kSimRate, {}, &err), "unknown element rejected");
      CHECK(err.find("line 2") != std::string::npos, "error names the line: " + err);
  }
  TEST(test_circuit_rc_step) {         // V 0 -> 1 V at t=0 into 1k / 1u: v(1 ms) = 1 - e^-1
      Circuit c; CHECK(c.load("V1 in 0 0\nR1 in out 1k\nC1 out 0 1u\n"), "load");
      c.reset(); c.setSource(c.source("V1"), 1.0);
      for (int i = 0; i < 192; ++i) c.step();
      CHECK_NEAR(c.v(c.node("out")), 1.0 - std::exp(-1.0), 0.001, "RC step at one tau");
  }
  TEST(test_circuit_diode_dc) {        // 5 V, 1k, diode to ground: compare with a bisection of Shockley
      Circuit c; c.load("V1 a 0 5\nR1 a k 1k\nD1 k 0\n"); c.reset();
      CHECK(c.dcConverged(), "DC converged");
      CHECK_NEAR(c.v(c.node("k")), shockleyVd(5.0, 1000.0, 2.5e-9, 1.75), 1e-4, "diode drop");
  }
  TEST(test_circuit_ce_amp) {          // Vcc 9, divider 47k/10k, Rc 4.7k, Re 1k, 10u in; gain ~ -Rc/Re
      // bias: Ic = (Vb - Vbe)/Re within 5%; 1 kHz, 1 mV in: |gain| within 5% of 4.7 * (re-corrected)
  }
  TEST(test_circuit_mfb_bandpass) {    // IC5a: R8 22k in, R12 560 to ground, R11 82k feedback, C4 = C5 = 3.3n
      // centre f0 = 1/(2 pi C) * sqrt((R8 + R12) / (R8 * R12 * R11)); measured peak within 1%, Q within 5%
  }
  TEST(test_circuit_newton_cap) {      // diode clipper, 6 V step through 1k into two anti-parallel diodes
      // 1000 steps after the step: capHits() == 0
  }
  ```
  - `shockleyVd(V, R, Is, n)` is a test helper: bisect `(V - Vd) / R = Is (e^(Vd / (n Vt)) - 1)`.
  - Write the CE and MFB bodies in full, with the closed forms in the comments as the expected values.
- [ ] **Step 2: Build.** Expected: a compile failure (no `Circuit.h`).
- [ ] **Step 3: Implement `Circuit`.**
  - Dense MNA: an unknown per node plus one per V source and op-amp output. Ground is eliminated.
  - Capacitors use the trapezoidal companion model.
  - Each op-amp half is a VCVS with one internal pole node: `a0` and the pole at `gbw/a0`, limited to `[vlo, vhi]` by a smooth tanh-like limiter.
  - Newton:
    - warm start from the last sample;
    - junction-voltage limiting (SPICE `pnjlim` style);
    - converged when |Δv| < 1e-6 V;
    - cap of 20 iterations per step (`capHits` counts samples that hit it).
  - `reset()` solves DC with capacitors open, by source stepping if plain Newton fails, and sets `dcConverged`.
  - Keep the matrix layout and solver private. Task 11 may replace them.
- [ ] **Step 4: Build and run** `engine_tests circuit`. Expected: `ALL PASS` for the six `test_circuit_*`.
- [ ] **Step 5: Commit** `feat(engine): MNA circuit solver (R, C, D, Q, V, op-amp)`.

### Task 2: Trigger lines, band-limited steps and the 4069 gate

**Files:**
- Modify: `src/engine/Circuit.h`, `src/engine/Circuit.cpp`, `tests/engine_tests.cpp`

**Interfaces:**
- Consumes: `Circuit` (Task 1).
- Produces three new netlist lines:

  | Line | Meaning |
  |---|---|
  | `TRIG <name> plus minus idleVolts` | CPU line: a V source at `idleVolts`. The block drives it with `setSource` (0 V while the pulse is active). Plain steps, no band-limiting. |
  | `NOISE <name> plus minus` | Register output: a V source whose steps are band-limited. `setSource(idx, volts, frac)` says the step happened `frac` (0-1) of a sample before the current sample time. |
  | `INV <name> in out vdd=<V> [vth=<V>] [rout=<ohms>]` | 4069 gate: output switches between vdd and 0 when v(in) crosses vth (default vdd/2). Output resistance rout, default 400 Ω. The input draws no current. |

- Band-limited steps (NOISE and INV):
  - A two-sample polyBLEP residual is added to the ideal step.
  - The source runs **one sample late**, so both sides of the residual are causal.
  - An INV finds its crossing time by linear interpolation of v(in) between the last two samples. Its edge then goes in as a band-limited step with that fraction.
  - The one-sample lateness is part of the model. It changes oscillator periods by about 1%, and Task 4's tuning absorbs that.

- [ ] **Step 1: Write the failing tests**
  ```cpp
  TEST(test_noise_step_fraction) {     // NOISE 0 -> 1 V into 1k / 10n; frac 0.5 shifts the half-crossing 0.5 sample earlier
      // render both (frac 0 and 0.5); interpolated half-value crossing times differ by 0.5 +- 0.05 samples
  }
  TEST(test_inv_astable_period) {      // two INV gates, R 100k, C 10n, no input clamps, vdd 6: period = 2 R C ln 3
      // measured period from 20 cycles of the output within 1.5% of 2.197 ms
  }
  TEST(test_trig_idle_and_pulse) {     // TRIG idle 6 V reads 6 V; setSource(idx, 0) reads 0 V on the next step
  }
  ```
- [ ] **Step 2: Build and run.** Expected: FAIL (parse error on `NOISE`/`INV`/`TRIG`).
- [ ] **Step 3: Implement the three elements in `Circuit`.**
- [ ] **Step 4: Build and run** `engine_tests circuit` plus the three tests. Expected: all pass.
- [ ] **Step 5: Commit** `feat(engine): trigger lines, band-limited steps and 4069 gates in the solver`.

### Task 3: Resampler

**Files:**
- Create: `src/engine/Resampler.h`, `src/engine/Resampler.cpp`
- Modify: `tests/engine_tests.cpp`

**Interfaces:**
- Consumes: `kSimRate` (Task 1).
- Produces:
  ```cpp
  class Resampler {   // kSimRate -> host rate, linear-phase low-pass, the same filter at every host rate
  public:
      void prepare(double hostSr);   // allocates; resets
      void reset();
      int need() const;              // 192 kHz samples to push before the next pop()
      void push(float x);
      float pop();                   // one host-rate sample
      int latencyHost() const;       // group delay in host samples, rounded
      double latencySeconds() const;
  };
  ```
- Filter:
  - A Kaiser-windowed sinc, passband to 20 kHz, stopband from 22.05 kHz, ≥ 80 dB down.
  - Polyphase with ≥ 256 phases, linearly interpolated.
  - Position kept as an integer count of internal samples plus a fraction derived from integer host and internal counters, so it never drifts.
- One filter for every host rate. That makes 192 kHz → 192 kHz a filtered pass-through, not a copy.

- [ ] **Step 1: Write the failing tests**
  ```cpp
  TEST(test_resampler_passband) {   // at 44.1, 48, 96, 192 kHz: 100 Hz - 18 kHz sines within +-0.1 dB
  }
  TEST(test_resampler_alias) {      // 30 kHz sine at 192 kHz -> 44.1 kHz host: everything <= -80 dB
  }
  TEST(test_resampler_latency) {    // impulse: output peak at latencySeconds() within one host sample
  }
  TEST(test_resampler_no_drift) {   // 1 hour of pops at 44.1 kHz: pushes == round(N * 192000 / 44100) +- 1
  }
  TEST(test_resampler_odd_rates) {  // 22050 and 384000: prepare works, a 1 kHz sine comes out finite at the right level +-0.5 dB
  }
  ```
- [ ] **Step 2: Build and run.** Expected: compile failure.
- [ ] **Step 3: Implement `Resampler`.**
- [ ] **Step 4: Run** `engine_tests resampler`. Expected: 5 pass.
- [ ] **Step 5: Commit** `feat(engine): fixed 192 kHz to host-rate resampler`.

### Task 4: Embedded netlists and the Sources block

**Files:**
- Create:
  - `cmake/embed_circuits.cmake`
  - `src/engine/Circuits.h`
  - `src/engine/circuits/sources.cir`
  - `src/engine/Blocks.h`, `src/engine/Blocks.cpp`
- Modify: `CMakeLists.txt`, `tests/engine_tests.cpp`

**Interfaces:**
- Consumes: `Circuit`, `PartOverride`, `kSimRate` (Tasks 1-2); `Resampler` (Task 3, for the alias test only).
- Produces:
  - `std::string_view circuitText(std::string_view name);` (in `Circuits.h`). `name` is the file stem (`"sources"`); returns `""` if the name is unknown.
    - Generated into `${CMAKE_BINARY_DIR}/gen/Circuits.cpp` by a custom command. The command DEPENDS on every `src/engine/circuits/*.cir`, so editing a netlist rebuilds it.
    - Each file becomes concatenated raw-string pieces of at most 8 000 characters each (MSVC's literal limit).
  - In `Blocks.h`:
    ```cpp
    struct NoiseEdge { bool fired = false; double volts = 0, frac = 0; };
    class SourcesBlock {
    public:
        bool prepare(const std::vector<PartOverride>& ov = {}, std::string* err = nullptr);
        void reset();
        void step();                       // one 192 kHz sample: clocks the register, steps the circuit
        double hat() const;                // IC5a output, volts
        double cym() const;                // IC5b output, volts
        NoiseEdge edge() const;            // this sample's register edge, for the NOISE elements of other blocks
        const Circuit& circuit() const;
        uint32_t registerState() const;
        long long clocks() const;
    };
    ```
  - `NoiseRegister` moves from `Sources.h` into `Blocks.h`, unchanged. `Sources.h/.cpp` is deleted in Task 9.
  - **Node names that later tasks and tests use:** `osc1`..`osc4` (gate outputs), `hat` (IC5a out), `cym` (IC5b out). Element `NOISE N` is the register.
- Register clocking: a phase accumulator steps 80000/192000 per sample. On wrap, clock the register and record the edge with `frac` = overshoot / step. Levels: 0 V or B1.

- [ ] **Step 1: Transcribe `sources.cir`** from `dr110b.gif`.
  - Crop the oscillator, noise and IC5 area at full resolution with PIL into the scratchpad.
  - Cover: IC1/IC2 gates with their RC timing parts, the input-protection clamps (as `D` elements to 0 and B1), the noise register output into R1, the bus R1-R6, and IC5a/IC5b with all parts.
  - Settle piece 1's *(reading)* item (which sources feed each band-pass) here, with a `; reading:` comment wherever the drawing leaves a doubt.
  - Header comment: one line per block boundary, saying what is cut off and why it is one-way.
- [ ] **Step 2: Write the failing tests**
  ```cpp
  TEST(test_circuits_embedded) { CHECK(!circuitText("sources").empty(), "sources netlist compiled in");
                                 CHECK(circuitText("nope").empty(), "unknown name is empty"); }
  TEST(test_sources_dc_op) {      // loads, DC converges, prints every transistor/op-amp node; op-amp outputs within rails
  }
  TEST(test_sources_osc_periods) {// 0.5 s; period of each osc node from its zero crossings around vdd/2
      const double target[4] = { 0.8974, 1.2670, 3.3417, 2.10 };   // ms, within 0.5%
  }
  TEST(test_sources_noise_bits) { // after 1 s: registerState() equals a NoiseRegister clocked clocks() times; clocks() == 80000 +- 1
  }
  TEST(test_sources_bands) {      // 0.1 s: hat spectral peak 5.5-8.5 kHz, cym 2.5-5 kHz (recordings: 5.5-7.8, 3.3-3.9)
  }
  TEST(test_sources_alias) {      // NOISE held at 0 V: the hat output through Resampler(44100), 1 s; energy more than 15 Hz away
                                  // from every harmonic of the four measured periods stays 60 dB under the peak
  }
  ```
- [ ] **Step 3: Build.** Expected: compile failure, then (once `Blocks` exists) FAIL on the periods.
- [ ] **Step 4: Implement** `embed_circuits.cmake`, `Circuits.h` and `SourcesBlock`.
- [ ] **Step 5: Tune the oscillators.**
  - Run `test_sources_osc_periods`, which prints the measured periods.
  - For each oscillator, scale its timing C by target / measured and write it back with its comment (`; drawn ..., +x% (tolerance 5%)`).
  - If an oscillator needs more than 5%, move that gate's `vth` instead (30-70% of vdd) and ledger a ruling.
  - Repeat until all four are within 0.5%.
- [ ] **Step 6: Run** `engine_tests sources` and `engine_tests circuit`. Expected: all pass.
- [ ] **Step 7: Commit** `feat(engine): cymbal source simulated (4069 oscillators, noise register, IC5a/IC5b)`.

### Task 5: VoiceBlock and the Metals netlist

**Files:**
- Create: `src/engine/circuits/metals.cir`
- Modify: `src/engine/Blocks.h`, `src/engine/Blocks.cpp`, `tests/engine_tests.cpp`

**Interfaces:**
- Consumes: `SourcesBlock` (`hat()`, `cym()`, `edge()`), `circuitText`, `Circuit`.
- Produces:
  ```cpp
  class VoiceBlock {   // one voice netlist: its TRIG lines, its inputs, its output node "out"
  public:
      bool prepare(std::string_view circuit, const std::vector<PartOverride>& ov = {}, std::string* err = nullptr);
      void reset();
      int line(std::string_view name) const;   // TRIG element index, -1 if absent
      void fire(int line, double delayMs = 0); // schedules that line's pulse; up to 8 pending, the oldest dropped first
      void setPulseMs(double ms);              // default 1.0, clamped to 0.5-10
      double step(const SourcesBlock& src);    // one 192 kHz sample; returns v("out")
      const Circuit& circuit() const;
  };
  ```
  - Inputs a netlist may declare, set by `step` before solving:
    - `V HAT hat_in 0 0` gets `src.hat()`;
    - `V CYM cym_in 0 0` gets `src.cym()`;
    - `NOISE N noise 0` gets `src.edge()` whenever an edge fired.
  - **Output:** node `out` is the open-circuit voltage where the block's mixing resistor(s) meet (spec: "Where the circuit is cut into blocks"). Its Thevenin resistance (one resistor, or the parallel of several) is declared in a header comment: `* rmix=<ohms>`. Task 9 reads it from there.
  - Metals line names: `CH`, `OH`, `CY`.

- [ ] **Step 1: Transcribe `metals.cir`.**
  - Q1-Q9, C7/C8/C17/C18/C21, the choke Q4/R18/R19, D2/D4/D5/D6, the Q7 VCA with C19/R43, C22/C24/R48/R50/R51, follower Q8, C30/C42/R74, through R88/R89 to `out`.
  - R42 starts at 100k with `; reading: value not printed; range 10k-1meg`.
  - The CY line's D2 path follows the drawing.
- [ ] **Step 2: Write the failing tests.** Port piece 1's metals tests to a helper `renderBlock("metals", {{at, "CH"}, ...}, seconds)`. The helper runs a `SourcesBlock` plus a `VoiceBlock` at 192 kHz, then resamples to 44.1 kHz for the measurements.
  ```cpp
  TEST(test_metals_dc_op)  // converges; prints Q1-Q9 Vbe/Vce; every node within [-1, B1 + 1]
  TEST(test_ch_spec)       // smoothed -20 dB 52-78 ms; spectral peak 5.5-8.5 kHz; onset-to-peak printed only
  TEST(test_oh_spec)       // smoothed -20 dB 535-803 ms
  TEST(test_cy_spec)       // -20 dB 278-416 ms; -40 dB 776-1164 ms and >= 2x the -20 dB time; 2.8-4.5 kHz energy after 500 ms
  TEST(test_choke)         // CH 50 ms after OH: OH-only vs choked, 200 ms after the CH, choked >= 20 dB down
  TEST(test_ch_plus_oh)    // CH+OH louder than CH; decay between CH's and OH's
  TEST(test_metals_leak)   // 0.5 s with no hit after reset: prints the peak of out, in volts and in dB under a CH hit's peak
  ```
  - The bounds are piece 1's check-point bounds, kept unchanged.
  - Onset-to-peak is printed, not checked (the spec says it becomes a check once the user accepts the voice).
- [ ] **Step 3: Build.** Expected: compile failure (`VoiceBlock`).
- [ ] **Step 4: Implement `VoiceBlock`.**
- [ ] **Step 5: Run** `engine_tests metals`, `engine_tests ch`, `engine_tests oh`, `engine_tests cy`, `engine_tests choke`.
  - **If a bound fails,** recheck the transcription against the drawing first (spec: "a misread part is the likelier cause").
  - If it still fails with a faithful netlist, do not tune. Turn that one bound from a CHECK into a printed `OUT OF BOUND: <what> <value> (bound lo-hi)` line, and ledger a ruling naming it.
  - The bound comes back as a CHECK after the user's listening round, and the Task 12 report lists it. The suite stays green.
- [ ] **Step 6: Commit** `feat(engine): hats and cymbal simulated (Q1-Q9 block)`.

### Task 6: BD netlist

**Files:**
- Create: `src/engine/circuits/bd.cir`
- Modify: `tests/engine_tests.cpp`

**Interfaces:**
- Consumes: `VoiceBlock` (Task 5). Line name `BD`.
- [ ] **Step 1: Transcribe `bd.cir`:** R68/C44, R67, the Q10 ladder (C38-C41, R64-R66, R69, R70, R87, C45), C46, R86 to `out`, and the switch transistor on the BD line if the drawing has one.
- [ ] **Step 2: Write the failing tests.**
  ```cpp
  TEST(test_bd_dc_op)    // converges; Q10 in its active region (prints Vbe, Vce)
  TEST(test_bd_spec)     // smoothed -20 dB 43-65 ms; ring printed (ref 50.47 Hz), onset-to-peak printed (ref 9.6 ms)
  TEST(test_bd_thump)    // within 1 ms of the trigger, out moves before the ring's first peak (C46 coupling)
  ```
- [ ] **Step 3: Run** `engine_tests bd`. On failure, follow Task 5 Step 5's rule.
- [ ] **Step 4: Commit** `feat(engine): bass drum simulated (Q10 block)`.

### Task 7: SD netlist

**Files:**
- Create: `src/engine/circuits/sd.cir`
- Modify: `tests/engine_tests.cpp`

**Interfaces:**
- Consumes: `VoiceBlock`, the `NOISE N` input. Line name `SD`.
- [ ] **Step 1: Transcribe `sd.cir`:**
  - the Q11 tone network (C28/C29/C31, R45/R76, R78) with its trigger coupling R72/C36/C35;
  - the Q14 envelope (C52, R105), D9 and the Q12 VCA on the noise;
  - C32/C33, follower Q13, C37/R85 to `out`;
  - the noise tap as the drawing shows it.
- [ ] **Step 2: Write the failing tests.**
  ```cpp
  TEST(test_sd_dc_op)    // converges; Q11 biased below oscillation: with no trigger, out settles (no self-oscillation over 1 s)
  TEST(test_sd_spec)     // smoothed -20 dB 38-56 ms; tone printed (ref 245.6 Hz); onset-to-peak printed (ref 2.5 ms)
  ```
- [ ] **Step 3: Run** `engine_tests sd`. On failure, follow Task 5 Step 5's rule.
- [ ] **Step 4: Commit** `feat(engine): snare simulated (Q11-Q14 block)`.

### Task 8: CP netlist

**Files:**
- Create: `src/engine/circuits/cp.cir`
- Modify: `tests/engine_tests.cpp`

**Interfaces:**
- Consumes: `VoiceBlock`, `NOISE N`. Line names `CPI`, `CPII`.
- Produces: `struct ClapTiming { double cpiMs[3] = { 0.0, 10.9, 22.0 }; double cpiiMs = 22.0; };` in `Blocks.h`.
  - `cpiiMs` is a reading: the drawing's "CP TRIG" sketch puts CPII at the last burst. It is tunable.
- [ ] **Step 1: Transcribe `cp.cir`:**
  - Q15/Q16, C48/R108, C49/D16/C50, D14/D15;
  - the noise VCA, the Q24 band-pass (C61/C63, R127, R115/R128) and R121/C59 to `out`.
  - Settle which check point is which envelope (CP10-CP12) with a `; reading:` comment.
- [ ] **Step 2: Write the failing tests.**
  ```cpp
  TEST(test_cp_dc_op)
  TEST(test_cp_spec)          // smoothed -20 dB 93-139 ms; peak printed (ref 951 Hz)
  TEST(test_cp_bursts)        // burstTimesMs: second and third bursts 10.9 and 22.0 ms after the first, +-1 ms
  TEST(test_cp_retrigger_mid_burst) // a CP at 15 ms restarts the train: exactly three bursts after it, finite
  ```
  - On a CP trigger, fire `CPI` at each `cpiMs` and `CPII` at `cpiiMs`, all relative to the trigger.
  - A new CP trigger cancels the CP lines' still-pending pulses before scheduling. Add `VoiceBlock::cancel()` for this: it clears the pending queue.
- [ ] **Step 3: Run** `engine_tests cp`. On failure, follow Task 5 Step 5's rule.
- [ ] **Step 4: Commit** `feat(engine): hand clap simulated (Q15/Q16/Q24 block)`.

### Task 9: Engine on the simulated blocks; old voices removed

**Files:**
- Modify: `src/engine/Engine.h`, `src/engine/Engine.cpp`, `tests/engine_tests.cpp`, `CMakeLists.txt`
- Delete:
  - `src/engine/Voices.h`, `src/engine/Voices.cpp`, `src/engine/Sources.h`, `src/engine/Sources.cpp`;
  - `src/engine/Dsp.h`, `src/engine/Dsp.cpp`, if nothing still includes them;
  - their tests: Dsp filters, `NoiseSource`, oscillators, the fitted voices, the level candidates.

**Interfaces:**
- Consumes: `SourcesBlock`, `VoiceBlock`, `ClapTiming`, `Resampler`, `OutputStage` (unchanged).
- Produces:
  ```cpp
  struct Tuning {                                   // for voicesim and tests; prepare() copies it
      std::vector<PartOverride> parts[5];           // index: 0 sources, 1 bd, 2 sd, 3 metals, 4 cp
      double pulseMs = 1.0;
      ClapTiming clap;
      bool reference = false;                       // true: every optimisation of Task 11 off
  };
  class Engine {
  public:
      bool prepare(double sr, const Tuning& t = {}, std::string* err = nullptr); // false: "<circuit>: line N: ..."
      bool trigger(uint8_t mask, int offset);       // unchanged
      void setControls(float balance, float accent, float volume); // unchanged
      void process(float* main, float* const* own, int n);         // unchanged
      int latencySamples() const;                   // resampler latency, host samples
  };
  ```
- `process`, per host sample:
  1. Apply the triggers at this offset.
     - BD, SD, CH, OH, CY fire their lines.
     - CP schedules its train (see Task 8).
     - AC queues the accent onset `latencySamples()` host samples later, in a fixed array of 64 entries.
  2. While `rs[0].need() > 0`:
     - step sources, then BD, SD, metals and CP;
     - push each block's `v(out) × weight` into its resampler.
  3. Pop the four resamplers.
  4. `OutputStage::process(bd + sd, metals, cp, &g)`. Own outputs as before.
- **Weights:**
  - `weight = kVoltsToFloat × 5600 / rmix`, where `rmix` is read from each netlist's `* rmix=` header.
  - `kVoltsToFloat` is set so the loudest single unaccented voice peaks at 0.5 in `main` at volume 1, balance 0.5. Measure the peaks in a test that prints them, then hard-code the constant with that comment.
- [ ] **Step 1: Update the tests.**
  - `makeEngine` checks that `prepare` returns true.
  - `test_accent` measures `at` relative to `e.latencySamples()`.
  - `test_reprepare_while_ringing` bounds silence by the Task 5 leak measurement plus 6 dB, instead of 1e-4.
  - Add:
  ```cpp
  TEST(test_engine_rejects_bad_netlist)  // Tuning with parts[3] = {{"NOPE", 1}}: prepare false, err names "metals"
  TEST(test_voice_peaks_print)           // prints each voice's main peak at volume 1, balance 0.5 (used for kVoltsToFloat)
  TEST(test_same_at_every_rate)          // each voice at 44.1/48/96/192 kHz: smoothed -20 dB within 2%, 1/3-octave within 0.5 dB to 18 kHz
  TEST(test_retrigger_storm)             // 0x7F every 10 host samples for 1 s: main finite and in [-1, 1]; capHits() == 0 in every block
  ```
  - Every carried-over engine test stays: balance, accent, volume 0, own outputs, block-size invariance, no allocation, all at once, re-prepare, trigger offsets.
  - Rewrite `test_render_wavs` through the Engine: own outputs at volume 1, accent 0, full-scale, into `build/renders/{bd,sd,ch,oh,cy,cp}.wav`.
- [ ] **Step 2: Build.** Expected: compile failures where the old classes are used. Delete them and their tests.
- [ ] **Step 3: Implement the Engine changes.**
- [ ] **Step 4: Run the whole suite.** Expected: `ALL PASS`. Any `OUT OF BOUND` lines are the ones ledgered in Tasks 5-8.
- [ ] **Step 5: Commit** `feat(engine): engine runs the simulated blocks; fitted voices removed`.

### Task 10: voicesim CLI and the tuner

**Files:**
- Create: `tools/voicesim.cpp`, `tools/tune.py`
- Modify:
  - `CMakeLists.txt` (target `voicesim`, links `defbox_engine`);
  - `tools/compare.py` (gains `SR` and `REF` from voicefit);
  - `tools/ab.py` (imports only `compare`).
- Delete: `tools/voicefit.py` and `tools/mirror_check.py`. Their loss functions move into `tune.py`: `measure_arr`, `band_env`, `attack_env`, `burst_env`, `ref`, `loss`, `window_peak`, `metals_loss`.

**Interfaces:**
- Consumes: `Engine`, `Tuning`.
- `voicesim <voice> <seconds> <out.wav> [PART=value ...] [pulse_ms=x] [cpi2_ms=x] [cpi3_ms=x] [cpii_ms=x]`
  - `<voice>` is `bd|sd|ch|oh|cy|cp|choh`.
  - A part name is qualified by its block: `metals.R42=120k`.
  - Renders at 44.1 kHz through `Engine` (volume 1, balance 0.5, accent 0). Writes that voice's own output as a 32-bit float WAV. Exits 1 with a message on a bad argument or a failed `prepare`.
- `python -P tools/tune.py <voice> [--maxiter N] [--popsize N]`
  - Runs differential evolution over `TUNABLE[voice]`, a dict of `(qualified part, lo, hi)`. It starts empty, with a comment saying the ranges come from the tolerance rules in Global Constraints and are filled in after the user's listening round.
  - Calls `voicesim` for each candidate and prints the best set as netlist lines with their comments.
- [ ] **Step 1: Write the failing check** (a Python self-test in `tune.py`).
  `python -P tools/tune.py --selftest` runs `voicesim bd 0.5` twice with `bd.R86=15k` and `bd.R86=15.75k`, and asserts:
  - both files exist;
  - the second's peak differs;
  - the loss is finite.
- [ ] **Step 2: Run it.** Expected: FAIL (no `voicesim` yet).
- [ ] **Step 3: Implement** `voicesim.cpp`, the moved loss functions and `tune.py`.
- [ ] **Step 4: Run** `--selftest`. Expected: `SELFTEST OK`. Then run `python -P tools/compare.py build/renders ../DR-110/samples_ref`. Expected: a table for all six voices.
- [ ] **Step 5: Commit** `tools: voicesim renderer and part-tolerance tuner; mirrors removed`.

### Task 11: CPU budget and optimisations

**Files:**
- Modify: `src/engine/Circuit.*`, `src/engine/Blocks.*`, `src/engine/Engine.*` (only as the optimisations need), `tests/engine_tests.cpp`

**Interfaces:**
- Consumes: `Engine`, `Tuning::reference`.
- [ ] **Step 1: Write the tests.**
  ```cpp
  TEST(test_cpu_budget)          // Release only (skip with a printed note under _DEBUG). 48 kHz: 0x7F at 0, OH+CY at 0.5 s, 4 s total.
                                 // prints audio/wall ratio; CHECK ratio >= 10
  TEST(test_cpu_silence_tail)    // OH+CY at 0, 10 s; the last 2 s alone also >= 10x real time (no denormal slowdown)
  TEST(test_optimised_matches_reference) // each voice: Tuning{reference=true} vs default; max |difference| <= peak - 60 dB
  ```
- [ ] **Step 2: Run** `engine_tests cpu` and `engine_tests optimised`.
  - **If `test_cpu_budget` passes with no optimisation:** ledger "no optimisation needed" with the ratio, and skip to Step 4.
- [ ] **Step 3: Optimise, in order, until the budget passes.** Re-run all three tests after each step, and ledger each one with the ratio it reached.
  1. **Sleep:** a VoiceBlock whose `out` stays under -120 dBFS of its peak for 50 ms, with no pending pulse, returns 0 without solving. The next `fire` resets its circuit history to the DC point. Sources never sleep. A leaking block never sleeps.
  2. **Linear pre-solve:** reduce each circuit to its non-linear ports (the DK-method idea, from the netlist automatically). Newton then solves only the port unknowns.
  3. Reuse the Jacobian across iterations, and use a fast `exp`.
  4. A 96 kHz internal rate for the BD and CP blocks.
  - Any step that fails the 60 dB null test is reverted. If it's still needed, render both versions as A/B WAVs for the user and ledger it.
  - Flush denormals in the solver if `test_cpu_silence_tail` fails.
- [ ] **Step 4: Run the whole suite.** Expected: `ALL PASS`.
- [ ] **Step 5: Commit** `perf(engine): circuit voices within the CPU budget`.

### Task 12: First listening round

**Files:**
- Modify: nothing in the engine. Renders go to `build/renders`, `build/ab`.
- [ ] **Step 1: Render.** Run `engine_tests render`, then:
  - `python -P tools/compare.py build/renders ../DR-110/samples_ref`;
  - `python -P tools/ab.py bd sd ch oh cy cp`.
  - Expected: six `build/ab/*_ab.wav` files and the table.
- [ ] **Step 2: Write the report for the user** (in the final message, not a file).
  - A small ours-vs-original table per voice: decay, centroid, onset-to-peak, pitch.
  - The DC operating points that looked wrong, if any.
  - The leak level per block.
  - Every `; reading:` line still open, and every `OUT OF BOUND` line.
  - The CPU ratio reached.
- [ ] **Step 3: Send the six A/B WAVs to the user through chat.** Ask which voices are close and which are far off. Tuning (`tune.py` with `TUNABLE` filled in) follows their answer and is not part of this plan.
