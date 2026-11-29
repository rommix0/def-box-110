# Sequencer Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The original's sequencer, rebuilt from its manual as two layers (core + keys) on top of piece 1's
engine, with 16 presets of our own rendered for the user's ears.

**Architecture:** `Sequencer` (core: memory, operations, INT/HOST/OFF clock, songs) knows nothing about keys.
`Keys` turns key presses into core operations as the manual describes and builds the display model.
`Machine` owns `Engine` + `Sequencer` + `Keys`, applies key events at their sample offsets, sends steps and
live hits to `Engine::trigger()`, and gives other threads a lock-free handoff for the display and saves.

**Tech Stack:** C++20, CMake, MSVC; no JUCE. Tests in the project's own CHECK/TEST harness.

**Spec:** `docs/superpowers/specs/2026-11-28-sequencer-design.md` (approved). Def Box 55's sequencer
(`../defbox55/src/engine/Sequencer.cpp`, its sync tests in `../defbox55/tests/engine_tests.cpp:249-420, 859-960`)
is the source for the clock and host sync carried over.

## Global Constraints

- Branch `sequencer` (exists; the approved spec is committed on it). Merge only when the user says "Merge it".
- No JUCE. No allocation and no locks in `Machine::process()` and everything it calls.
- Never "Boss", "Roland", "Dr. Rhythm", "DR-55" or "DR-110" in anything user-visible; preset names are ours.
- No preset transcribed from the manual's charts; every preset is written fresh.
- Reference material (manual, photo) stays outside the repo.
- Keep each file's line endings (check with `file`; edit with the Edit tool or a byte-preserving script).
- Tempo 45-300 BPM (quarter note). Every pattern fills one bar of four quarter notes: 16 steps = 16ths,
  12 steps = eighth-note triplets.
- Banks A, B = patterns 0-15 (user); C, D = patterns 16-31 (presets, read-only). Pattern index = bank*8 + number-1.
- Songs: 2 (I = 0, II = 1), 128 measures each, one D.C. mark.
- Build: `rm -f build/Release/engine_tests.exe && cmake --build build --config Release --target engine_tests -- -m`
  (delete the exe first: a failed build leaves the old one). Piece-2 tests: `build/Release/engine_tests.exe sq_`.
  The full suite (about 15 min, run in the background) runs at the end of each task.

## Review Focus

1. Tempo knob turned while running (INT): no step doubled or skipped, the next step moves to the new period.
   Test `sq_int_tempo_change_no_double` (Task 2).
2. The playing pattern's length changed or a shorter pattern loaded mid-bar: the step index never reads past
   the pattern's length and the bar still ends on time. Test `sq_int_length_change_mid_bar` (Task 2).
3. A key event at the same sample as a step (a tap exactly on the step, STOP on a step): key events apply
   before the step at that offset, the same in every block size. Test `sq_machine_key_on_step_order` (Task 6).
4. The DAW stops reporting a valid position or tempo mid-play: HOST falls back to INT behaviour without a
   double step, and picks the DAW back up on the next valid block. Test `sq_host_invalid_midplay` (Task 3).
5. A save loaded while playing (shorter pattern, song with a D.C. past its written measures): playback
   continues on the new data at the next step without a crash. Test `sq_machine_load_while_playing` (Task 6).

---

### Task 1: Core memory, operations and save format

**Files:**
- Create: `tests/harness.h` (the TEST/CHECK/CHECK_NEAR macros, registry, `g_buildDir` and the allocation
  counter `g_news`, moved out of `tests/engine_tests.cpp`; `inline` globals so two translation units share them.
  The replaced `operator new`/`delete` stay defined once, in `engine_tests.cpp`.)
- Modify: `tests/engine_tests.cpp` (include `harness.h`, keep `main` and everything else)
- Create: `tests/sequencer_tests.cpp`
- Modify: `CMakeLists.txt` (`add_executable(engine_tests tests/engine_tests.cpp tests/sequencer_tests.cpp)`)
- Create: `src/engine/Sequencer.h`, `src/engine/Sequencer.cpp`

**Interfaces:**
- Consumes: `Hit` bits from `Engine.h` (HBD 1, HSD 2, HCH 4, HOH 8, HCY 16, HCP 32, HAC 64).
- Produces (in `Sequencer.h`, namespace `defbox`):

