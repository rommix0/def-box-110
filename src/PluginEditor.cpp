#include "PluginEditor.h"
#include <BinaryData.h>

juce::Typeface::Ptr panelTypeface(bool bold)
{
    static const auto regular = juce::Typeface::createSystemTypefaceFor(BinaryData::DDIN_ttf, BinaryData::DDIN_ttfSize);
    static const auto heavy = juce::Typeface::createSystemTypefaceFor(BinaryData::DDINBold_ttf, BinaryData::DDINBold_ttfSize);
    return bold ? heavy : regular;
}

DefBoxEditor::DefBoxEditor(DefBoxProcessor& p) : AudioProcessorEditor(p), processor(p) { setSize(1000, 600); }

void DefBoxEditor::paint(juce::Graphics& g) { g.fillAll(juce::Colour(0xff1b1b1d)); }
