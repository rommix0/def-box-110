#pragma once
#include "Sequencer.h"
#include <array>
#include <cstdint>

namespace defbox {

// The panel's keys, as on the original.
enum class Key : uint8_t { Shift, Bank, N1, N2, N3, N4, N5, N6, N7, N8, Start, Stop,
                           Accent, BD, SD, OH, CH, CY, CP };
struct KeyEvent { int offset; Key key; bool down; };
enum class Mode { PatternPlay, StepWrite, TapWrite, SongWrite, SongPlay };

// What the LCD shows.
struct Display {
    std::array<std::array<bool, 16>, 5> grid{};  // rows CH, OH, SD, BD, bottom
    uint8_t bottomRow = HAC;                      // HAC, HCY or HCP: what the bottom row shows
    int length = 16;                              // the 12/16 marker
    int cursorStep = -1, cursorRow = -1;          // STEP WRITE's blinking dot (row 0-4), else -1
    int song = 0;                                 // 0 = I, 1 = II
    int measure = 0;                              // shown as three digits; 0 ("000") outside the song modes
    int bank = 2, number = 1;                     // bank 0-3 (A-D) and number 1-8
    Mode mode = Mode::PatternPlay;
    bool beatDot = false, barFlash = false;
};

// The keys layer: turns presses and releases into the sequencer's operations as the owner's manual describes.
// Audio thread only.
class Keys {
public:
    explicit Keys(Sequencer& s);
    void setSampleRate(double rate) { sr = rate; }
    // Applies one key event at the sequencer's current time. Returns the hits to sound now (live play), or 0.
    uint8_t handle(const KeyEvent& e);
    // Every step the sequencer fires, before it sounds; may change ev.hits (hold-to-erase) and memory.
    void onStep(StepEvent& ev);
    void advance(int n);                          // n samples passed (held-key timing)
    Display display() const;
    Mode mode() const;

private:
    static int keyIndex(Key k) { return (int)k; }
    bool held(Key k) const { return (heldKeys >> keyIndex(k) & 1u) != 0; }
    void requestMode(Mode m);
    void enterMode(Mode m);
    void sync();                                  // commits a mode that was waiting for the bar line
    uint8_t live(uint8_t hit) const;              // a live hit, accented while ACCENT is held
    uint8_t keyDown(Key k);
    void keyUp(Key k);
    void tapWrite(uint8_t hit);                   // TAP WRITE: at the nearest step of the pattern playing
    void songKey(Key k);                          // SONG WRITE: ENTER, D.C., MEASURE DOWN / UP
    void moveMeasure(int d);

    Sequencer& seq;
    double sr = 48000.0;
    uint32_t heldKeys = 0;
    Mode current = Mode::PatternPlay, pendMode = Mode::PatternPlay;
    bool modePend = false;
    int bank = 2;                                 // the bank the BANK key shows
    uint8_t writeRow = HBD, bottomSel = HAC;      // STEP WRITE's row; the last of AC/CY/CP selected
    int cursor = 0;
    uint8_t numbersDeferred = 0, numbersUsed = 0; // TAP WRITE while running: number keys select on release
    int ffSamples = 0;                            // MEASURE UP + DOWN held: samples towards the next measure
};

} // namespace defbox