```cpp
constexpr int kPatterns = 32, kUserPatterns = 16, kSongs = 2, kMeasures = 128;
constexpr uint8_t kEmptyMeasure = 0xFF;
struct Pattern { std::array<uint8_t, 16> steps{}; uint8_t length = 16; };   // steps hold Hit bits
struct Song { std::array<uint8_t, kMeasures> measures; int dc = -1; Song() { measures.fill(kEmptyMeasure); } };
struct Memory { std::array<Pattern, kUserPatterns> user{}; std::array<Song, kSongs> songs{}; }; // what is saved
std::string memoryToHex(const Memory& m);
bool memoryFromHex(const std::string& hex, Memory& out);   // false: `out` untouched

class Sequencer {
public:
    Sequencer();                                    // A/B empty, songs empty, C/D from the preset table
    static bool isPreset(int p) { return p >= kUserPatterns; }
    const Pattern& pattern(int p) const;
    const Song& song(int s) const;
    const Memory& memory() const;
    void loadMemory(const Memory& m);               // replaces A/B and songs; presets untouched
    // All return false and change nothing for a preset or an out-of-range argument.
    bool setStep(int p, int step, uint8_t hit, bool on);
    bool clearRow(int p, uint8_t hit);
    bool clearPattern(int p);                       // steps cleared, length back to 16 (manual: the mark returns to 16)
    bool setLength(int p, int len);                 // 12 or 16; steps 13-16 kept
    bool setMeasure(int s, int m, int p);           // p = pattern index or kEmptyMeasure
    bool setDc(int s, int m);                       // m = -1 clears the mark
};
```

Presets: until Task 7, C/D come from a placeholder table of 16 empty patterns in `src/engine/Presets.cpp`
with `const Pattern& presetPattern(int i)` (i = 0-15) declared in `src/engine/Presets.h`.

- [ ] **Step 1: Move the harness to `tests/harness.h`, add `tests/sequencer_tests.cpp` with one test
  `sq_harness_runs`, update CMake; build and run `engine_tests.exe sq_`.**
  Expected: `ok   sq_harness_runs` / `ALL PASS (1 tests)`.

- [ ] **Step 2: Write the failing tests**

```cpp
TEST(sq_mem_write_ops)
{
    Sequencer s;
    CHECK(s.setStep(0, 4, HSD, true) && s.pattern(0).steps[4] == HSD, "write");
    CHECK(s.setStep(0, 4, HAC, true) && s.pattern(0).steps[4] == (HSD | HAC), "rows are bits");
    CHECK(s.clearRow(0, HSD) && s.pattern(0).steps[4] == HAC, "clear one row");
    CHECK(s.setLength(0, 12) && s.pattern(0).length == 12, "12 steps");
    CHECK(!s.setLength(0, 13), "only 12 or 16");
    s.setStep(0, 14, HBD, true);
    CHECK(s.clearPattern(0) && s.pattern(0).steps == std::array<uint8_t,16>{} && s.pattern(0).length == 16, "clear");
    CHECK(!s.setStep(0, 16, HBD, true) && !s.setStep(32, 0, HBD, true), "range");
}
TEST(sq_mem_presets_read_only)
{
    Sequencer s;
    const Pattern before = s.pattern(16);
    CHECK(!s.setStep(16, 0, HBD, true) && !s.clearRow(31, HCH) && !s.clearPattern(20) && !s.setLength(16, 12), "refused");
    CHECK(s.pattern(16).steps == before.steps, "unchanged");
}
TEST(sq_mem_song_ops)
{
    Sequencer s;
    CHECK(s.song(0).measures[0] == kEmptyMeasure && s.song(0).dc == -1, "empty song");
    CHECK(s.setMeasure(0, 0, 17) && s.song(0).measures[0] == 17, "presets may be used in songs");
    CHECK(s.setDc(0, 3) && s.setDc(0, 1) && s.song(0).dc == 1, "one D.C.: the last one set wins");
    CHECK(!s.setMeasure(0, 128, 0) && !s.setMeasure(2, 0, 0) && !s.setDc(0, 128), "range");
}
TEST(sq_mem_save_round_trip)
{
    Sequencer a; a.setStep(3, 5, HCP | HAC, true); a.setLength(9, 12); a.setMeasure(1, 127, 30); a.setDc(1, 127);
    Memory m; CHECK(memoryFromHex(memoryToHex(a.memory()), m), "parses");
    Sequencer b; b.loadMemory(m);
    CHECK(memoryToHex(b.memory()) == memoryToHex(a.memory()), "round trip");
}
TEST(sq_mem_save_bad_input)
{
    Sequencer a; a.setStep(0, 0, HBD, true);
    const std::string hex = memoryToHex(a.memory());
    Memory m; m.user[0].steps[1] = HSD;
    for (const std::string& bad : { std::string(), hex.substr(0, hex.size() - 1), hex.substr(0, 2) + "zz" + hex.substr(4),
                                    "ff" + hex.substr(2) /* wrong version */ })
        CHECK(!memoryFromHex(bad, m) && m.user[0].steps[1] == HSD, "rejected, untouched");
}
```

