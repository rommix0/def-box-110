#pragma once
#include "Sequencer.h"

namespace defbox {

// One preset as a readable chart. rows: CH OH SD BD AC CY CP, each `length` characters of 'x' (hit) or '.' (rest).
struct Preset { const char* name; double bpm; int length; const char* rows[7]; };

// The 16 presets of banks C and D (i = 0-15: C1..C8, D1..D8). Our own patterns, not the original's.
const Preset& preset(int i);
const Pattern& presetPattern(int i);            // parsed once, at first use

} // namespace defbox
