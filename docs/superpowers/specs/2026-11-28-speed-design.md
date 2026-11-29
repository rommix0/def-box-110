# Def Box 110: faster circuit voices (short design)

Date: 2026-11-28. Status: approved by the user 2026-11-28.

## Intent

The app (piece 3) works, but the circuit-simulated voices can't keep up with real patterns: preset C1 renders
at 0.80x real time and every voice retriggered every 250 ms at 0.58x (Windows, 48 kHz, 512-sample blocks), so it
crackles. The user wants it to play real patterns without crackling and to sound exactly as it does now, before
they try the app in their DAW.

## Goals (user: "that sounds about right")

- **Every voice retriggered every 250 ms runs at 2x real time or better** on the reference PC (half a core at
  worst), measured by `processor_smoke`'s existing CPU case. Preset C1 gets more headroom than that.
- **Sound unchanged:** every voice stays within -60 dB of today's reference render (piece 1's rule). An
  optimisation that can't meet that goes to the user as an A/B, or is dropped.

## Non-goals

- Changing any netlist, part value or voice.
- Running blocks on separate threads, or a lower internal rate for any block (user picked approach 1; these were
  set aside).
- The other deferred minors from pieces 2 and 3.

## Anti-goals

- A render that changes with block size or sample rate beyond what the existing invariance tests allow.
- Allocation or locks in `process()`.
- A speed-up that holds only on the test's hits but not on a pattern that keeps every block awake.

## Where the time goes (measured, 96 kHz sim rate, each block kept busy)

| Block | CPU s per s of audio | Newton iterations per sample | Nodes |
|---|---|---|---|
| Sources (metals' oscillators + noise) | 0.23 | 2.4 | 40 |
| BD | 0.04 | 0.9 | 16 |
| SD/CP, snare playing | **0.81** | **6.5** | 41 |
| Metals, OH/CY playing | 0.46 | 3.3 | 37 |

## Approaches (the user picked 1)

1. **Fewer passes first, then cheaper passes if needed (chosen).** Stage 1 cuts the Newton iterations per sample
   and their cost; stage 2 (reducing each netlist to its non-linear ports, the DK idea) only if stage 1 misses 2x.
2. Straight to the reduced netlists: biggest single win, but a second solver path of delicate maths; may be more
   than is needed.
3. Blocks on separate cores: limited by the slowest block (about 1.2x), and extra threads inside a DAW.

## Stage 1 (this design)

All in `src/engine/Circuit.cpp` / `.h`. Each technique is measured on its own and kept only if it pays (designer's
call on order and details):

1. **Find out why SD/CP takes 6.5 iterations** before changing anything: which exit the loop takes, which devices
   are being limited, whether op-amps leave their linear range. The answer may point at one cheap fix (for example
   a convergence test that's stricter than the sound needs, checked by the null test).
2. **Reuse the factored matrix** (modified Newton): when the junction voltages moved less than a threshold since
   the last factorisation, solve with the old factors and only a new right-hand side; refactor otherwise or when
   the step doesn't converge. Splits the sparse solve into factor and solve.
3. **A better starting guess:** extrapolate from the last two or three samples instead of one.
4. **A fast exp()** for the junction equations, accurate enough that the null test can't tell.

## Measurement and tests

- `processor_smoke` prints the three CPU cases; its guard for the busy case rises to **2.0x** once met (and the
  piece-1 case guard stays).
- `engine_tests`: `test_optimised_matches_reference` (each voice within -60 dB of the reference solver) stays green,
  extended with a busy render (retriggers every 250 ms, so the comparison covers a block that never settles).
  Block-size and sample-rate invariance tests stay green. A Release-only engine test checks the busy case at 2x.
- CPU tests are run with nothing else building (a JUCE configure running beside them once halved a result).

## Stage 2 (only if stage 1 misses 2x)

Its own short design, brought to the user: pre-solve each netlist's linear part offline so Newton works on a few
unknowns per transistor.

## Done

Busy case at 2x or better on Windows (and measured on Linux), C1 measured, every voice within -60 dB of the
reference, all tests green, on the `app` branch so the app and the speed-up land together.

## Revision (user, 2026-11-28: "Straight to stage 2", then "Yes, inner loop")

Measured while executing stage 1 (details in the plan's ledger):

- **Loosening the junction-current tolerance** buys 12% at most inside the -60 dB rule: the snare's 6.5 iterations
  per sample are driven by junction step-limiting on the noise-switched Q12, not by the tolerance. Not taken.
- **Stage 2 doesn't fit these netlists.** Reducing to the non-linear ports leaves 18 (SD/CP) and 23 (metals)
  unknowns, so a dense reduced solve would cost about 1,900 and 4,000 multiplications, against today's sparse
  factorisation of about 250. Dropped.
- **Where the time really goes** (busy snare, CPU cycles per Newton iteration): factorise + substitute 2,650
  (50%) for about 410 multiply-adds; assemble 1,880 (36%); junction checks 670 (13%). The maths is small; the code
  doing it is slow (two indirections per multiply-add into a dense 45x45 array, a full-row scan per pivot,
  constant capacitor entries re-stamped every iteration).

**Revised stage 1 (user: "Yes, inner loop"):** make each iteration cheaper with the same arithmetic, so the sound
can't change beyond rounding (the -60 dB null tests stay the guard).

1. **Generic fixes:** compact factor storage (values in one array in elimination order, update targets as indices
   into it), no per-pivot row scan on the fast path (a fixed tiny-pivot test instead; the dense fallback stays),
   constant stamps (resistors, capacitors at the current step size) built once per step size and copied in one go,
   precomputed stamp positions for diodes and transistors, the junction checks reusing the exp() values assembly
   already computed.
2. **Matrix reuse** (the plan's Task 3, as designed) if it still pays once the factorisation is cheap.
3. **If still short of 2x:** factorise / substitute / stamp code generated per netlist at build time (the netlists
   are already compiled in), straight-line with fixed positions. Part-value overrides stay runtime values; only the
   structure is fixed. Brought to the user before building, since it adds a build-time generator.
4. Fast exp() only if a measurement shows it matters (std::exp measured 3.2 ns; about 0.2 us of 1.3 us per
   iteration).

The fallbacks the user set aside earlier (blocks on separate cores; less headroom) come back to the user only if all
of the above misses 2x.

## Results (user stopped here, 2026-11-28: "Stop, I'll try it")

Every change is exact: the generated kernels give bit-identical samples and Newton iterations to the generic path,
and every null depth is unchanged to the decimal (worst single-hit -72.8 dB, busy -99.8 dB or deeper).

| Change | Busy factor (engine test, vs base measured back to back) |
|---|---|
| Base (before any change) | 0.55-0.57x |
| Constant entries once per step size | +6% |
| One compact array for the planned entries | +15% cumulative |
| Junction check reuses the assembly's exp() | +21% |
| Factorisation and substitution generated per netlist at build time (`tools/gen_kernels.cpp`) | 1.81x cumulative |
| Precomputed device matrix positions | 1.9x |
| The check's exp() reused by the next assembly | 2.05x |

Processor (48 kHz, 512-sample blocks): piece 1's case 4.2 -> 8.3x; **preset C1 0.80 -> 1.65x**; every voice every
250 ms 0.58 -> 1.20x. The busy case misses the 2x goal; the user chose to try it as it is. Next levers if needed:
matrix reuse (est. 10-20%), the snare block on a second core (est. busy 1.8-2x). Guards now: engine busy >= 1.0x;
processor piece-1 case >= 4x, C1 >= 1.3x, busy >= 1.0x.

