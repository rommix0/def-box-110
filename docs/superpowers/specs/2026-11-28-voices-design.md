# Def Box 110, piece 1: the voices (design)

Date: 2026-11-28. Status: approved 2026-11-28.

Def Box 110 is a software emulation of the Boss DR-110 (1983), built the way Def Box 55
was built (see the workspace `CLAUDE.md`). This document covers only the **first piece**:
the six voices and the output stage, as a plain C++ engine with tests and WAV renders.
The sequencer, panel, app and VST3 follow as later pieces with their own designs.

## Identity

| Field | Value |
|-------|-------|
| Product name | Def Box 110 |
| Vendor (`COMPANY_NAME`) | rommix0 (a label; may change) |
| Manufacturer code | `DefB` (shared with Def Box 55) |
| Plugin code | `D110` (designer's call; fixed forever once a VST3 ships, which is not in this piece) |
| Bundle ID | `com.defbox.defbox110` |
| CMake target | `DefBox110` (used once the JUCE targets arrive) |

## Intent

Get the sound right first. The DR-110's value is its sound: a punchy short kick, a noisy
snare, metallic hats and a cymbal built from four square-wave oscillators plus digital
noise, and a hand clap. As with Def Box 55, the user judges sound by ear. Measurements get
close, and A/B listening against the reference recordings decides. Doing the voices before
the sequencer means every later piece is built on sound the user has already accepted.

## Goals

- Six voices: bass drum (BD), snare drum (SD), closed hat (CH), open hat (OH), cymbal
  (CY), hand clap (CP). Each is matched to its recording in `DR-110/samples_ref/` and
  bounded by the service manual's waveform check points.
- Accent, Balance and Volume behave like the original's output stage.
- Voice interactions the circuit produces:
  - CH chokes OH.
  - OH and CH written on the same step give a louder closed hat. The owner's manual calls
    this "Closed Hihat with Accent".
  - The cymbal's two-part decay.
  - The clap's burst-then-tail.
- The digital sources are copied exactly: the 18-bit noise register and the four
  square-wave oscillators.
- Works at any host sample rate from 44.1 to 192 kHz with the same sound.
- The user signs off each voice by ear from A/B WAVs.

## Non-goals (this piece)

- Sequencer, patterns, songs, tap/step write, the LCD, presets. That is piece 2, designed
  from the owner's manual once the voices are accepted.
- The JUCE app, plugin, panel, MIDI, parameters, state and the dist target.
- The ACC TRIG OUT jack, P-BUS line-in, headphone amp, and battery or noise artefacts of
  the real unit.
- Circuit-level simulation (wave digital filters / nodal). This is the fallback if the
  user isn't satisfied with the fitted models. Each voice stays isolated so one voice can
  be swapped for a circuit model without touching the others.

## Anti-goals

- Shipping or playing back the recordings. They are tuning targets only (copyright
  unknown; they stay outside the repo).
- "Boss", "Roland", "Dr. Rhythm", "DR-110" in anything user-visible. Comments and test
  names in the engine may name the original's part numbers, as Def Box 55's do.
- A cleaned-up "better" drum machine. Quirks of the circuit stay, such as the noise
  register's 0.41 s repeat and the accent that fades over a long cymbal.

## Constraints

- Same toolchain as Def Box 55: Windows 10, VS 2022, CMake. The engine is plain C++ with no
  JUCE; the Linux build in WSL must also compile it.
- Recordings: one hit per voice (`DR110KIK`, `SNR`, `CHT`, `OHT`, `CYM`, `CLP`), 44.1 kHz,
  mono, peak-normalised, knob settings unknown, unaccented as far as anyone knows.
  - Level balance between voices therefore can't come from the recordings. It comes from
    the circuit's mixing resistors first, then from the user's ears.
  - There is no recording of an accented hit, so accent comes from the circuit and the
    check points.
- Real-time safe: no allocation, locks or I/O in `process`.

## Source material (what the original does)

All of this is from the service manual (`DR-110/Boss DR-110 Service Manual.pdf`: circuit
diagram, waveforms page, circuit descriptions) and the voicing-board schematic
`dr110b.gif`. **Part references are the voicing board's.** The designer's reading is
marked *(reading)* where the drawing is ambiguous; the builder confirms it against the
schematic before fitting.

### Triggers

The CPU (HD44790) sends each voice an **active-low 1 ms pulse** on CH, OH, SD, BD, AC, CY,
CPI and CPII (CPU-board drawing at the 18-pin cable). Each PNP switch (Q1, Q2, Q5, Q14,
Q15, Q16) charges its envelope capacitor through 220 Ω during the pulse. Unlike the
DR-55's 10 ms pulse, a 1 ms pulse almost fully charges these capacitors, so envelopes start
at full level. The pulse still leaks into BD and SD as a "thump" (see below).

### Digital sources (cymbal source and noise)

- **Four square-wave oscillators** (4069 gates IC1, IC2), with periods **0.88, 1.26, 3.28
  and 2.25 ms** (1136, 794, 305, 444 Hz). The waveforms page's check points 1-4 give 0.87,
  1.22, 3.15 and 2.15 ms on a real unit. The manual says their ratios are critical: C1, C4,
  C12 and C13 are 5% parts, and slight deviation "can cause beat sound or distortion".
- **Noise:** an HD14006 18-bit shift register clocked by an RC oscillator at **80 kHz**
  (13 µs). Feedback is the XOR of stages **Q18 and Q13**, through an HD14070 gate. A
  power-on reset circuit seeds it; a supply glitch can leave it stuck, and then the noise
  is lost.
  - Computed for this design: taps 18/13 are not maximal-length. The state space splits
    into eight cycles of **32,767** steps and one of 7. At 80 kHz the noise therefore
    **repeats every 0.41 s**, which may be audible on OH and CY tails. The emulation
    copies it.
- **Two band-pass filters** (NJM4558, multiple-feedback):
  - IC5a: C4/C5 3.3 nF, R11 82 k, R12 560 Ω, input R8 22 k. Computed centre about
    **7.2 kHz**. It carries the oscillators plus noise for CH, OH and the cymbal's short
    part.
  - IC5b: C9/C10 6.8 nF, R23 82 k, R16 560 Ω, input R24 33 k. Computed centre about
    **3.5 kHz**. It carries the cymbal's long part.
  - Which oscillators and how much noise feed each BPF *(reading)*: the block diagram on
    the circuit-descriptions page shows all four oscillators plus noise into IC5a and a
    subset into IC5b. Confirm from the drawing.
  - The recordings agree with the computed centres. Hat energy is a cluster of partials at
    5.5-7.8 kHz; the cymbal adds a cluster at 3.3-3.9 kHz.

### Voices

"Swing-type VCA": the envelope voltage feeds a transistor's collector through a diode,
while the signal drives its base. Output is roughly signal x envelope, with transistor
non-linearity.

| Voice | Circuit | Envelope | Check point (T to ~0, peak E) |
|-------|---------|----------|-------------------------------|
| OH | Q2 charges C8 1 µF; discharge R20 470 k; Q3 follower; D5 into VCA Q7 | long | CP5: 700 ms, 6 V |
| CH | Q1 charges C7 0.47 µF; discharge via R53 33 k; D4 into VCA Q7 | short | CP6: 80 ms, 6 V |
| CY short | Q5 charges C17 0.47 µF; R41 10 k / R42 into VCA Q7 | short | CP7: 60 ms, 6 V |
| CY long | D2 charges C18 1 µF, R44 680 k; Q6 follower, R45/C21; D6 into VCA Q9 (IC5b signal) | long | CP8: 900 ms, 6 V; CP9: 1.4 s, 2.7 V |
| SD noise | Q14 charges C52 1 µF; discharge R105 15 k; D9 into VCA Q12 (noise) | short | CP13: 100 ms, 5.7 V |
| CP | Q16/C48 0.47 µF/R108 10 k (CPI) and Q15/C49 1 µF, D16 into C50 2.2 µF (CPII); diodes D14/D15 into the noise VCA *(reading)* | bursts + tail | CP10: bursts about 10 ms apart; CP11: 140 ms, 5 V; CP12: 700 ms, 5 V *(reading of which is which)* |
| Accent | Q18 charges C57 0.47 µF; discharge R99 100 k; R117 4.7 M into Q20/Q21 | 120 ms | CP14: 120 ms, 5.7 V |

- **Hats and cymbal output:**
  - VCA Q7 (CH + OH + CY short) feeds a high-pass (C22/C24 1 nF, R48/R51) and follower Q8,
    then C43/R88 to the mix.
  - VCA Q9 (CY long) goes through C30/C42 470 pF and R89 10 k to the same node.
- **CH chokes OH:** while C7 (CH) is charged, Q4 (via R18 220 k) discharges C8 (OH)
  through R19 82 k. So:
  - A CH after an OH cuts the OH tail.
  - CH and OH together give both envelopes, with OH pulled down within tens of ms: a
    louder, slightly longer closed hat. This is the "Closed Hihat with Accent" the owner's
    manual describes.
- **SD:**
  - Tone: Q11 is a phase-shift network (C28/C29/C31 6.8 nF, R45/R76 33 k, R78 2.2 M)
    biased below oscillation. It is kicked by the trigger through R72/C36 and C35, and
    rings at about **250 Hz** (the recording's tone peak is 248 Hz).
  - Noise: VCA Q12, then C32 470 pF / C33 3.3 nF, follower Q13, then C37 6.8 nF / R85 5.6 k
    (high-passed).
- **BD:**
  - Q10 is a three-section RC ladder (C38-C40 33 nF, R64-R66 68 k, R69 2.2 M) biased below
    oscillation.
  - The trigger goes in through R68 68 k / C44 22 nF.
  - **C46 22 nF couples the shaped trigger straight to the output: part 0, the thump.**
  - The recording's zero crossings run from about 50 Hz (first 50 ms) to about 75 Hz, then
    higher. The thump and the ring overlap, so the fit must separate them. Pin the ring
    pitch to what the fit finds in the recording, ±4%.
- **CP:**
  - CPI carries several pulses and CPII one *(reading of the "CP TRIG" sketch)*.
  - The recording shows bursts at **1.5, 12.2 and 23.2 ms**, then a rippling tail that
    falls 20 dB by about 115 ms.
  - The noise goes through a band-pass around Q24 (C61/C63 1.2 nF, R127 2.2 M,
    R115/R128 33 k), computed at about 0.7-1 kHz; the recording peaks at **993 Hz**.
  - Pulse timing comes from the recording, as CLAUDE.md anticipated.

### Output stage

- **Balance** (VR2, 20 kΩ linear): a crossfade between the drums (BD + SD) and the metals
  (CH/OH/CY). Counter-clockwise favours the drums. The **clap is not affected** (owner's
  manual p. 12); it joins after the balance.
- **Accent:** a second, switched path in parallel with the fixed one *(reading)*.
  - The mix node (the balance wiper, where the clap also joins) reaches the Volume pot
    through R118 180 k.
  - In parallel with R118 runs a second path: the Q20/Q21 transistor pair in series with
    the ACCENT knob (VR3, 1 MΩ C-taper, wired as a variable resistor).
  - The accent envelope (Q18, C57; CP14, 120 ms) drives Q20/Q21's bases through R117
    4.7 M.
  - With no accent the transistors are off, so the unaccented level doesn't depend on
    the ACCENT knob.
  - On an accented step the parallel path opens and the signal rises; the knob sets by
    how much.
  - CP15 at Volume max: **1.5 V with the knob at min, 4.5 V at max**. The designer reads
    1.5 V as the unaccented level (the parallel path adds little through 1 MΩ), so the
    accent is up to about **3x (+9.5 dB)**.
- **The clap is accented:** it joins at the balance wiper node (via R121 / C59), which is
  before both accent paths *(reading)*.
  - Because the accent is an envelope on the whole mix, an accented OH or cymbal gets
    louder at the start and settles back to the unaccented level over about 120 ms. It is
    not simply a louder hit.
- **Volume** (VR4, 50 kΩ A-taper), then Q22 and the output amp. There is no Tone control
  (the DR-55 had one).

## Approaches considered

1. **Behavioural models fitted to the recordings. Chosen by the user (2026-11-28).**
   - The same method as Def Box 55: each voice is built from what the schematic says it
     does, then constants are fitted with `voicefit.py` against the recordings.
   - It reuses `voicefit.py`, `compare.py`, the parts/`calibrate()` layout and the test
     harness, and the check points become test bounds.
   - Risk: a transistor quirk the model leaves out shows up as something the user hears
     and complains about.
2. **Circuit-level simulation per voice** (wave digital filters / nodal analysis).
   - Gets non-linear behaviour without fitting, but is several times the work and CPU, and
     tolerance-scattered part values still need fitting. Nothing reusable from Def Box 55.
   - **The user's fallback:** if they aren't satisfied with the fitted models, try this,
     voice by voice.
3. Sample playback of the recordings: dropped (copyright, AGPL repo, accent would only be
   a level change).

## Design

### Repo layout (this piece)

```
defbox110/                 own git repo, branch main; this piece on branch `voices`
  CMakeLists.txt           engine library + engine_tests only (no JUCE fetch yet)
  LICENSE                  AGPLv3 (copied from defbox55)
  src/engine/
    Voices.h/.cpp          six voices, parts + calibrate(), as in defbox55
    Sources.h/.cpp         the four oscillators and the noise register (shared by CH/OH/CY/SD/CP)
    Output.h/.cpp          balance, accent VCA, volume, soft knee
    Engine.h/.cpp          trigger(mask, offset) + process(); no sequencer yet
  tests/engine_tests.cpp   same tiny CHECK/TEST harness; writes build/renders/*.wav
  tools/voicefit.py        DR-110 voice mirrors + the same loss approach
  tools/compare.py         ours vs original table (names mapped to DR110*.WAV)
  tools/ab.py              A/B WAVs: original, ours, three times, peak-matched
  docs/superpowers/specs/  this document
```

JUCE, the processor, editor, assets and dist arrive with the app piece. Copy what's needed
from `defbox55/` (designer's call: keeps the first build fast and the diff about sound
only).

### Engine interface

- `Engine::prepare(sampleRate)`: allocates nothing on the audio path; runs `calibrate()`
  for every voice.
- `Engine::trigger(uint8_t mask, int offset)`: bits BD, SD, CH, OH, CY, CP, AC. Bits set in
  the same call fire on the same sample, like the CPU firing several lines on one step.
  AC fires the accent envelope only.
- `Engine::setControls(balance, accent, volume)`: each 0..1, smoothed.
- `Engine::process(float* main, float* const own[4], int n)`: four separate outputs,
  **BD, SD, CP and Metals**, ready for the routing piece. `own` may be null in this piece.
  - CH, OH and CY share one Metals output, because on the original they share one
    non-linear VCA (Q7) whose output can't be split per voice. This is the user's choice
    (2026-11-28), to stay true to the circuit, including the CH+OH interaction.
  - The cost: open and closed hats can't go to different DAW channels.
- Piece 2 adds the sequencer, which calls `trigger()` at step offsets as Def Box 55's
  Engine does.

### Digital sources

- **Oscillators:** four band-limited square waves (polyBLEP, or equivalent), starting
  phases fixed (designer's call: deterministic renders).
  - Default periods are the circuit-description values (0.88/1.26/3.28/2.25 ms).
  - Each period is a fit parameter, limited to ±8% so it can reach the check-point
    values.
  - They run continuously, as the real ones do. A hit samples them wherever they are.
- **Noise register:** the exact 18-bit shift register, taps Q18 XOR Q13, at 80 kHz.
  - The seed is a fixed non-zero state that lies on a 32,767-cycle (never the 7-cycle).
  - The 80 kHz clock is a fit parameter (RC oscillator; ±10%).
  - Its output is a step signal; band-limit each step (BLEP) so that at 44.1 kHz the
    80 kHz clock doesn't alias.
  - The bit sequence must be identical at every host sample rate.
- One `Sources` instance feeds all voices that use it: CH/OH/CY through the BPFs, and SD
  and CP noise. So CH and OH on the same step are correlated, as on the real unit.

### Voice models (fitted constants in brackets)

Each voice returns up to 5 parts. `calibrate()` normalises each part offline at the
current rate, as in Def Box 55, and **part 0 is the trigger thump** where the circuit has
one (BD, SD).

- **BD:** part 0 is the thump (1 ms pulse through the C44/R68 shaping and C46 coupling,
  with its swing-back). Part 1 is a damped resonator [pitch, decay, pitch drop if the
  recording shows one, drive], excited by the shaped pulse.
- **SD:** part 0 is the thump. Part 1 is a tone resonator near 250 Hz [pitch, decay,
  level]. Part 2 is noise × CP13-shaped envelope × swing-VCA curve, through the
  C32/C33/C37 filtering [two corners, envelope τ, level].
- **CH / OH / CY short:**
  - One shared VCA (Q7) sums the CH, OH and CY-short envelopes and multiplies the IC5a
    signal [VCA curve, three envelope τs].
  - Then the C22/C24 high-pass [corner].
  - CH discharges OH's envelope through the Q4 path while CH's envelope is above Q4's
    threshold [threshold, discharge τ].
  - Check each onset-to-peak time against the recording. With 1 ms RMS windows, CH peaks
    at about 5 ms, OH and CY at about 4-5 ms, and BD at about 9 ms: not on sample 0.
    - The circuit as drawn (a 1 ms pulse charging through 220 Ω, a 7.2 kHz BPF with
      Q ≈ 6) settles in well under 1 ms, so nothing in the drawing explains this.
    - Possible causes: the CPU holding the line longer than the drawn 1 ms, the VCA's
      swing behaviour, or the noise's own fluctuation in the first ms.
    - So every metal voice gets an **attack time-constant as a fit parameter** (0-6 ms,
      designer's call), and the loss weights onset-to-peak. The DR-55 lesson applies.
- **CY long:** the IC5b signal × the long envelope through the Q6 follower's two-stage
  RC (C18 then C21) [τ1, τ2, level against the short part].
- **CP:**
  - Noise through the Q24 band-pass [centre, Q].
  - Gated by a burst envelope (fast charge, short τ, retriggered by CPI pulses) plus a
    tail envelope (CPII) [burst τ, tail τ, tail level, pulse times, number of pulses].
  - Pulse times start from the recording's 0 / 10.7 / 21.7 ms.
- **Balance / accent / volume:** the formulas follow the output-stage description.
  - Balance: equal-power is wrong for a pot crossfade, so use the pot's actual linear
    divider law. The clap skips the balance.
  - Accent gain: `1 + k * env(t)`, where `env` is the CP14 envelope and `k` comes from the
    knob, reaching 2 at max (3x).
  - Volume: A-taper squared law, as in Def Box 55.
  - The soft knee above 0.8 is copied from Def Box 55's `Output`.

### Level balance between voices

The recordings can't set it. Start from the circuit: each voice's output resistor into
the mix node (R85 5.6 k SD, R86 15 k BD, R88 5.6 k / R89 10 k metals, R121 33 k clap) and
each part's check-point voltage. Then render a short pattern (BD/SD/hats/clap, with a
cymbal and an accented step) at three candidate balances and **let the user choose by
ear**. That is how Def Box 55's rim level was chosen.

### Fitting (tools/voicefit.py)

- A Python mirror of each C++ voice: the same noise register, oscillators, filters and
  normalisation, sample for sample.
- Fit with differential evolution. The loss is the one that worked for Def Box 55:
  - 1/3-octave spectrum, plus -20/-40 dB decay and spectral centroid.
  - Band envelopes over the first 80 ms.
  - 0.5-1 ms windows over the attack, and onset-to-peak time.
  - For the clap: burst times and burst-to-tail balance.
- Pin each pitched part (BD ring, SD tone) to the recording ±4%. Pin oscillator periods
  and the noise clock to their stated ranges.
- Accumulate loss terms with `+=`.
- Port the numbers to C++, then confirm the C++ render matches the Python mirror sample
  for sample.

### Verification

`engine_tests` (all must pass; delete old exes before claiming a pass):

- **Noise register:**
  - The first 64 bits from the seed match a hand-computed reference.
  - The period is 32,767 steps.
  - The bit sequence is the same at 44.1, 48 and 96 kHz.
- **Oscillators:** each fundamental, measured from a render, within 1% of its configured
  period. There is no audible aliasing: in an **oscillators-only** render (noise off) at
  44.1 kHz, energy in the 0-20 kHz band that isn't a partial of the four oscillators stays
  below -60 dB of the peak.
- **Each voice:**
  - Fires, has a finite level, and decays with a smoothed (5 ms RMS) -20 dB time inside
    the check-point-derived bounds.
  - Onset-to-peak is within ±1 ms of the recording.
  - Holds at 44.1, 48 and 96 kHz.
- **Choke:**
  - CH 50 ms after OH ends the OH tail within the CH decay time.
  - CH + OH together are louder than CH alone and shorter than OH alone.
- **CY:** two-stage decay; the -40 dB time is within bounds and longer than the -20 dB
  time by the long part.
- **CP:** the first three burst peaks are within ±1 ms of 0, 10.7 and 21.7 ms after onset.
- **Output:**
  - Balance fully one way silences the other group, and never affects the clap.
  - Accent at max gives about 3x peak on a CH hit, and also on a clap.
  - The ACCENT knob doesn't change unaccented hits.
  - An accented OH settles back to the unaccented level by about 300 ms.
  - Volume 0 is silence.
- **Real-time and independence:** no allocation in `process` (as in Def Box 55's checks);
  `process` is block-size invariant.
- **Renders:** writes `build/renders/{bd,sd,ch,oh,cy,cp}.wav` at full scale.

Then:

- `compare.py` prints an ours-vs-original table per voice (decay, centroid, onset-to-peak,
  band errors).
- `ab.py` writes the A/B WAVs.
- **Done = the user has accepted every voice by ear** and chosen the inter-voice balance.
  Merging follows the usual "Merge it" rule.

## Calls made by the designer (open to correction)

- Plugin code `D110`.
- No JUCE in this piece. CMake builds only the engine and tests; the app comes with
  piece 2 or 3.
- Separate outputs (BD, SD, CP, Metals) are in the engine interface now, so routing can
  be added later without changing the voices.
- Each metal voice gets a fitted attack time (0-6 ms), because the recordings peak 4-5 ms
  in and the drawn circuit doesn't explain it.
- Accent and clap are read from the schematic: the knob doesn't change unaccented hits,
  and the clap is accented. Correct me if your unit behaves otherwise.
- The noise register's real 0.41 s repeat is copied, not "fixed". If the user hears it
  and dislikes it, that becomes a by-ear departure, recorded like the DR-55 rim's.
- Oscillators start from fixed phases and run continuously.
- Accent is modelled as a decaying gain envelope on the whole mix, not as per-voice
  velocity, because that is what the circuit does.
- The inter-voice level is chosen by the user from A/B/C pattern renders, starting from
  the circuit's mixing resistors.

## Left to the builder

- Confirming the *(reading)* items against the schematic: which sources feed each BPF,
  which check point is which clap envelope, and the CPI/CPII pulse pattern.
- The exact band-limiting method for the oscillators and noise steps, as long as the
  aliasing test passes.
- The swing-VCA curve shape (an exponential or tanh-like transistor law, fitted).
- Filter topologies (biquad / one-pole / TPT) matching the computed corners.
- Fit parameter bounds within the ranges given here.
