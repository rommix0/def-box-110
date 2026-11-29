# Def Box 110, piece 2: the sequencer (design)

Status: approved by the user, 2026-11-28 (with the clock switch made explicit).

## Intent

Piece 1 built the voicing board: six circuit-simulated voices, accepted by ear. This piece adds the
part that plays them: the original's sequencer, rebuilt from its owner's manual because the CPU's
mask-ROM firmware isn't available. When it's done, the engine can be driven exactly as the real unit
is, key press by key press, and the panel piece (piece 3) only has to draw keys and an LCD and forward
presses.

The source is the owner's manual (`DR-110/DR110_OM_BOSS_EN_text.pdf`, outside the repo) and the panel
photo (`dr110_ref.jpg`). Where the manual is silent, this document makes a call and says so.

## Goals

- Pattern memory, step write, tap write, pattern clear, 12/16-step patterns, songs, as the manual
  describes them.
- 16 preset patterns of our own in banks C and D, judged by the user's ears from WAV renders.
- INT / HOST / OFF clocking, carried over from Def Box 55 (the user tested it in FL Studio).
- Everything tested; each manual procedure becomes a test written as the key presses the manual lists.

## Non-goals (this piece)

- The JUCE app, panel, MIDI, parameters, DAW state plumbing, dist. (Piece 3.)
- ACC TRIG OUT. It belongs with output routing in piece 3. The sequencer already knows which steps
  are accented, so nothing here blocks it.
- Copying the original's 16 factory patterns (user's call: our own presets).
- Features the original lacks (copy pattern, undo, swing). Def Box 55 added CLEAR/RESET on request;
  extras like that wait for the user to ask.

## Anti-goals

- Songs or patterns that drift against a DAW's bar lines.
- Any preset transcribed from the manual's charts, or any user-visible original name.
- Allocation or locks on the audio thread.

## Approaches considered

1. **Two layers (chosen by the user).** A core holding patterns and songs, running the clock and host
   sync, with plain operations; above it a keys layer that turns key presses into those operations
   exactly as the manual describes. The panel forwards key presses; MIDI, saving and later extras use
   the core directly.
2. Keys only: the engine accepts nothing but key presses. Most literal and smallest, but loading a
   save or a DAW starting playback would have to pretend to be key presses.
3. Operations only: the panel invents its own editing. Breaks the rule that the panel follows the
   original's controls. Dropped.

## What the original does (from the manual)

### Keys

From the panel photo and the manual:

| Key | Plain | With SHIFT | In SONG WRITE |
|---|---|---|---|
| BANK (A/B/C/D) | next bank A→B→C→D→A | toggle song I / II | |
| 1 | pattern 1 | SONG PLAY mode | |
| 2 | pattern 2 | PATTERN PLAY mode | |
| 3 | pattern 3 | SONG WRITE mode | |
| 4 | pattern 4 | STEP WRITE mode | |
| 5 | pattern 5 | TAP WRITE mode | |
| 6 | pattern 6 | 12/16 toggle (step write) | |
| 7 | pattern 7 | PATTERN CLEAR (step write) | |
| 8 | pattern 8 | MEASURE RESET (to measure 1) | |
| START / STOP | start / stop; in step write: write a note / a rest | | |
| ACCENT | accent row / accented live hit | | |
| BASS DRUM | | | MEASURE DOWN |
| SNARE DRUM | | | MEASURE UP |
| O.HIHAT | | | ENTER |
| C.HIHAT | | | D.C. |
| CYMBAL, HAND CLAP | | | |

### Memory

- 32 patterns: banks A-D x 8. A and B (16) are the user's; C and D (16) are presets that can't be
  erased or overwritten.
- A pattern has 16 steps, or 12 for triplets, and 7 rows: CH, OH, SD, BD, AC, CY, CP. A step's
  data is one byte of the engine's trigger lines (`Hit`: HBD HSD HCH HOH HCY HCP HAC), so CH+OH on
  one step gives the accented closed hat that piece 1 already makes.
- 2 songs (I, II), each up to 128 measures, each measure one pattern, with one D.C. mark.
- Tempo 45-300 BPM (quarter note).

### Modes

PATTERN PLAY, STEP WRITE, TAP WRITE, SONG WRITE, SONG PLAY. The manual says to change modes only
while stopped.

