#pragma once
#include "PluginProcessor.h"
#include "Lcd.h"
#include "PanelKeys.h"

// The panel font, D-DIN (SIL OFL 1.1), compiled in so the panel looks the same on every OS.
juce::Typeface::Ptr panelTypeface(bool bold);

// A row of radio buttons bound to one choice parameter (SEQUENCER, each output's MAIN / OWN).
class SwitchRow : public juce::Component
{
public:
    SwitchRow(juce::RangedAudioParameter& param, juce::StringArray labels, juce::Colour selected);
    void resized() override;

private:
    juce::OwnedArray<juce::TextButton> buttons;
    juce::ParameterAttachment attachment;
};

class DefBoxLookAndFeel : public juce::LookAndFeel_V4
{
public:
    DefBoxLookAndFeel();
    juce::Typeface::Ptr getTypefaceForFont(const juce::Font&) override; // dialogs, tooltips: D-DIN too
    void drawRotarySlider(juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    juce::Font getTextButtonFont(juce::TextButton&, int buttonHeight) override;
};

class DefBoxEditor;

// One of the original's keys: mouse down / up become key events (through PanelKeys, for chords).
class PanelKey : public juce::Component
{
public:
    PanelKey(DefBoxEditor& e, defbox::Key k, juce::String face) : owner(e), key(k), text(std::move(face)) {}
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    defbox::Key id() const { return key; }

private:
    DefBoxEditor& owner;
    defbox::Key key;
    juce::String text;
};

class DefBoxEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit DefBoxEditor(DefBoxProcessor&);
    ~DefBoxEditor() override;
    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;

    // A key pressed or released on the panel. latch: right- or Ctrl-click.
    void keyDown(defbox::Key k, bool latch);
    void keyUp(defbox::Key k);
    bool keyLit(defbox::Key k) const { return panelKeys.lit(k); }

private:
    void timerCallback() override;
    void setupKnob(juce::Slider&);
    void send(const defbox::KeyEvent* e, int n);

    DefBoxProcessor& processor;
    DefBoxLookAndFeel lnf;
    juce::TooltipWindow tooltips { this };
    defbox::PanelKeys panelKeys;

    Lcd lcd;
    juce::Slider tempo, balance, accent, volume;
    using SA = juce::AudioProcessorValueTreeState::SliderAttachment;
    std::unique_ptr<SA> tempoAtt, balanceAtt, accentAtt, volumeAtt;
    SwitchRow seqmode, outBd, outSd, outCp, outMetals;
    juce::OwnedArray<PanelKey> keys;

    std::unique_ptr<juce::Drawable> logo; // embedded assets/defbox_logo.svg, recoloured for the dark panel
    juce::Image decal;                    // Myrtle sticker, rendered once from assets/myrtle_decal.svg
    juce::HyperlinkButton sourceLink { "github.com/rommix0/def-box-110",
                                       juce::URL("https://github.com/rommix0/def-box-110") };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DefBoxEditor)
};