Plus one case per field rule in Step 4 (a length of 13, a step byte with bit 7 set, measure 0x20, D.C. 128),
each built by `memoryToHex` of a valid memory and then patching that field's two hex characters at the offset
the builder's layout puts it.

- [ ] **Step 3: Run `engine_tests.exe sq_mem`.** Expected: build fails (no `Sequencer.h`), then once headers
  exist, FAIL lines for each test.

- [ ] **Step 4: Implement the interfaces above.** The hex layout is the builder's: a version prefix (the
  first two hex characters, `01`), then
  every user pattern's 16 steps and length, then each song's 128 measures and D.C.; `memoryFromHex` rejects a
  wrong version, wrong size, non-hex characters, a length other than 12/16, a step byte with bit 7 set, a
  measure that is neither 0-31 nor 0xFF, and a D.C. outside -1..127.

- [ ] **Step 5: Run `engine_tests.exe sq_mem`.** Expected: all `ok`.

- [ ] **Step 6: Commit** `feat(sequencer): pattern and song memory, presets read-only, save format`.

---

### Task 2: INT clock: patterns, songs, tempo

**Files:** Modify `src/engine/Sequencer.h/.cpp`; test `tests/sequencer_tests.cpp`.

**Interfaces:**
- Consumes: Task 1.
- Produces (added to `Sequencer`; `HostTime` and `Clock` live in `Sequencer.h`):

```cpp
enum class Clock { Int, Host, Off };
// The DAW's transport for this block, as in Def Box 55. valid = it reported a tempo, a position and a play state.
struct HostTime { bool valid; bool playing; double ppq; double bpm; bool looping; double loopStart, loopEnd; };
enum class Play { Pattern, Song };                  // what a running sequencer plays
struct StepEvent { int offset; uint8_t hits; int pattern; int step; };

    void setSampleRate(double sr);                  // host rate; default 48000
    void setTempo(double bpm);                      // clamped to 45..300; while running the next step moves
    void setTarget(Play play, bool hold);           // hold: never runs (STEP WRITE). Stopped: now. Running: next bar.
    void selectPattern(int p);                      // stopped: now; running: at the next bar
    int selectedPattern() const;                    // the latest selection (pending or not)
    int playingPattern() const;                     // what the current bar plays (song: that measure's pattern)
    void selectSong(int s);                         // stopped only
    int selectedSong() const;
    void setSongPosition(int m);                    // 0..127, per song; stopped only
    int songPosition() const;                       // selected song's position (the playing measure while running)
    void start();                                   // INT only (and HOST without a valid host); ignored when holding
    void stop();
    bool running() const;
    // Fires steps in [0, n) at sample offsets. host may be nullptr. Returns the number written to out.
    int process(int n, const HostTime* host, StepEvent* out, int maxOut);
    double stepPosition() const;                    // running: fractional 0-based step in the bar (4.7 = 70% past step 4)
    void suppressNext(int step);                    // the next firing of this step in the current bar is skipped
    double beatPhase() const;                       // 0..1 within the quarter note; runs at the tempo even when stopped
    bool barFirstBeat() const;                      // running and inside the bar's first quarter note
```

Rules (spec, "Layer 1"):
- Step period = 60/bpm * 4/length seconds of the bar's pattern; clock on absolute sample times as in Def Box 55
  (`nextTickAt`, never accumulated per block).
- Pattern play loops the playing pattern; a selection or `setTarget` made while running applies at the next bar line.
- Song play: measure = song position; an empty measure plays a silent 16-step bar; after the D.C. measure the
  next is measure 0; with no D.C., after measure 127 the sequencer stops and the position returns to 0.
  After `stop()` the position stays on the measure that was playing.
- A step's hits are the pattern's step byte as is (CH+OH stays both bits; the voices make the accented hat).

- [ ] **Step 1: Write the failing tests** (helper `std::vector<StepEvent> runInt(Sequencer&, int samples, int block)`
  collecting events with absolute offsets, at 48 kHz):