## Design

### Layer 1: the core (`Sequencer`, `src/engine/Sequencer.h/.cpp`)

Plain C++, no JUCE, no allocation after construction.

- **Memory:** `Pattern { std::array<uint8_t,16> steps; uint8_t length; }` x 32 (index = bank*8 +
  number), presets in C/D come from a const table. `Song { std::array<uint8_t,128> measures; int dc; }`
  x 2, where a measure holds a pattern index or "empty", and `dc` is the last measure or -1.
- **Operations** (all refuse writes to C/D and return false):
  `setStep(pattern, step, hitBit, on)`, `clearRow(pattern, hitBit)`, `clearPattern(pattern)`,
  `setLength(pattern, 12|16)`, `setMeasure(song, measure, pattern)`, `setDc(song, measure)`.
- **Playback:** `start()`, `stop()`, `selectPattern(p)`, `selectSong(s)`, `setSongPosition(measure)`,
  `setTempo(bpm)`, `setClock(Int|Host|Off)`.
  `process(n, HostTime*, StepEvent* out, int maxOut)` fires steps at sample offsets, carried over from
  Def Box 55's sequencer: the clock runs on absolute sample times so block size never matters, and
  host sync keeps "next step not yet played" while the DAW plays continuously, re-deriving only after
  a jump, with loop wraps inside a block taken from the host's loop points.
