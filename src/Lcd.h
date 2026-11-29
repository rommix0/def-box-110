#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "Keys.h"

// One slanted 7-segment character in box (0-9, A b C d; anything else is blank). Unlit segments are drawn in off
// (transparent to skip them), as on an LCD.
void drawSevenSeg(juce::Graphics& g, juce::Rectangle<float> box, char c, juce::Colour on, juce::Colour off);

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
