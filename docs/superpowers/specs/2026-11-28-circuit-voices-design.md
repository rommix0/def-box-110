# Def Box 110, piece 1b: circuit-simulated voices (design)

Date: 2026-11-28. Status: approved 2026-11-28.

This replaces the **voice models** of piece 1 (`2026-11-28-voices-design.md`). Everything
else in that document still holds unless this one says otherwise: identity, naming rules,
the engine interface, the output stage, the source-material reading of the schematic, and
"done = the user accepts every voice by ear".

## Why

The fitted behavioural voices got close on paper (decay, peak, centroid) but not by ear.
The user's verdict on the last round was "none of it sounds good": the hats and cymbal are
noise-heavy, and pinning the noise weight to the circuit's value didn't fix it. The
user chose the fallback the piece-1 design named: **simulate the circuit**, for **all six
voices** (2026-11-28), with **one general circuit solver** (approach A below). If CPU
cost requires it, optimise in ways that don't noticeably change the sound.

The premise is that what the fit missed (transistor VCA curves, how the envelopes,
diodes and choke interact, the real filter shapes) comes out of the circuit by itself
once the parts are right.

## Goals

- All six voices (BD, SD, CH, OH, CY, CP) are produced by simulating their circuits from
  the voicing-board schematic (`DR-110/dr110b.gif`), with part values as drawn.
- The cymbal source (four 4069 oscillators, IC5a/IC5b band-passes) is simulated too.
- The digital parts stay exact logic: the 18-bit noise register (taps Q18 XOR Q13, seed,
  0.41 s repeat) and the CPU's trigger pulses (active-low, 1 ms; the clap's CPI/CPII
  pattern from the recording).
- The same sound at every host rate from 44.1 to 192 kHz.
- Real-time safe, and cheap enough to run (budget below).
- The user signs off each voice by ear from A/B WAVs, as before.

## Non-goals

- The output stage (balance, accent Q20/Q21, volume, knee) stays the behavioural
  `OutputStage` of piece 1. The user hasn't objected to it, and it isn't a voice. It can
  move into the simulation later if accent sounds wrong.
- Sequencer, app, plugin, panel: later pieces, unchanged.
- Battery sag, supply noise, the power-on reset, the stuck-noise failure mode.
- A general-purpose SPICE. The solver supports only the parts these circuits use.

## Anti-goals

- Ad-hoc "fudge" stages added outside the circuit to make a voice match its recording.
  If a voice is off, the cause is a misread part, a wrong device model, or a tolerance.
  Fix it there. Any change beyond a part's tolerance is a by-ear departure that must be
  written down, like Def Box 55's rim.
- Shipping or playing back the recordings (unchanged).
- Brand or model names in anything user-visible (unchanged).

## Constraints

- Plain C++ engine, no JUCE, Windows (VS 2022) and Linux (WSL) builds (unchanged).
- No allocation, locks or I/O in `process`. Parsing and allocation happen in `prepare`.
- No external simulator is installed (no ngspice/PySpice), and none is added: the solver
  is ours.
- The schematic is a scanned drawing. A few values are unreadable (R42 has no value
  printed) and some connections are readings (marked in the piece-1 document).

## Approaches considered

1. **A small general circuit solver (modified nodal analysis); each voice's netlist typed
   in from the schematic. Chosen by the user (2026-11-28).**
   - Each sample, Newton's method solves the circuit's node voltages. Capacitors use
     trapezoidal companion models. Transistors use Ebers-Moll models, diodes Shockley.
   - A misread part is a one-line netlist fix, and the transistor behaviour comes from
     the circuit rather than from a guessed curve.
   - Cost: most CPU of the options; the solver is the biggest new piece of code.
2. Hand-derived equations per voice (DK method / wave digital filters). Much cheaper to
   run, but six separate derivations, each redone whenever a part reading changes.
   Not chosen. It survives as an *optimisation* (see "CPU"): pre-solving the linear part
   of a netlist automatically gives most of its speed without the hand derivation.
3. Offline simulation shipped as recordings. Dropped: the choke depends on timing, the
   cymbal's two envelopes interact, and the noise repeat lines up differently on every
   hit.

## Design

### Solver