```cpp
TEST(sq_int_16_step_timing)   // 120 BPM, pattern 0 with BD on every step: 16 events, 6000 samples apart, first at 0
TEST(sq_int_12_step_same_bar) // pattern 1 length 12, BD on every step: 12 events, 8000 apart; 12 steps end at 96000,
                              // the same as 16 steps at 120 BPM
TEST(sq_int_pattern_change_at_bar)  // start pattern 0, selectPattern(1) at sample 10000: events before 96000 come
                                    // from pattern 0, the event at 96000 from pattern 1; selectedPattern()==1 at once,
                                    // playingPattern()==0 until 96000
TEST(sq_int_stop_resets_step)       // stop then start: the first event is step 0 at the start sample
TEST(sq_int_song_dc_loop)           // song 0: measures 0,1,2 = patterns 2,3,4, dc = 2; Play::Song; 4 bars play patterns
                                    // 2,3,4,2
TEST(sq_int_song_stop_after_128)    // song with no D.C., 300 BPM: after 128 bars running()==false, songPosition()==0
TEST(sq_int_song_empty_measure_silent) // measure 1 empty: no events with hits in bar 2, and bar 3 starts on time
TEST(sq_int_song_position_kept)     // stop during measure 5: songPosition()==5; start plays measure 5 first
TEST(sq_int_tempo_change_no_double) // 120 -> 240 BPM between steps 3 and 4: steps 0..15 each fire once, in order;
                                    // gap after the change is 3000 samples
TEST(sq_int_length_change_mid_bar)  // playing pattern 0 (16) changed to 12 at step 13: no event with step >= 12,
                                    // the next bar starts at the bar's original end (96000)
TEST(sq_int_block_invariance)       // song with changes and a tempo change: identical events for blocks 1, 64, 512
TEST(sq_int_beat_phase_when_stopped) // stopped, 120 BPM: beatPhase() advances 0 -> ~0.5 over 12000 samples
TEST(sq_int_hold_never_runs)        // setTarget(Play::Pattern, true); start(): running()==false, no events
TEST(sq_int_suppress_next)          // suppressNext(4) before step 4: step 4 not fired this bar, fired next bar
```

Each test's body is its comment's assertions, written with CHECK on the collected events.

- [ ] **Step 2: Run `engine_tests.exe sq_int`.** Expected: compile errors, then FAIL for each test.
- [ ] **Step 3: Implement.** INT only (`host` ignored for now; `Clock` stored but only Int used).
- [ ] **Step 4: Run `engine_tests.exe sq_`.** Expected: all `ok`.
- [ ] **Step 5: Commit** `feat(sequencer): INT clock, pattern changes on the bar, songs with D.C.`

---

### Task 3: HOST and OFF clocks, the clock switch

**Files:** Modify `src/engine/Sequencer.h/.cpp`; test `tests/sequencer_tests.cpp`.

**Interfaces:**
- Consumes: Tasks 1-2.
- Produces: `void setClock(Clock c); Clock clock() const;` (default `Clock::Host`).

Rules (spec, "Clock switch" and "HOST clock"):
- HOST with a valid host: `host->playing` runs and stops the sequencer; `start()`/`stop()` ignored. Bar b =
  floor(ppq / 4); step j of a bar fires at ppq = 4b + 4j/length. Pattern play: the playing pattern (selection
  applied at bar lines). Song play: measure = b, wrapped at D.C. (b mod (dc+1)); with no D.C., bars >= 128 silent.
  Keep Def Box 55's continuity (next step not yet played; re-derive only after a jump of half a step or more;
  a step started mid-way is not played; loop wraps inside a block from loopStart/loopEnd) with (bar, step)
  in place of Def Box 55's k.
- HOST without a valid host (nullptr or `valid == false`): behaves as INT. On the next valid block it re-derives
  from the DAW's position (a jump), never doubling the step just played.
- OFF: never runs; `start()` ignored.
- `setClock` while playing: playback stops at once; HOST then follows the DAW from its position if it plays.
  Selection, target, memory untouched.
- Holding (STEP WRITE target) is silent under HOST too.

- [ ] **Step 1: Write the failing tests.** Port Def Box 55's `test_sync_*` tests (16th boundaries, triplets
  12-step, mid-step start, loop jump back, tempo change, block invariance, jitter no double or drop, tempo jump
  mid-block, stuck position, loop wrap inside block) to `sq_host_*` names on the new API, then add:

```cpp
TEST(sq_host_song_bars_absolute) // song 0: patterns 2,3,4 with dc=2; host starts at ppq 20 (bar 5): bar 5 plays
                                 // measure 5 mod 3 = 2 -> pattern 4; songPosition() not used
TEST(sq_host_song_past_128_silent) // no D.C., host at bar 130: no events
TEST(sq_host_mixed_lengths_on_bars) // song 12-step then 16-step pattern: every bar's step 0 at ppq 4b exactly
TEST(sq_host_start_stop_ignored)   // valid playing host: stop() doesn't stop; valid stopped host: start() doesn't start
TEST(sq_host_invalid_midplay)      // valid, invalid for 3 blocks, valid again: each step fires once, in order
TEST(sq_host_hold_silent)          // setTarget(Play::Pattern, true) with a playing host: no events
TEST(sq_off_never_runs)            // Clock::Off: start() and a playing host give no events
TEST(sq_clock_switch_every_order)  // for each ordered pair of clocks, switching while playing: no event in the
                                   // block after the switch repeats the step fired just before it; HOST with a
                                   // playing host fires the DAW's next step; INT waits for start()
```

- [ ] **Step 2: Run `engine_tests.exe sq_host`, `sq_off`, `sq_clock`.** Expected: FAIL for each.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run `engine_tests.exe sq_`.** Expected: all `ok`.
- [ ] **Step 5: Commit** `feat(sequencer): HOST and OFF clocks; clock switch at any time; song measures follow DAW bars`.

---

### Task 4: Keys: modes, selection, step write, live play, display

**Files:** Create `src/engine/Keys.h`, `src/engine/Keys.cpp`; test `tests/sequencer_tests.cpp`.

**Interfaces:**
- Consumes: Tasks 1-3.
- Produces:

```cpp
enum class Key : uint8_t { Shift, Bank, N1, N2, N3, N4, N5, N6, N7, N8, Start, Stop,
                           Accent, BD, SD, OH, CH, CY, CP };
struct KeyEvent { int offset; Key key; bool down; };
enum class Mode { PatternPlay, StepWrite, TapWrite, SongWrite, SongPlay };
struct Display {
    std::array<std::array<bool, 16>, 5> grid{};  // rows CH, OH, SD, BD, bottom
    uint8_t bottomRow = HAC;                      // HAC, HCY or HCP: what the bottom row shows
    int length = 16;                              // the 12/16 marker
    int cursorStep = -1, cursorRow = -1;          // STEP WRITE's blinking dot (row 0-4), else -1
    int song = 0;                                 // 0 = I, 1 = II
    int measure = 0;                              // shown as three digits; 0 ("000") outside the song modes
    int bank = 2, number = 1;                     // bank 0-3 (A-D), number 1-8 of the selected pattern
    Mode mode = Mode::PatternPlay;
    bool beatDot = false, barFlash = false;
};
class Keys {
public:
    explicit Keys(Sequencer& s);
    void setSampleRate(double sr);
    // Applies one key event at the sequencer's current time. Returns the hits to sound now (live play), or 0.
    uint8_t handle(const KeyEvent& e);
    // Called for every step the sequencer fires, before it sounds; may change ev.hits (hold-to-erase) and memory.
    void onStep(StepEvent& ev);
    void advance(int n);                          // n samples passed (held-key timing)
    Display display() const;
    Mode mode() const;
};
```

Start state: PATTERN PLAY, bank C, pattern 1 (index 16), song I, cursor at step 1, bottom row AC.

