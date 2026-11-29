# Def Box 110, piece 3: the app (design)

Date: 2026-11-28. Status: approved by the user 2026-11-28.

Def Box 110 already has its voices (piece 1, circuit-simulated) and its sequencer (piece 2, `Machine` =
`Engine` + `Sequencer` + `Keys`, merged at b1e2404). This piece puts them in front of a person: a
standalone app and a VST3 with a panel that follows the original's controls and layout, MIDI in and
out, saved state, separate outputs and the dist zip. It is Def Box 55's app (`defbox55/src/Plugin*`),
copied and adapted.

## Intent

The user plays and programs it like the original: the LCD grid, SHIFT + number keys for modes, step
and tap write, songs, the four knobs. In a DAW it follows the transport (HOST), plays as a MIDI
sound module (OFF) and sends a MIDI note on every accented step, standing in for the original's
ACC TRIG OUT jack.

## Goals

- Standalone app and VST3, Windows and Linux, built and zipped as Def Box 55 is (`dist`,
  `check_dist.py`, `check_icon.py`, static runtime, licences, README).
- A panel laid out like the photo (`dr110_ref.jpg`), with our own artwork, names and the Def Box
  look (D-DIN, logo with a striped model number, Myrtle decal, credits corner).
- Every key of the original, pressed with the mouse, with the chords the manual needs.
- The LCD drawn from `Machine::display()`.
- Knobs TEMPO, BALANCE, ACCENT, VOLUME; a SEQUENCER INT / HOST / OFF switch (HOST default).
- Five outputs: Main + BD, SD, CP, Metals, each voice switchable MAIN / OWN.
- MIDI in plays the voices; MIDI out sends the accent note.
- The DAW session saves and restores the user's patterns and songs, and the knob and switch settings.

## Non-goals

