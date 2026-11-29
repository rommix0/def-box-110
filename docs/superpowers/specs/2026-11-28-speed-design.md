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
