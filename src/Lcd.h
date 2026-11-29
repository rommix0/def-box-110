#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "Keys.h"

// The LCD, drawn from Machine's display model: the grid (CH, OH, SD, BD and the shared bottom row), the length
// marker, the STEP WRITE cursor, then SONG, MEASURE, BANK, RHYTHM and MODE, and the beat dot.
class Lcd : public juce::Component
{
public:
    // blinkOn: the cursor's blink phase (about 2 Hz). Repaints only when something changed.
    void show(const defbox::Display& d, bool blinkOn);
    void paint(juce::Graphics&) override;

private:
    defbox::Display shown;
    bool blink = false, first = true;
};