- MIDI out for every voice or every step (only the accent note; user's choice (a)).
- A pulse on an audio output for the accent (user's choice: MIDI).
- Computer-keyboard play beyond Def Box 55's Space = START, Return = STOP (add when asked).
- Saving the panel's mode, bank or selection; a session reopens in the start state (PATTERN PLAY,
  bank C, pattern 1). Add when asked.
- Extras the original lacks (copy pattern, undo, swing, pattern export).
- macOS.
- New engine optimisation (see Risks).

## Anti-goals

- Anything user-visible saying Boss, Roland, Dr. Rhythm, DR-55 or DR-110 (window title, panel,
  plugin name, MIDI port names, README apart from the agreed inspiration line).
- The original's graphics copied (the photo sets layout and controls only).
- Allocation or locks on the audio thread, including for MIDI out.
- A save that loses the user's patterns, or a newer save format older builds silently mangle.

## Approaches considered

1. **Copy Def Box 55's app and adapt it (chosen).** Same processor/editor split, APVTS, buses,
   state, LookAndFeel, assets, CMake targets and tools. The panel is a thin layer over `Machine`.
2. A shared app library used by both repos. Couples two separate AGPL repos for ~750 lines; a
   change to Def Box 55 would put Def Box 110 at risk. Dropped.
3. A panel from pre-rendered artwork. A second art pipeline, worse at 1.5x display scaling, and
   Def Box 55's drawn panel already works. Dropped.

## Identity (fixed forever once a VST3 ships)

| | |
|---|---|
| Product / window / plugin name | Def Box 110 |
| Vendor (`COMPANY_NAME`) | rommix0 |
| Manufacturer code | `DefB` |
| Plugin code | `D110` (from piece 1) |
| Bundle | `com.defbox.defbox110` |
| CMake target | `DefBox110` |
| Source link (credits) | https://github.com/rommix0/def-box-110 |

## The panel

Layout from the photo, our own drawing (designer's call on exact sizes; Def Box 55's palette and
conventions):

```
+--------------------------------------+---------------------------------------------+
|  [DEF BOX logo]         110 (striped) |  ACC MIDI ·  SEQUENCER [INT|HOST|OFF]       |
|  +--------------------------------+   |                                             |
|  |   1 2 3 ... 16        ▼(12/16) |   |   TEMPO    BALANCE    ACCENT    VOLUME     |
|  | C.HIHAT  o . o . ...           |   |    ( )       ( )        ( )       ( )      |
|  | O.HIHAT                        |   |   slow-fast  5-0-5      0-10      0-10     |
|  | SNARE                          |   |   (BPM readout under TEMPO)                |
|  | BASS                           |   |                                             |
|  | AC/CY/CP (bottom row label)    |   |   OUTPUTS  BD [M|O] SD [M|O] CP [M|O] MET [M|O]
|  | SONG I  MEASURE 000 BANK C RHYTHM 1 MODE PATTERN PLAY |                          |
|  +--------------------------------+   |                                             |
+--------------------------------------+---------------------------------------------+
| [SHIFT]   I·II  SONG PATTERN  SONG STEP TAP  12/16  CLEAR RESET     [START] [STOP] |
|           [A/B/C/D] [1] [2] [3] [4] [5] [6] [7] [8]                  (beat dot)     |
| [ACCENT] [BASS DRUM] [SNARE DRUM] [O.HIHAT] [C.HIHAT] [CYMBAL] [HAND CLAP]          |
|           DOWN <- MEASURE -> UP   ENTER      D.C.                                    |
| [Myrtle] © 2026 Anthony C. Bartman · github.com/rommix0/def-box-110 · AGPLv3 · no warranty |
+---------------------------------------------------------------------------------------+
```

- **LCD:** an LCD-looking panel drawn in code: grid rows CH, OH, SD, BD and the bottom row with
  its label (AC, CY or CP from `Display::bottomRow`), dots for hits, the length marker over step 12
  or 16, the STEP WRITE cursor blinking at about 2 Hz (designer's call), SONG I/II, a three-digit
  seven-segment-style MEASURE, BANK letter, RHYTHM number and the MODE name. The beat dot and the
  once-per-bar flash come from `Display::beatDot` / `barFlash`. Refreshed by a 30 Hz timer
  (designer's call) from `Machine::display()`.
- **Labels** above and below the keys as in the photo (PLAY SONG/PATTERN, WRITE SONG/STEP/TAP,
  12/16, PATTERN CLEAR, MEASURE RESET, I·II, DOWN/UP, ENTER, D.C.), in our own type. Instrument keys
  carry our own icons or plain names (designer's call; the photo's pictograms are not copied).
- **Controls inactive in the current state are dimmed, not hidden** (as in Def Box 55): TEMPO while
  the DAW drives the sequencer; START/STOP only when they do nothing (they still write a note and a
  rest in STEP WRITE under every clock, so: clock OFF outside STEP WRITE, or HOST while the DAW drives).

### Keys and chords

- Each key sends `KeyEvent{down}` on mouse-down and `KeyEvent{up}` on mouse-up, so holds work
  (tap write's hold 7 to erase, MEASURE fast-forward, ACCENT held for an accented live hit).
- **Chords with one mouse (designer's call):**
  - **SHIFT is sticky:** a click lights it and sends SHIFT down; the next other key's release sends
    SHIFT up. Click SHIFT again to cancel. Holding the mouse on SHIFT behaves like a held key.
  - **Right-click (or Ctrl-click) latches any key:** it stays down and lit until clicked again. This
    covers 7 + instrument, ACCENT + instrument and DOWN + UP.
  - Touchscreens can press several keys at once (each touch is its own key) on Windows. The Linux
    build has XInput off (`JUCE_USE_XINPUT=0`), so no multitouch there; right-click latching covers it.
- **Space = START, Return = STOP** when the panel has focus and the keys do something, as in
  Def Box 55; otherwise the DAW keeps those keys.
- **Timing:** the message thread pushes key events into a lock-free single-producer FIFO
  (`juce::AbstractFifo`, room for 256); `processBlock` drains it at offset 0. A tap therefore lands
  up to one audio block late (about 10 ms at 512 samples, 48 kHz); `Keys` rounds taps to the
  nearest step, so this only matters at the edge between two steps. Accepted (designer's call).
- Releasing the mouse outside the key still sends the key up. Closing the editor releases every
  held or latched key, so nothing stays stuck down.

## Parameters (APVTS; IDs fixed once a VST3 ships)

| ID | Name | Range / choices | Default |
|---|---|---|---|
| `tempo` | Tempo | 45-300 BPM, skewed so 120 sits near the middle (designer's call) | 120 |
| `balance` | Balance | 0-1 (0.5 = centre; drums left, metals right as on the panel's 5-0-5) | 0.5 |
| `accent` | Accent | 0-1 | 0.5 |
| `volume` | Volume | 0-1 | 0.8 |
| `seqmode` | Sequencer | INT, HOST, OFF | HOST |
| `out_bd`, `out_sd`, `out_cp`, `out_metals` | BD / SD / CP / Metals Output | MAIN, OWN | MAIN |

TEMPO shows the BPM on the panel (fixes Def Box 55's "BPM is only a tooltip" minor). The DAW
automates all of these; keys are not parameters.

## Audio, buses and routing

- Buses: Main (stereo, mono allowed) + BD, SD, CP, Metals (stereo, disabled by default), exactly as
  Def Box 55's five, accepted in `isBusesLayoutSupported` the same way.
- **OWN takes the voice out of Main** and puts it on its own output, carrying Accent and Volume.
  Balance is a crossfade between the groups in Main, so a voice on its own output ignores it
  (designer's call). If the DAW hasn't enabled that output, the voice stays in Main.
  - **Engine change:** today `Engine::process` keeps every voice in Main and copies to `own`. It
    gains a per-output "own" flag (set from the parameters each block, smoothed or switched at a
    block edge) so an OWN voice is left out of Main.
- `setLatencySamples(machine.latencySamples())` after `prepare` (the resampler's delay) so the DAW
  aligns the audio.

## MIDI in

- Notes play the voices directly at their sample offsets, in every SEQUENCER position, never
  writing to patterns (designer's call: the panel's keys write; MIDI is a sound module, as in
  Def Box 55).
- Map (General MIDI, designer's call): 36 BD, 38 SD, 39 CP, 42 CH, 46 OH, 49 CY. Velocity >= 100
  adds the accent (as Def Box 55). Other notes and note-offs are ignored. Any channel.
- **Engine change:** `Machine::process` gains MIDI hits (offset + hit mask), merged with key events
  and steps in offset order and sent to `Engine::trigger`. Up to 256 per block; extras dropped.
  `Engine::kQueue` (and `Machine`'s fired list, both 64 today, shared with steps and key hits) grows
  to 512 so a MIDI flood can never push out a sequencer step.

## MIDI out: the accent note (ACC TRIG OUT)

- On every accented hit the machine sounds from the sequencer or the panel keys (from
  `Machine::lastHits`, `HAC` set), a note-on at that hit's sample offset: **note 60, velocity 127,
  channel 1**, with a note-off 10 ms later (carried into the next block when it falls past the end).
  Designer's call on note, channel and length.
- Accents from MIDI in are not echoed (the DAW already has that note).
- If a new accent comes before the note-off, the old note is ended first (note-off then note-on at
  the same offset).
- Stopping the transport or switching SEQUENCER sends any pending note-off at once.
- The plugin declares MIDI output (`NEEDS_MIDI_OUTPUT TRUE`); the standalone's audio/MIDI settings
  then offer a MIDI output device. Event order and sample offsets come out exactly as fired; the
  DAW's latency compensation shifts them with the audio.

## State

- `getStateInformation`: the APVTS state plus `memory` = `Machine::toHex()` and `format` = 1.
- `setStateInformation`: `Machine::fromHex(memory)`; on failure the current memory is kept and a
  note goes to the debug log. Then `apvts.replaceState`. A save with a newer `format` than the build
  knows loads the parameters but leaves the memory untouched (designer's call: never mangle it).
- `toHex` / `fromHex` are safe from any thread (piece 2), so no audio suspension is needed.
- The standalone app saves its state between runs (JUCE's standalone does this already).

## Display and threads

- The editor reads `Machine::display()` on its timer. Nothing else crosses threads except the key
  FIFO and parameter atomics.
- The processor exposes to the editor: the display snapshot, "host drives the tempo"
  (`Sequencer::hostDriving`, published as an atomic after each block), and the key FIFO push.

## Build, tools and repo

- Copy from Def Box 55: JUCE 9.0.6 fetch, `juce_add_plugin` block (IS_SYNTH, NEEDS_MIDI_INPUT,
  NEEDS_MIDI_OUTPUT, FORMATS Standalone VST3), `DEFBOX_COPY_VST3`, Linux settings, `dist`,
  `assets/` (logo, decal, fonts, icons redrawn for 110), `licenses/`, `tools/check_dist.py`,
  `tools/check_icon.py`, `tools/third_party_notices.py`, `cmake/vst3_exports.map`.
- `tests/processor_smoke.cpp`, adapted: the real processor with a fake DAW transport, MIDI in,
  MIDI out timing, routing, key events through the FIFO, state round trip including a load before
  `prepareToPlay`.
- README in Def Box 55's form: inspired by the original (the agreed line), no-affiliation note,
  `docs/images/panel.png` from a PrintWindow screenshot.

## Testing and done

- Engine changes (MIDI hits in `Machine`, OWN removed from Main) test-first in `engine_tests`.
- `processor_smoke` covers the processor; `check_dist`, `check_icon` pass on Windows and Linux.
- The GUI can't be driven from here: layout checked by screenshot, logic by `processor_smoke`.
- **Done = the user has tried it** in the standalone app and in their DAW (FL Studio): keys and
  chords, LCD, HOST / INT / OFF, MIDI in, the accent note out, separate outputs, save and reload.
  The panel's look is the user's call from screenshots before that.

## Risks

- **CPU:** the circuit voices render about 1.4x faster than real time with every voice sounding at
  once (piece 1's measured worst case), so the plugin can use most of one core at its busiest.
  Small DAW buffers may crackle. This piece measures it in the standalone and reports; the known
  follow-up is pre-solving the linear part of the circuits (piece 1, "not done", worth maybe 2-3x).
  - **Measured in this piece** (the processor, 48 kHz, 512-sample blocks, reference PC): every voice
    once with the tails decaying 4.0x real time; **preset C1 playing 0.80x**; every voice retriggered
    every 250 ms 0.58x. Patterns that keep the metals sounding (hi-hats on every eighth plus a cymbal)
    keep that block awake, so they run below real time. The app crackles on them until the engine is
    faster: the next piece, before the user's DAW try-out.
- **Sticky SHIFT / latching** is our invention for a mouse; the user may want it different once they
  try it.

## Left to the builder

Exact panel geometry and colours (checked by screenshot), icon artwork, how the editor's key
components are structured, smoothing of the routing switch, FIFO size details.

## Calls made during the build

- `Machine::mode()` added (audio thread only), so the processor can tell STEP WRITE without reading
  the display handoff, which takes a mutex.
- `PanelKeys` lives in `src/engine/PanelKeys.h` and the MIDI helpers in `src/engine/Midi.h`, plain C++,
  tested in `engine_tests` (`pk_*`, `ao_*`, `midi_*`).
- The editor's tests drive `DefBoxEditor::keyDown` / `keyUp`, which the keys' mouse handlers call; the
  right- / Ctrl-click mapping itself is checked by hand.
- The CPU figures are reported by `processor_smoke`, not pass/fail; only piece 1's case is guarded
  (at least 1.2x), so a slowdown still fails the test.
- The small icon is drawn on a 32-unit canvas: JUCE picks the 16 px frame by the drawing's extent.
- The build can reuse an existing JUCE 9.0.6 checkout (`-DFETCHCONTENT_SOURCE_DIR_JUCE=...`);
  `tools/third_party_notices.py` then takes it from `JUCE_SRC`.
