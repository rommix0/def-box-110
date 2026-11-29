#include "Presets.h"

namespace defbox {

namespace {
// Our own 16 presets, written fresh for Def Box 110 (none is taken from the original's charts).
// Rows: CH, OH, SD, BD, AC, CY, CP. Adjust by ear; the tests only check the charts are well formed.
const Preset kPresets[16] = {
    // ---- bank C
    { "Rock", 120, 16, { "x.x.x.x.x.x.x.x.",
                         "................",
                         "....x.......x...",
                         "x.......x.x.....",
                         "....x.......x...",
                         "x...............",
                         "................" } },
    { "Rock 2", 126, 16, { "x.x.x.x.x.x.x...",
                           "..............x.",
                           "....x..x....x...",
                           "x..x..x.x.x.....",
                           "....x.......x...",
                           "................",
                           "................" } },
    { "Disco", 122, 16, { "x...x...x...x...",
                          "..x...x...x...x.",
                          "....x.......x...",
                          "x...x...x...x...",
                          "..x...x...x...x.",
                          "................",
                          "....x.......x..." } },
    { "Funk", 104, 16, { "xxxxxx.xxxxxxx.x",
                         "......x.......x.",
                         "....x..x.x..x...",
                         "x.....x...x..x..",
                         "x...x.......x...",
                         "................",
                         "................" } },
    { "Electro pop", 118, 16, { "..x...x...x...x.",
                                "................",
                                "....x.......x...",
                                "x..x..x.x.......",
                                "....x.......x...",
                                "................",
                                "....x.......x..." } },
    { "Ballad", 72, 16, { "x.x.x.x.x.x.x.x.",
                          "..............x.",
                          "....x.......x...",
                          "x.....x...x.....",
                          "....x.......x...",
                          "x...............",
                          "................" } },
    { "New wave", 138, 16, { "xxxxxxxxxxxxxxxx",
                             "..x...x...x...x.",
                             "....x.......x...",
                             "x...x...x...x...",
                             "x...x...x...x...",
                             "................",
                             "................" } },
    { "Fill-in", 120, 16, { "................",
                            "................",
                            "....xxxx..xxxxxx",
                            "x.......x.......",
                            "....x...x...x.x.",
                            "................",
                            "................" } },
    // ---- bank D
    { "Bossa nova", 126, 16, { "x.x.x.x.x.x.x.x.",
                               "................",
                               "x..x..x...x..x..",
                               "x..xx..xx..xx..x",
                               "................",
                               "................",
                               "................" } },
    { "Samba", 104, 16, { "xxxxxxxxxxxxxxxx",
                          "................",
                          "x.x..x.x.x.x..x.",
                          "x...x..xx...x..x",
                          "....x.......x...",
                          "................",
                          "................" } },
    { "Reggae", 76, 16, { "..x...x...x...x.",
                          "................",
                          "........x.......",
                          "........x.......",
                          "........x.......",
                          "................",
                          "................" } },
    { "Shuffle", 112, 12, { "x.xx.xx.xx.x",
                            "............",
                            "...x.....x..",
                            "x.....x.....",
                            "...x.....x..",
                            "............",
                            "............" } },
    { "Slow rock", 66, 12, { "xxxxxxxxxxxx",
                             "............",
                             "...x.....x..",
                             "x....xx.....",
                             "x..x..x..x..",
                             "x...........",
                             "............" } },
    { "Swing", 140, 16, { "....x.......x...",
                          "................",
                          "..........x.....",
                          "x.......x.......",
                          "....x.......x...",
                          "x...x..xx...x..x",
                          "................" } },
    { "March", 116, 16, { "................",
                          "................",
                          "x.x.x.xxx.x.x.xx",
                          "x.......x.......",
                          "x.......x.......",
                          "x.......x.......",
                          "................" } },
    { "Fill-in 2", 120, 16, { "................",
                              "................",
                              "x.x.x.x.xxxxxxxx",
                              "x.......x...x.x.",
                              "x.......x...xxxx",
                              "................",
                              "............x.x." } },
};

const std::array<Pattern, 16>& table()
{
    static const std::array<Pattern, 16> t = [] {
        const uint8_t rowHit[7] = { HCH, HOH, HSD, HBD, HAC, HCY, HCP };
        std::array<Pattern, 16> out{};
        for (size_t i = 0; i < 16; ++i) {
            const Preset& p = kPresets[i];
            out[i].length = (uint8_t)p.length;
            for (int r = 0; r < 7; ++r)
                for (int c = 0; c < p.length && p.rows[r][c]; ++c)
                    if (p.rows[r][c] == 'x') out[i].steps[(size_t)c] |= rowHit[r];
        }
        return out;
    }();
    return t;
}
} // namespace

const Preset& preset(int i) { return kPresets[i & 15]; }

const Pattern& presetPattern(int i) { return table()[(size_t)(i & 15)]; }

} // namespace defbox
