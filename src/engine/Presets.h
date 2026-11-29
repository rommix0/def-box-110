#pragma once
#include "Sequencer.h"

namespace defbox {

// The 16 presets of banks C and D (i = 0-15: C1..C8, D1..D8). Our own patterns, not the original's.
const Pattern& presetPattern(int i);

} // namespace defbox