Rules (spec, "Layer 2", this task's share):
- SHIFT+1..5 = SONG PLAY, PATTERN PLAY, SONG WRITE, STEP WRITE, TAP WRITE; ignored while running.
  Under HOST with a playing DAW they apply at the next bar line (through `setTarget`; `mode()` reports the
  new mode once applied). Mode targets: STEP WRITE → `setTarget(Pattern, true)`; SONG PLAY → `(Song, false)`;
  the rest `(Pattern, false)`.
- BANK steps A→B→C→D→A (the shown bank); N1-N8 select bank*8+n-1. SHIFT+BANK, SHIFT+8: Task 5.
- START/STOP: `start()`/`stop()` except in STEP WRITE.
- STEP WRITE: ACCENT/BD/SD/OH/CH/CY/CP select the row (HAC, HBD, ...), cursor to step 0; the key returns its
  hit to sound (ACCENT returns 0). START sets the bit at the cursor, STOP clears it, both advance the cursor,
  wrapping at the pattern's length; on a preset the bit is untouched but the cursor still moves. SHIFT+7 clears
  the pattern, SHIFT+6 toggles 12/16 (both refused on presets). Selecting a pattern resets the cursor to step 0.
- PATTERN PLAY / SONG PLAY: instrument keys return their hit; with ACCENT held, `| HAC`. ACCENT alone returns 0.
- Display: grid from the playing pattern while running (SONG PLAY: the measure playing), else the selected one;
  bottom row = AC outside STEP WRITE, the last selected of AC/CY/CP inside it; `measure` = songPosition()+1 in
  the song modes; `beatDot` = beatPhase() < 0.5; `barFlash` = barFirstBeat().

- [ ] **Step 1: Write the failing tests** (helper `press(Keys&, Key)` = down then up; `shifted(Keys&, Key)`):

```cpp
TEST(sq_keys_manual_step_write)   // the manual's p.14-16 procedure: SHIFT+4; BANK until A; N1; BD;
                                  // START, STOP, STOP, STOP x4 -> pattern 0 BD on steps 0,4,8,12; SHIFT+2; START runs
TEST(sq_keys_step_write_rows)     // SD then CP selected: cursorRow follows, bottomRow == HCP, cursor back to 0
TEST(sq_keys_stop_clears)         // START at step 0, then back to step 0 (16 STOPs wrap) and STOP: the bit is cleared
TEST(sq_keys_pattern_clear)       // SHIFT+7 in STEP WRITE empties the pattern; on bank C nothing changes
TEST(sq_keys_12_16)               // SHIFT+6: length 12, cursor wraps after 12; SHIFT+6 again: 16, steps 13-16 kept
TEST(sq_keys_modes_ignored_running) // running in PATTERN PLAY: SHIFT+4 leaves mode() == PatternPlay
TEST(sq_keys_host_mode_at_bar)    // HOST playing: SHIFT+4 mid-bar -> mode() changes at the bar line and steps stop
TEST(sq_keys_live_play)           // PATTERN PLAY: BD returns HBD; ACCENT held + SD returns HSD|HAC; ACCENT alone 0
TEST(sq_keys_bank_cycle)          // BANK x4 from C: D, A, B, C; N3 on bank D selects pattern 26
TEST(sq_keys_display)             // STEP WRITE on pattern 0 after the manual procedure: grid[3] (BD) true at 0,4,8,12,
                                  // cursorStep 0, cursorRow 3, bank 0, number 1, mode StepWrite, measure 0
```

- [ ] **Step 2: Run `engine_tests.exe sq_keys`.** Expected: FAIL for each.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run `engine_tests.exe sq_`.** Expected: all `ok`.
- [ ] **Step 5: Commit** `feat(keys): modes, pattern selection, step write, live play, display model`.

---

### Task 5: Keys: tap write, song write and song play

**Files:** Modify `src/engine/Keys.h/.cpp`; test `tests/sequencer_tests.cpp`.

**Interfaces:** Consumes Tasks 1-4; produces no new names.

Rules (spec, "Layer 2"):
- TAP WRITE: START/STOP run the pattern loop. An instrument key returns its hit (ACCENT held → `| HAC`; ACCENT
  alone writes AC and returns 0) and writes it at `round(stepPosition())` mod length; if that rounds forward,
  `suppressNext()` that step. Writes refused on presets (the hit still sounds). While stopped, taps only sound.
  Number keys while running select on release, only if no instrument key went down while held.
  N7 held + an instrument key held: `onStep` clears that row's bit in each step as it fires and removes it
  from `ev.hits`, until either key is released.
- SONG WRITE: OH = ENTER (`setMeasure(song, pos, selectedPattern())`, then pos+1, staying at 127); CH = D.C.
  (`setDc(song, pos)`); BD = DOWN, SD = UP (one measure, clamped 0..127); BD and SD both held: forward one
  measure every 4800 samples at 48 kHz (0.1 s), from the moment the second goes down. These four keys and
  CY/CP/ACCENT sound nothing in this mode. START loops the selected pattern (target Pattern).
- SONG WRITE and SONG PLAY: SHIFT+BANK toggles song I/II, SHIFT+8 sets the position to 0 (stopped; under a
  playing HOST at the next bar). SONG PLAY's START plays from the position.

- [ ] **Step 1: Write the failing tests:**

```cpp
TEST(sq_keys_tap_write_rounds)     // TAP WRITE, pattern 0, 120 BPM: tap BD at 0.3 of a step after step 2 -> bit at
                                   // step 2; at 0.7 -> step 3, and step 3 does not fire again this bar
TEST(sq_keys_tap_accent)           // ACCENT held + SD tap writes HSD|HAC; ACCENT alone writes HAC only
TEST(sq_keys_tap_preset_refused)   // tap on bank C: hit returned, pattern unchanged
TEST(sq_keys_tap_hold7_erase)      // BD on every step; hold N7 + BD for 5 steps: those 5 cleared, not sounded;
                                   // the selected pattern is unchanged after N7's release
TEST(sq_keys_number_release_select)// TAP WRITE running: N3 down/up with nothing between -> pattern 2 at the bar line
TEST(sq_keys_manual_song_write)    // manual p.25-27: SHIFT+3; SHIFT+8; select A1, ENTER; A2, ENTER; A3, D.C., ENTER;
                                   // song 0 = 0,1,2, dc 2, position 3
TEST(sq_keys_manual_song_play)     // then SHIFT+1; SHIFT+8; START: bars play patterns 0,1,2,0
TEST(sq_keys_measure_up_down)      // UP x3 then DOWN: position 2; DOWN at 0 stays 0
TEST(sq_keys_measure_fast_forward) // UP+DOWN held 1 s at 48 kHz: position advanced by 10 (+-1)
TEST(sq_keys_song_toggle)          // SHIFT+BANK in SONG WRITE: song 1, display song 1; again: 0
TEST(sq_keys_song_write_keys_silent) // SONG WRITE: OH, CH, BD, SD, CY, CP, ACCENT all return 0
```

- [ ] **Step 2: Run `engine_tests.exe sq_keys`.** Expected: the new tests FAIL.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run `engine_tests.exe sq_`.** Expected: all `ok`.
- [ ] **Step 5: Commit** `feat(keys): tap write with hold-to-erase, song write and song play`.

---

### Task 6: Machine: engine + sequencer + keys, thread handoff

**Files:** Create `src/engine/Machine.h`, `src/engine/Machine.cpp`; test `tests/sequencer_tests.cpp`.

**Interfaces:**
- Consumes: `Engine` (piece 1: `prepare`, `trigger`, `setControls`, `process`, `latencySamples`), Tasks 1-5.
- Produces:

```cpp
struct Fired { int offset; uint8_t hits; };
class Machine {
public:
    bool prepare(double sr, const Tuning& t = {}, std::string* err = nullptr); // engine + sequencer + keys
    void setControls(float balance, float accent, float volume);
    void setClock(Clock c);
    void setTempo(double bpm);
    // keys sorted by offset. Audio thread only. No allocation, no locks.
    void process(float* main, float* const* own, int n, const KeyEvent* keys, int nKeys, const HostTime* host);
    const Fired* lastHits(int& count) const;        // hits sent to the engine in the last process (steps and live)
    Display display() const;                        // any one reader thread: the last published snapshot
    std::string toHex() const;                      // any one reader thread: the last published memory
    bool fromHex(const std::string& hex);           // any thread: parse, stage; false if bad or a load is pending
    Sequencer& sequencer();                         // setup before playback and tools only (not thread-safe)
};
```

Rules:
- `process` splits the block at key-event offsets. For each segment: sequencer `process` with the host time
  advanced to the segment start (ppq += samples * bpm / 60 / sr, wrapped into [loopStart, loopEnd) when looping),
  `Keys::onStep` on every event, then `Engine::trigger(ev.hits, offset)`; then the key events at the segment end,
  each live hit to `Engine::trigger`. Key events at an offset apply before steps at that offset. Then
  `Keys::advance(n)` per segment, `Engine::process(main, own, n)`.
- Publishing: after each block, the display and `Sequencer::memory()` go into a triple buffer (write slot,
  ready slot, read slot, swapped through one `std::atomic<int>` with a "new" bit), so one reader thread never
  sees a torn copy. (The spec says "double buffer"; a triple buffer is the lock-free form that never tears.)
- Loading: `fromHex` parses with `memoryFromHex` into a staged `Memory` and sets an atomic flag; the next
  `process` calls `Sequencer::loadMemory` at its start and clears the flag.
- A trigger the engine refuses (its queue of 64 is full) is dropped and not listed in `lastHits`.

- [ ] **Step 1: Write the failing tests** (prepare at 48 kHz; keep each under 2 s of audio, since voices run
  at about 1.5x real time):

```cpp
TEST(sq_machine_steps_reach_engine)   // pattern 0 BD on step 0, INT 120 BPM, START key at 0: lastHits has HBD at 0,
                                      // and the main output's peak over the next 0.2 s is above 0.05
TEST(sq_machine_key_on_step_order)    // TAP WRITE: tap BD at the exact sample step 4 fires: written at step 4, sounds
                                      // once (one Fired with HBD at that offset); blocks 1, 64, 512 identical
TEST(sq_machine_block_invariance)     // 2 bars at 300 BPM with key events (START, a tap, a pattern change): Fired
                                      // lists (absolute offsets) identical for blocks 1, 64, 512
TEST(sq_machine_no_alloc)             // after prepare and one warm-up block: process() with keys and a playing
                                      // host allocates nothing (the counting operator new used by test_no_alloc_after_sleep)
TEST(sq_machine_display_snapshot)     // after a block in STEP WRITE: display() from another std::thread equals the
                                      // display built on the audio thread
TEST(sq_machine_save_load)            // fromHex(toHex()) of a changed memory on another thread: applied at the next
                                      // process; a second fromHex before that process returns false; bad hex false
TEST(sq_machine_load_while_playing)   // playing pattern 0 (16 steps) in a song with dc 5 past written measure 2;
                                      // load memory where pattern 0 is 12 steps: no crash, steps after the load
                                      // never exceed step 11, bars stay 4 beats
```

- [ ] **Step 2: Run `engine_tests.exe sq_machine`.** Expected: FAIL for each.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run `engine_tests.exe sq_`.** Expected: all `ok`.
- [ ] **Step 5: Commit** `feat(machine): key events at sample offsets drive sequencer and voices; lock-free display and save handoff`.

---

### Task 7: Our 16 presets and the render tool

**Files:**
- Modify: `src/engine/Presets.h`, `src/engine/Presets.cpp` (replace the placeholder)
- Create: `tools/wav.h` (move `writeWavFloat` out of `tools/voicesim.cpp`), `tools/presetrender.cpp`
- Modify: `tools/voicesim.cpp` (include `wav.h`), `CMakeLists.txt` (target `presetrender`, like `voicesim`)
- Test: `tests/sequencer_tests.cpp`

**Interfaces:**
- Produces:

```cpp
struct Preset { const char* name; double bpm; int length; const char* rows[7]; }; // rows: CH OH SD BD AC CY CP,
                                                     // each `length` chars of 'x' (hit) or '.' (rest)
const Preset& preset(int i);                         // i = 0-15: C1..C8, D1..D8
const Pattern& presetPattern(int i);                 // parsed once, at static initialisation
```

Presets (spec table; written fresh, not from the manual's charts):
C1 Rock, C2 Rock 2, C3 Disco, C4 Funk, C5 Electro pop, C6 Ballad, C7 New wave, C8 Fill-in;
D1 Bossa nova, D2 Samba, D3 Reggae, D4 Shuffle (12), D5 Slow rock (12), D6 Swing, D7 March, D8 Fill-in 2.

- [ ] **Step 1: Write the failing tests:**

```cpp
TEST(sq_presets_well_formed)  // every preset: length 12 or 16, every row string exactly `length` chars of 'x'/'.',
                              // bpm in 45..300, name non-empty; D4 and D5 are 12 steps, the rest 16
TEST(sq_presets_every_row_used) // across the 16: each of CH OH SD BD AC CY CP is used, and some step has CH and OH
TEST(sq_presets_match_charts) // presetPattern(i) bits equal the parsed chart for each i; Sequencer().pattern(16+i) too
```

- [ ] **Step 2: Run `engine_tests.exe sq_presets`.** Expected: FAIL (placeholder presets are empty).
- [ ] **Step 3: Write the 16 charts and the parser.**
- [ ] **Step 4: Run `engine_tests.exe sq_`.** Expected: all `ok`.
- [ ] **Step 5: Write `presetrender`:** `presetrender <out_dir>` renders each preset through `Machine` at 44.1 kHz,
  INT clock, its bpm, controls balance 0.5 / accent 0.5 / volume 0.8, four bars plus 2 s of tail, to
  `<out_dir>/C1_rock.wav` ... `D8_fill_in_2.wav` (32-bit float, as voicesim writes).
  Run: `build/Release/presetrender.exe build/ab/presets`. Expected: 16 files.
- [ ] **Step 6: Commit** `feat(presets): 16 presets of our own; presetrender for the listening round`.
- [ ] **Step 7: Listening round (the user).** Send the folder; adjust charts or tempos on request, re-render,
  commit each round as `tune(presets): ...`, until the user accepts the set.

---

### Task 8: Spec and notes catch-up, full suite

**Files:** Modify `docs/superpowers/specs/2026-11-28-sequencer-design.md` (any ruling made during the build,
marked as such), `../CLAUDE.md` workspace notes only if the user asks.

- [ ] **Step 1: Run the full suite in the background:** `build/Release/engine_tests.exe` and
  `python -P tools/tune.py --selftest`. Expected: `ALL PASS (N tests)` and `SELFTEST OK`.
- [ ] **Step 2: Commit** `docs: sequencer spec updated with build rulings`.
