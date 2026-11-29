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

private:
    Pattern* user(int p) { return p >= 0 && p < kUserPatterns ? &mem.user[(size_t)p] : nullptr; }

    Memory mem;
};

} // namespace defbox