- **Clock switch (user's call):** `setClock()` switches between INT, HOST and OFF at any time,
  including while playing, as Def Box 55's SEQUENCER switch does (the panel piece will show it as a
  switch). HOST is the default, as in Def Box 55. With no host (`HostTime*` null, as in the standalone
  app), HOST behaves like INT.
  Switching while playing (designer's call): playback on the old clock stops at once. In HOST, if the
  DAW is playing, the sequencer then follows it from its current position, re-derived as after a jump.
  INT waits for START. OFF stays silent. Edits, mode and selection are untouched by a switch.
- **Timing (designer's call):** every pattern fills one bar of four quarter notes. A 16-step pattern
  steps in 16ths, a 12-step pattern in eighth-note triplets (as Def Box 55's 12-step rhythms do). The
  manual says the original's triplet patterns run at a slightly different tempo, so songs that mix the
  two drift; here they don't, because in a DAW a steady bar matters more. In HOST mode bar k of the
  song position is song measure k (wrapped at D.C.), so the DAW's bar lines and the song's measures
  agree. The DAW's time signature is ignored: a bar is four quarter notes.
- **Pattern changes:** selecting a pattern while running takes effect at the end of the current bar
  (designer's call; the manual only says to wait for the pattern to finish).
- **Songs:** SONG PLAY starts at the song's current measure. After the D.C. measure it continues from
  measure 1. With no D.C. it plays to measure 128 and stops. Measures never written play as an empty
  16-step bar (designer's call; the manual suggests writing rest measures after the last one, which
  fits). Editing a pattern changes every song measure that uses it.
- **Tempo light:** the beat dot blinks at the tempo even while stopped (manual), so the core exposes
  the beat phase in INT mode whether running or not.
- **Save:** `toHex()` / `fromHex()` of banks A/B (steps and lengths) and both songs (measures and
  D.C.), with a version prefix. Bad input returns false and leaves memory untouched. Presets aren't
  saved. Selection, mode and position aren't saved (designer's call: the original's backup keeps
  written data).

### Layer 2: the keys (`Keys`, `src/engine/Keys.h/.cpp`)

Turns presses and releases into core operations, with the manual's procedures as its specification.
It runs on the audio thread: presses arrive as events with sample offsets, in order, inside
`process()`, the way Def Box 55's START/STOP requests did. It knows hold times, which it needs for two
held-key functions.

Behaviour, with the designer's calls marked:

- **Mode keys** (SHIFT+1..5) work only while stopped; pressed while running they're ignored
  (designer's call, from the manual's "change the modes while rhythm is not playing").
- **Selecting a pattern:** BANK steps A→B→C→D, a number key picks the pattern in the shown bank.
  Stopped: immediate. Running: at the end of the bar.
- **STEP WRITE** (stopped; START/STOP don't start the clock here):
  - An instrument key (or ACCENT) selects the row and puts the cursor at step 1 (designer's call; Def
    Box 55 does the same). The key also sounds its voice (designer's call; ACCENT alone sounds nothing).
  - START writes a dot at the cursor, STOP clears it (designer's call: the manual's chart says
    "no mark: press STOP", and Def Box 55 works this way); both move the cursor on one step, wrapping
    after step 16 (or 12).
  - SHIFT+7 clears the whole pattern. SHIFT+6 toggles 12/16 for the pattern. Steps 13-16 are kept
    while a pattern is 12 steps long, unplayed (designer's call).
  - On a C/D preset, writes, clear and 12/16 do nothing; the cursor still moves.
- **TAP WRITE:** START plays the pattern looping. An instrument key sounds at once and writes a dot at
  the nearest step (designer's call: round to nearest). A tap rounded forward to the step about to
  play doesn't also fire that step on this pass, so it isn't heard twice (designer's call). ACCENT
  writes an AC dot; ACCENT held while tapping another key gives an accented live hit and writes both.
  Holding 7 together with an instrument key erases that row's dots as the playhead passes them, for
  as long as both are held (designer's call for the manual's "press for a few seconds while holding
  7"). Writes to C/D presets are refused; the taps still sound.
- **PATTERN PLAY:** START/STOP. Instrument keys play live (ACCENT held = accented), also while running.
- **SONG WRITE:**
  - SHIFT+BANK toggles song I/II (stopped). SHIFT+8 sets the song position to measure 1.
  - START plays the selected pattern looping, so the user hears what ENTER will write (designer's call
    for "the selected Rhythm Pattern is now shown in the Display and plays").
  - ENTER (O.HIHAT) writes the selected pattern into the current measure and moves to the next; at
    measure 128 it writes and stays.
  - D.C. (C.HIHAT) puts the D.C. mark on the current measure, replacing any earlier one; ENTER then
    writes that measure's pattern as usual (the manual's order: D.C., then ENTER).
  - MEASURE UP (SNARE) / DOWN (BASS) move one measure. Both held: forward continuously, about 10
    measures a second (designer's call); there's no fast way back, as in the manual.
  - In this mode those four keys don't sound voices; CYMBAL, HAND CLAP and ACCENT do nothing
    (designer's call).
- **SONG PLAY:** SHIFT+BANK toggles I/II and SHIFT+8 resets to measure 1 (stopped). START plays from
  the song position (which SONG WRITE's MEASURE keys can set, as the manual describes). Instrument
  keys play live.
- **Song position:** one per song. After STOP it stays on the measure that was playing, so START
  continues from there (the manual always presses MEASURE RESET before START, which suggests the
  position doesn't reset by itself). After the automatic stop past measure 128 it returns to measure 1.
  (Designer's call.)
- **Number keys in TAP WRITE while running:** they select a pattern on release, and only if no
  instrument key was pressed while they were held, so holding 7 to erase a row never switches pattern
  (designer's call).
- **HOST clock** (designer's calls):
  - The DAW's transport takes the place of START/STOP: while it plays, every mode that START would
    run (PATTERN PLAY, TAP WRITE, SONG WRITE's looping pattern, SONG PLAY) runs on the DAW's position.
    STEP WRITE stays silent, as in Def Box 55. START and STOP keys are ignored.
  - "Stopped" means the DAW's transport is stopped. Mode keys, the song toggle and MEASURE RESET also
    work while the DAW plays (the user can't stop the sequencer without stopping the DAW); the new mode
    takes over at the next bar line.
  - SONG PLAY maps bars absolutely: DAW bar 1 is song measure 1, wrapped at D.C., so a song lines up
    with the DAW's timeline wherever playback starts. The song position keys don't apply under HOST.
    With no D.C., bars past measure 128 are silent.
- **OFF clock:** the sequencer never runs; keys still edit and play live.

### The display model (`Keys::display()`)

A plain struct the panel piece will draw, matching the LCD in the photo:

- Grid rows CH, OH, SD, BD and the shared bottom row. The bottom row shows AC, except in STEP WRITE
  where it shows whichever of AC / CY / CP was last selected (manual).
- The pattern shown: the selected one, or in SONG PLAY the one playing.
- The step-write cursor (blinking dot) and its row.
- The length marker over step 16 or 12.
- Song I/II, the measure number (three digits, 000 outside the song modes as in the photo), bank,
  pattern number, mode name.
- Beat dot state, and a flag for the once-per-bar flash while playing (manual).

### Putting it together (`Machine`, `src/engine/Machine.h/.cpp`)

Owns `Engine` (piece 1), `Sequencer` and `Keys`.
`process(main, own, n, const KeyEvent* keys, int nKeys, const HostTime* host)` applies key events in
offset order, runs the sequencer, and sends every fired step and live hit to `Engine::trigger()` at
its offset. `HostTime` is carried over from Def Box 55. Engine controls (balance, accent, volume) pass
through.

**Threads (designer's call):** `Sequencer` and `Keys` are single-threaded and touched only on the audio
thread. `Machine` gives other threads a safe handoff, so piece 3 doesn't have to change these
interfaces:
- After each block it publishes a copy of the display model and of the saveable memory into a
  double buffer swapped with an atomic index; `display()` and `toHex()` read the published copy from
  any thread.
- `fromHex()` parses on the calling thread into a staged copy and sets an atomic flag; the next
  `process()` swaps it in. No locks or allocation on the audio thread.

### Presets (`src/engine/Presets.cpp`)

16 of our own, written as readable text charts (`"x...x...x...x..."` per row) so they're easy to adjust
by ear. Each has an internal name and a render tempo. Proposed set (designer's call; the user's ears
decide each one):

| C | | D | |
|---|---|---|---|
| 1 | Rock | 1 | Bossa nova |
| 2 | Rock 2 | 2 | Samba |
| 3 | Disco | 3 | Reggae |
| 4 | Funk | 4 | Shuffle (12-step) |
| 5 | Electro pop | 5 | Slow rock (12-step) |
| 6 | Ballad | 6 | Swing |
| 7 | New wave | 7 | March |
| 8 | Fill-in | 8 | Fill-in 2 |

Between them they use every row, including cymbal, clap, accent, and CH+OH on one step.

**Listening:** a render tool writes each preset, four bars at its tempo, to `build/ab/presets/`
(git-ignored, as the WAVs are). The user listens and asks for changes; the loop repeats until they
accept the set.

## Verification

- Each manual procedure as a key-press test: the step-write example, pattern clear, 12/16, tap write
  with the hold-to-erase, song write with ENTER and D.C., song play looping at D.C., stopping after
  128, MEASURE UP/DOWN and both held, MEASURE RESET.
- Presets are read-only through both layers.
- Pattern changes land on the bar line; 12- and 16-step bars are equally long.
- The clock switch: INT → HOST → OFF → INT in every order, while stopped and while playing, in each
  mode; no stuck notes, no double steps, and HOST picks up the DAW's position on the next step.
- Host sync: Def Box 55's tests carried over (continuous play, jumps, loop wraps, drifting position),
  plus song measures following DAW bars.
- Block-size invariance: the same key events and audio in blocks of 1, 64 and 512 give the same output.
- No allocation in `Machine::process()`.
- Save round trip; a bad or truncated string leaves memory untouched.
- The display model in each mode matches what the manual shows.
- The presets: by ear, from the renders.

## Calls made during the build (2026-11-28)

- **Display and save handoff:** a triple buffer rather than a double buffer: the lock-free form in which the
  reader never sees a half-written copy.
- **Taps:** a tap writes at the nearest step and leaves only its own hits out of that step's next firing this
  bar, so it is heard once and the step's other instruments still play. A tap that rounds past the last step
  lands on step 1 of the next bar and may sound twice there (rare; left as is).
- **Song position** can move while SONG WRITE loops the selected pattern (ENTER works while it plays); it is
  fixed only while a song plays on the own clock. Under HOST the song toggle applies from the next bar.
- **HOST losing its position mid-play** (an invalid block): the sequencer carries on on its own clock, at the
  tempo knob's BPM, from the same place in the bar, and picks the DAW up again on the next valid block without
  playing a step twice.
- **STEP WRITE** starts on the BD row.
- **Presets accepted by ear** (user, 2026-11-28: "They're fine"), as first written.
- **Bank and number keys:** BANK changes only the bank shown; the selection changes when a number key is pressed.

## Left to the builder

- Internal structure of the classes beyond the interfaces named here; the exact `KeyEvent` and
  display struct layouts.
- The render tool's form (a test that writes files, or a small tool target).
- The hex save layout, inside the rules above.
