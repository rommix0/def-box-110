#pragma once
#include "PluginProcessor.h"

// The panel font, D-DIN (SIL OFL 1.1), compiled in so the panel looks the same on every OS.
juce::Typeface::Ptr panelTypeface(bool bold);

class DefBoxEditor : public juce::AudioProcessorEditor
{
public:
    explicit DefBoxEditor(DefBoxProcessor&);
    void paint(juce::Graphics&) override;

private:
    DefBoxProcessor& processor;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DefBoxEditor)
};