- **Netlist format:** a small SPICE-like text format, one element per line:
  - `R`, `C`, `D` (diode), `Q` (NPN/PNP, Ebers-Moll), `V` (DC source), and an op-amp
    element for the NJM4558 halves.
  - Plus three special elements: `TRIG` (a CPU trigger line), `NOISE` (the noise
    register's output) and `INV` (a 4069 inverter gate).
  - Part names are the schematic's (R68, C46, Q10...), so a netlist line can be checked
    against the drawing.
- **Device models (designer's call):**
  - Small-signal transistors: one generic NPN and one generic PNP Ebers-Moll model (Is, βF,
    βR) for the 2SC945/2SA733-type parts. No junction capacitances (they act far above
    the audio band).
  - Diodes: Shockley, with Is and n for a 1S1588-type switching diode.
  - Op-amp: a finite-gain stage with one pole set by the NJM4558's gain-bandwidth
    (about 3 MHz). Its output stays within the rails (soft clip).
  - The supply B1 is an ideal DC source. Its voltage is read from the schematic and
    service manual; the check points give 6 V envelope peaks.
- **Integration:** trapezoidal rule at a **fixed internal rate of 96 kHz** (revised from
  192 kHz: the user's A/B of all six voices, "Sounds the same"). The trapezoidal frequency
  warping lowers the 7.2 kHz band-pass 1.8% (0.5% at 192 kHz); the voices were judged by ear
  at the rate they run at.
  - Trapezoidal integration rings on stiff steps, such as a trigger edge into a small
    capacitor. The builder may damp a step after each discontinuity with backward Euler,
    or switch method, as long as the tests pass.
- **Newton:** warm-started from the last sample, with a limit on how far each junction
  voltage may move per step. A cap on iterations keeps the time per sample bounded.
  Hitting the cap is counted, and a test fails if it happens in normal renders.
- **Resampling:** the 96 kHz output of each voice is resampled to the host rate with
  one fixed, high-quality low-pass resampler, cutoff about 20 kHz. The same filter is
  used at every host rate from 44.1 kHz up, so those rates sound the same by construction;
  under 44.1 kHz the band scales with the host, so nothing aliases.
  - Host triggers are placed on the 96 kHz grid. At a 44.1 kHz host rate that's within
    11 µs of the requested time.
  - The resampler is linear-phase, so it delays every voice by a fixed amount (about
    1 ms or less). The engine delays the accent envelope's start by the same amount, so
    accent and hits stay lined up. It exposes the latency in samples, for the plugin
    piece to report to the host (designer's call).

### Where the circuit is cut into blocks

The voicing board is not simulated as one circuit. It is cut into **blocks**, one per
voice plus the source, at points where the signal flows one way. Each block is its own
netlist and solver.

- **Sources:** the four 4069 oscillators, the noise register's output, the summing bus
  (R1 ... R6) and both band-pass op-amps IC5a/IC5b. Its outputs are the two op-amp
  output voltages.
- **Metals:** Q1-Q9 with the CH, OH and CY envelopes, the choke (Q4), the shared VCA Q7,
  the high-pass and follower Q8, the long-cymbal VCA Q9, up to R88/R89.
- **BD:** Q10 and its ladder, R68/C44, C46, up to R86.
- **SD:** Q11 tone network, the Q14 envelope, the Q12 VCA and the Q13 follower, up to R85.
- **CP:** Q15/Q16 envelopes, the burst and tail diodes, the noise VCA, and the Q24
  band-pass, up to R121.
- Each block's **output** is the voltage at its own side of its mixing resistor. A block
  sees the next block only as the input it drives. Op-amp outputs and emitter followers
  are low-impedance, so the error from cutting there is small (designer's call).
- The mixing resistors' ratios, together with each block's simulated volts, set the
  balance between voices. That level balance comes from the circuit, not from a fit. One
  global volts-to-float scale maps it into `OutputStage` (designer's call: a full-volume,
  accented, all-at-once hit stays below the knee as far as the current test allows).
  - `OutputStage`'s formula is unchanged (`2(1-b) drums + 2b metals + clap`). The voices
    feed it scaled volts instead of calibrated levels.
  - Piece 1's level candidates A/B/C were rendered, but the user never chose one. The
    circuit's balance is the starting point. If it sounds wrong in a pattern, the user
    chooses from A/B/C pattern renders as in piece 1 (designer's call).
- **Leakage at rest:** a transistor VCA with no envelope can still pass a little source
  signal. If the circuit leaks, the leak stays (it's the circuit), and its level is
  reported in the first listening round. Revised: a block sleeps once its outputs stay
  under -80 dB re 1 V (user's call), so leaks below that are cut; the VCAs leak noise there
  for seconds. Tests that expect silence (re-prepare, volume 0 aside) are bounded by
  the measured leak plus a margin instead of 1e-4 (designer's call).

### Special elements

- **4069 oscillators:**
  - Each one is simulated as its RC timing network around inverter gates, with each gate
    a rail-to-rail switch at Vdd/2 (designer's call).
  - **Exactly timed edges:** an oscillator's raw square-wave edges would alias. As built
    (BLEP variants left spurs and lost edges), a step in which a gate switches is cut at
    the crossing, interpolated between samples, so the circuit sees an exactly timed edge
    and its own filters band-limit it.
  - The period comes out of the RC values. The values are tuned within their tolerance
    (5% C1/C4/C12/C13, the manual's "critical" parts) to the periods measured from the
    recordings: 0.8974, 1.2670 and 3.3417 ms, and about 2.10 ms for oscillator 4.
- **Noise:** the existing `NoiseRegister` logic, clocked at 80 kHz. Each output bit drives
  the bus as a band-limited rail-to-rail step through R1.
- **Trigger lines:** a 1 ms active-low pulse (B1 to 0 V) on the transistor-switch inputs,
  as the CPU drives them. The clap's CPI bursts at 0 / 10.9 / 22.0 ms and its CPII tail
  pulse keep the timing measured from the recording (the CPU firmware isn't available).
  - The pulse width is firmware timing, not a part, and the 1 ms is the drawing's
    figure, not a measurement. The recordings peak 4-5 ms in (BD about 9 ms), which a
    1 ms pulse may not explain. So the width is a **tunable timing**, like the clap's
    burst times, in a range of 0.5-10 ms, one width for all lines (designer's call). The
    first listening round uses 1 ms.

### Netlists

- The netlists are text files in `src/engine/circuits/`, one per block, and are
  **compiled into the binary** (CMake turns them into string constants). They are parsed
  once in `prepare`.
  - **The user's call (2026-11-28): the netlists live in the repo.** A netlist is our own
    functional description of the circuit (part names, values, connections), not a copy
    of the drawing. The manuals, schematic images (and any crops or traces of them), the
    waveform page and the recordings stay outside the repo, as before.
- Every line that rests on a reading the schematic can't settle carries a `; reading:`
  comment naming the doubt.
- **Transcribing the schematic** is the first real work of every block. The builder reads
  each block from `dr110b.gif` at full resolution, writes the netlist, and checks the DC
  operating point (transistor bias voltages) against what the circuit implies. The
  waveforms page's check points (CP5-CP14) bound the envelope voltages and times.

### Tuning: tolerance, not fitting

- Every value starts at the schematic's. **Tuning moves only:**
  - part values within their tolerance (resistors ±5%, film caps ±5-10%, electrolytics
    ±20%);
  - transistor parameters within the part's datasheet spread: a generic part's βF 70-400,
    or the grade the drawing or datasheet names (2SC945K / 2SC1815BL 300-700, 2SC2603F
    90-800); Is;
  - values the schematic doesn't give (R42; the noise clock's RC, the 4069 oscillators'
    exact C), within a range written next to them.
- The tuner is the loss of piece 1's `voicefit.py` (1/3-octave spectrum, smoothed
  -20/-40 dB decay, centroid, band envelopes, attack windows, onset-to-peak, clap
  bursts). It moves the allowed values by differential evolution.
- **One implementation:** the Python tuner drives the C++ solver through a small
  command-line renderer (`voicesim`: block name, part overrides, length → WAV or raw
  floats). There is **no Python twin** of the solver and no mirror check (designer's
  call). This is a change from what I first described to you: a Python copy of a
  circuit solver would be a second simulator to keep in step, and too slow to tune with.
- **The sources are the exception:** they are tuned before anything is heard. Their
  targets are measured facts from the recordings, not a matter of taste.
  - The oscillator timing caps move within their 5% to hit the periods within 0.5%.
  - If 5% can't reach a period, the 4069 gate threshold moves. The datasheet spread is
    roughly 30-70% of Vdd.
  - The noise clock's RC is set to 80 kHz.
- Tuning is a refinement. **The first A/B round uses the schematic values untuned**, so
  you hear what the circuit alone gives. If a voice is close, tuning finishes it. If
  it's far off, a misread part is the likelier cause, and the builder rechecks the
  drawing before tuning anything.
- Tuned values are written back into the netlist with the original value in a comment,
  e.g. `C12 n5 n6 0.0487u ; drawn 0.047u, +3.6% (tolerance 5%)`.

### CPU

- **Budget (designer's call):** the worst case is every voice sounding at once (OH and CY
  tails, BD, SD and CP). At a 48 kHz host rate, in a Release build on this machine, that
  case must render at least **10x faster than real time**: about 10% of one core.
  - **Revised (user, 2026-11-28): at least 1.2x real time** for every voice at once (measured
    1.4x), after these optimisations: a 96 kHz simulation rate (A/B: "Sounds the same"), sleep
    under -80 dB re 1 V with the source paused while the metals block sleeps ("Sleep below
    -80 dB"), and solver work with no change to the sound. A decayed tail still renders at
    least 10x real time. Not done: pre-solving the linear part (item 2 below), worth
    maybe 2-3x more.
- **Order of work:** build it straightforward first (dense matrices, every block
  running), measure, and optimise only if the budget is missed.
- **Optimisations allowed, roughly in order of payoff:**
  1. **Sleep:** a block that is fully settled (envelope caps discharged, output under
     -120 dBFS; revised to -80 dB re 1 V, see the budget) stops solving and outputs zero until its next trigger. The
     sources block pauses while the metals block, its only listener, sleeps; its noise register keeps clocking.
  2. **Pre-solve the linear part:** reduce each netlist offline to its non-linear device
     ports. This is the DK-method idea, done automatically from the netlist. Newton then
     works on a few unknowns per transistor instead of every node.
  3. Reuse the Newton Jacobian across iterations, and use fast exp() approximations.
  4. **A lower internal rate per block,** for blocks with nothing high (BD and the CP
     band-pass could run at 96 kHz).
- **The rule for every optimisation:** it must not change the sound noticeably.
  - Checked by a null test against the unoptimised reference render of every voice: the
    difference must stay at least **60 dB** under the voice's peak.
  - If an optimisation can't meet that and is still needed, it goes to the user as an
    A/B (reference vs optimised), and their ear decides.

### What stays from piece 1, and what goes

| Stays | Goes |
|---|---|
| `Engine` interface: `prepare`, `trigger(mask, offset)`, `setControls`, `process(main, own, n)`, outputs BD/SD/CP/Metals | `Voices.h/.cpp` fitted models (Kick, Snare, Metals, Clap), `VoiceBase` parts and `calibrate()` |
| `OutputStage` (balance, accent, volume, knee) and its tests | `SquareOsc`, the fitted `SourceParams`, and the filter-based `Sources` bus |
| `NoiseRegister` and its bit tests | `voicefit.py`'s voice mirrors and `mirror_check.py` (the loss functions stay) |
| `compare.py`, `ab.py`, the test harness, the real-time and engine tests | Tests that check fitted constants (part 0 is the thump, metals curve) |

- The thump, choke, CH+OH accent and the cymbal's two-part decay are no longer coded:
  they must come out of the circuit. Their tests stay as checks.
- Piece 1's design called each voice's VCA attack a fit parameter (0-6 ms), because the
  drawing didn't explain the 4-5 ms onset-to-peak. In simulation, there's nothing to fit.
  If the circuit doesn't produce the onset, that's a finding to report, not something to
  patch.

### Branch

New branch `circuit` from `voices` (designer's call). The fitted voices stay intact on
`voices`, so either version can be rendered for comparison. `voices` itself is never
merged on its own. When the user says "Merge it", `circuit` lands, carrying piece 1's
engine, output stage and tools.

## Verification

`engine_tests` (all must pass; delete old exes before claiming a pass):

- **Solver unit tests**, against closed-form answers:
  - An RC low-pass step response.
  - A diode's DC operating point.
  - A common-emitter stage's bias point and small-signal gain.
  - An MFB band-pass's centre and Q (IC5a's values: about 7.2 kHz).
  - Newton converges within the iteration cap on every block's trigger transient.
- **DC operating point of every block:** every transistor's bias is plausible (active or
  cut off where the circuit means it to be), and printed for the builder to check
  against the schematic.
- **Sources:**
  - Oscillator periods within 0.5% of the target periods.
  - No aliasing: in an oscillators-only render at 44.1 kHz, energy that isn't a partial
    of the four oscillators stays under -60 dB of the peak (revised to -55 dB: -57 at 96 kHz,
    where the user heard no difference from 192 kHz).
  - The noise bits are the same as `NoiseRegister`'s.
- **Voices:** the piece-1 checks are kept, as bounds:
  - each voice's smoothed -20 dB decay is within the check-point bounds;
  - onset-to-peak is reported, and a test is added only once the user accepts a voice;
  - the choke (CH after OH ends the OH tail);
  - CH+OH is louder than CH and shorter than OH;
  - the cymbal has a two-stage decay;
  - the clap's burst peaks fall at 0 / 10.9 / 22.0 ms ±1 ms.
- **Same at every rate:** each voice rendered at 44.1, 48, 96 and 192 kHz, with the same
  smoothed decay within 2% and the same 1/3-octave spectrum within 0.5 dB up to 18 kHz
  (bands within 60 dB of the loudest).
- **CPU:** the all-at-once worst case renders at least 10x faster than real time at
  48 kHz (Release). Revised (user's call): at least 1.2x; an idle engine at least 50x.
  - The test prints its speed and fails under the budget.
  - Each optimisation is null-tested against the reference render, at least 60 dB down.
- **Engine and output:** the piece-1 tests (balance, accent, volume, own outputs, block
  size invariance, no allocation, re-prepare, trigger offsets) carry over unchanged.
- **Renders:** `build/renders/{bd,sd,ch,oh,cy,cp}.wav`; then `compare.py` tables and
  `ab.py` WAVs for the user.
- **Done:** the user accepts every voice by ear, and the CPU budget is met.

## Calls made by the designer (open to correction)

- Internal rate fixed at 192 kHz, resampled to the host rate. Revised to 96 kHz (user's A/B).
- Blocks cut at one-way points (op-amp outputs, followers, mixing resistors). Inter-voice
  level comes from the circuit through one global scale.
- Generic transistor and diode models, no junction capacitances. The op-amp has finite
  gain, one pole and rail limits.
- The 4069 gates are ideal threshold switches with edges placed exactly between samples.
- Netlists are compiled into the binary (that they live in the repo is the user's call).
- Python drives the C++ solver for tuning; there is no Python twin.
- The first listening round is untuned: schematic values only. The exception is the
  sources, whose periods are tuned to the recordings first.
- The trigger pulse width is tunable (0.5-10 ms) as firmware timing; it starts at 1 ms
  (tuned to 1.33 ms, measured from the kick; the clap's train keeps 1 ms).
- The inter-voice balance comes from the circuit; A/B/C pattern renders only if it sounds
  wrong.
- Any leak at rest is kept. Revised: blocks sleep under -80 dB re 1 V (user's call).
- A linear-phase resampler, with the accent delayed to match. The latency is exposed
  for the plugin piece.
- CPU budget: 10% of one core in the worst case at 48 kHz (revised to 1.2x real time, the
  user's call). The null-test bar for optimisations is 60 dB.
- The output stage stays behavioural.
- New branch `circuit` from `voices`.

## Left to the builder

- Transcribing each block from the schematic. This includes settling piece 1's
  *(reading)* items (which sources feed each band-pass, the CPI/CPII pattern, which check
  point is which clap envelope) and choosing a starting value for R42.
- The solver's internals: the matrix layout, the step damping after discontinuities,
  the Newton limiting, the resampler design (as long as the alias and rate tests pass).
- The generic device parameters (within the datasheet spreads named above).
- The netlist syntax details.
- Which optimisations to apply, and in what order, if the budget is missed.
