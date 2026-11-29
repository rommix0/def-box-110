#pragma once
#include "Engine.h"
#include <array>
#include <cstdint>
#include <string>

namespace defbox {

// Pattern memory: banks A-D x 8. A and B (0-15) are the user's; C and D (16-31) are presets and can't be changed.
// Pattern index = bank * 8 + number - 1.
constexpr int kPatterns = 32, kUserPatterns = 16, kSongs = 2, kMeasures = 128;
constexpr uint8_t kEmptyMeasure = 0xFF;

struct Pattern { std::array<uint8_t, 16> steps{}; uint8_t length = 16; }; // steps hold Hit bits; length 12 or 16
struct Song {
    std::array<uint8_t, kMeasures> measures;  // pattern index, or kEmptyMeasure
    int dc = -1;                              // the D.C. measure (the song's last), or -1
    Song() { measures.fill(kEmptyMeasure); }
};
struct Memory { std::array<Pattern, kUserPatterns> user{}; std::array<Song, kSongs> songs{}; }; // what is saved

// "01", then each user pattern's 16 steps and length, then each song's 128 measures and D.C. (FF = none), as hex.
std::string memoryToHex(const Memory& m);
bool memoryFromHex(const std::string& hex, Memory& out); // false: out untouched

// SEQUENCER switch: own clock, the DAW's transport, or never.
enum class Clock { Int, Host, Off };
// The DAW's transport for this block, as in Def Box 55. valid = it reported a tempo, a position and a play state.
struct HostTime { bool valid; bool playing; double ppq; double bpm; bool looping; double loopStart, loopEnd; };
enum class Play { Pattern, Song };          // what a running sequencer plays
// A step fired at a sample offset. pattern = -1 for a song measure never written (a silent bar).
struct StepEvent { int offset; uint8_t hits; int pattern; int step; };

// The sequencer's core: memory, plain operations, the clock. Knows nothing about keys. Audio thread only.
class Sequencer {
public:
    Sequencer();                                 // A/B empty, songs empty, C/D from the preset table
    static bool isPreset(int p) { return p >= kUserPatterns; }
    const Pattern& pattern(int p) const;
    const Song& song(int s) const { return mem.songs[(size_t)s]; }
    const Memory& memory() const { return mem; }
    void loadMemory(const Memory& m) { mem = m; } // replaces A/B and songs; presets untouched

    // All return false and change nothing for a preset or an out-of-range argument.
    bool setStep(int p, int step, uint8_t hit, bool on);
    bool clearRow(int p, uint8_t hit);
    bool clearPattern(int p);                    // steps cleared, length back to 16
    bool setLength(int p, int len);              // 12 or 16; steps 13-16 kept
    bool setMeasure(int s, int m, int p);        // p = pattern index or kEmptyMeasure
    bool setDc(int s, int m);                    // m = -1 clears the mark

    // Playback. Every pattern fills one bar of four quarter notes: 16 steps in 16ths, 12 in eighth-note triplets.
    void setSampleRate(double sr);               // the host rate; default 48000
    // Any time. Playing: playback on the old clock stops at once; HOST then follows the DAW if it plays, INT waits
    // for start(), OFF stays silent. HOST without a valid host (nullptr, as in the standalone app) behaves as INT.
    void setClock(Clock c);
    Clock clock() const { return clk; }
    void setTempo(double bpm);                   // 45..300; while running the next step moves to the new period
    // hold: never runs (STEP WRITE). Stopped: applies now. Running: at the next bar line.
    void setTarget(Play play, bool hold);
    bool targetPending() const { return targetPend; }
    Play play() const { return playing; }
    bool holding() const { return hold; }
    void selectPattern(int p);                   // stopped: now; running: at the next bar line
    int selectedPattern() const { return sel; }  // the latest selection, pending or not
    int playingPattern() const;                  // what the current bar plays; -1 for a song measure never written
    void selectSong(int s);                      // ignored while running on the own clock
    int selectedSong() const { return songSel; }
    void setSongPosition(int m);                 // 0..127, per song; ignored while a song plays on the own clock
    int songPosition() const { return songPos[(size_t)songSel]; } // while running: the measure playing
    void start();                                // ignored when holding, under OFF, or while the DAW drives it
    void stop();                                 // ignored while the DAW drives it; the song position stays
    bool running() const { return isRunning; }
    bool hostDriving() const { return hostDriven; } // the last block had a valid host under HOST
    // Fires the steps in [0, n) at sample offsets. host may be nullptr. Returns the number written to out.
    int process(int n, const HostTime* host, StepEvent* out, int maxOut);
    double stepPosition() const;                 // running: fractional 0-based step in the bar
    // The next firing of this step in the current bar leaves out these hits (all: the step doesn't fire).
    void suppressNext(int step, uint8_t hits = 0x7F);
    double beatPhase() const;                    // 0..1 within the quarter note; runs at the tempo even when stopped
    bool barFirstBeat() const;                   // running and inside the bar's first quarter note

private:
    Pattern* user(int p) { return p >= 0 && p < kUserPatterns ? &mem.user[(size_t)p] : nullptr; }
    double barSamples() const { return 240.0 / bpm * sr; }
    int barLength() const { return barPat < 0 ? 16 : pattern(barPat).length; }
    int measurePattern(int m) const;             // -1 for a measure never written
    void beginBar();                             // barPat from the selection or the song position
    void endBar();                               // the bar just ended at barStart + barSamples()
    void halt();                                 // stop, and forget where the DAW was
    int processInt(int n, StepEvent* out, int maxOut);
    int processHost(int n, const HostTime& h, StepEvent* out, int maxOut);
    int syncSegment(int n, double ppqStart, double pps, StepEvent* out, int maxOut);
    void hostBar(long long b);                   // enter bar b under HOST: pending changes, then barPat
    bool fire(int off, StepEvent* out, int& k, int maxOut); // the next step: suppression, then out

    Memory mem;
    double sr = 48000.0, bpm = 120.0;
    Clock clk = Clock::Host;
    Play playing = Play::Pattern, pendPlay = Play::Pattern;
    bool hold = false, pendHold = false, targetPend = false;
    int sel = 0, songSel = 0;
    std::array<int, kSongs> songPos{};
    bool isRunning = false, barIsSong = false;
    long long now = 0;                           // samples processed so far
    double barStart = 0.0;                       // absolute sample time of the current bar's start
    int barPat = 0, nextStep = 0;
    std::array<uint8_t, 16> suppressed{};        // hits left out of each step's next firing in this bar
    double freeBeats = 0.0;                      // quarter notes counted while stopped
    // HOST: bars are counted from song position 0. As in Def Box 55, while playback continues (position within half
    // a step of where the last block ended) it carries on from the next unplayed step; otherwise it re-derives.
    long long barIndex = 0, lastBar = -1;        // lastBar/lastStep: the last step fired, never fired twice in a row
    int lastStep = -1;
    bool hostDriven = false, syncCont = false;   // hostDriven: the last block had a valid host under HOST
    double expectedPpq = 0.0, hostPpq = 0.0;     // where the last block ended
};

} // namespace defbox
