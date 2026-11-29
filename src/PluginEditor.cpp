#include "PluginEditor.h"
#include <BinaryData.h>

using namespace defbox;

namespace {
// The original's colours: a silver case, a black block round the LCD, sky-blue keys, black knobs with orange marks.
const juce::Colour kBody { 0xff1b1b1d }, kCase { 0xffc9cacc }, kCaseLow { 0xffb4b5b8 }, kBlock { 0xff141415 },
    kInk { 0xff26272a }, kDim { 0xff5d5e63 }, kWhite { 0xfff2f2ee }, kLight { 0xffd2d2d0 }, kBlue { 0xff58aad7 },
    kBlueDark { 0xff2b78a8 }, kOrange { 0xfff2962c }, kKnob { 0xff111112 };
const juce::Rectangle<int> kDevice { 8, 4, 984, 568 };   // the case; the credits sit below it
constexpr int kBlockRight = 506, kBlockBottom = 334;      // the black block round the logo and LCD

// Labels are D-DIN Bold, small print D-DIN Regular: DIN lettering, as on equipment panels.
juce::Font labelFont(float h, bool bold = true) { return juce::Font(juce::FontOptions(panelTypeface(bold)).withHeight(h)); }

// Layout (logical pixels; the window is 1000 x 600).
const juce::Rectangle<int> kLcd { 28, 58, 462, 258 };
constexpr int kKnobY = 112, kKnobSize = 90, kKnobX[4] = { 540, 652, 764, 876 };
constexpr int kStripY = 272, kRow1Y = 384, kRow2Y = 478;
constexpr int kNumX0 = 130, kNumStep = 60, kNumSize = 50;
constexpr int kInstX0 = 30, kInstStep = 106, kInstW = 92, kInstH = 54;

struct KeyDef { Key key; const char* face; juce::Rectangle<int> bounds; };
std::vector<KeyDef> keyLayout()
{
    std::vector<KeyDef> v;
    v.push_back({ Key::Shift, "SHIFT", { 30, kRow1Y, 76, kNumSize } });
    const Key nums[9] = { Key::Bank, Key::N1, Key::N2, Key::N3, Key::N4, Key::N5, Key::N6, Key::N7, Key::N8 };
    const char* faces[9] = { "A B\nC D", "1", "2", "3", "4", "5", "6", "7", "8" };
    for (int i = 0; i < 9; ++i) v.push_back({ nums[i], faces[i], { kNumX0 + i * kNumStep, kRow1Y, kNumSize, kNumSize } });
    v.push_back({ Key::Start, "START", { 720, kRow1Y - 6, 104, 62 } });
    v.push_back({ Key::Stop, "STOP", { 846, kRow1Y - 6, 104, 62 } });
    const Key inst[7] = { Key::Accent, Key::BD, Key::SD, Key::OH, Key::CH, Key::CY, Key::CP };
    for (int i = 0; i < 7; ++i) v.push_back({ inst[i], "", { kInstX0 + i * kInstStep, kRow2Y, kInstW, kInstH } });
    return v;
}

// The instrument keys' pictures, drawn in a 40 x 30 box scaled into b.
// ink: the picture's colour; bg: the key's face colour, used to cut the gaps between fingers.
void drawPicture(juce::Graphics& g, Key k, juce::Rectangle<float> b, juce::Colour ink, juce::Colour bg)
{
    const float sc = juce::jmin(b.getWidth() / 40.0f, b.getHeight() / 30.0f);
    const auto tf = juce::AffineTransform::scale(sc).translated(b.getCentreX() - 20.0f * sc, b.getCentreY() - 15.0f * sc);
    juce::Path stroke, fill, cuts;
    auto line = [&](float x0, float y0, float x1, float y1) { stroke.startNewSubPath(x0, y0); stroke.lineTo(x1, y1); };
    auto cymbal = [&](float cx, float cy, float w, float dome, float tilt) { // a lens, dome up (dome < 0) or down
        juce::Path c;
        c.startNewSubPath(cx - w / 2, cy);
        c.quadraticTo(cx, cy + 2.6f * dome, cx + w / 2, cy);
        c.quadraticTo(cx, cy - 0.3f * dome, cx - w / 2, cy);
        c.closeSubPath();
        fill.addPath(c, juce::AffineTransform::rotation(tilt, cx, cy));
    };
    auto stand = [&](float top) {
        line(20, top, 20, 25.5f);
        line(20, 25.5f, 13, 29.5f);
        line(20, 25.5f, 27, 29.5f);
    };
    switch (k) {
    case Key::Accent:                              // the accent mark
        stroke.startNewSubPath(12, 7); stroke.lineTo(29, 15); stroke.lineTo(12, 23);
        break;
    case Key::BD:                                  // front view: head, legs, the beater about to strike
        stroke.addEllipse(7, 1, 26, 26);
        stroke.addEllipse(14, 8, 12, 12);
        line(10.5f, 23, 7, 29.5f);
        line(29.5f, 23, 33, 29.5f);
        line(36, 29.5f, 27.5f, 19.5f);
        fill.addEllipse(24.5f, 16.5f, 6, 6);
        break;
    case Key::SD:                                  // a drum with two sticks resting on it
        stroke.addEllipse(7, 12, 26, 7);
        line(7, 15.5f, 7, 24.5f);
        line(33, 15.5f, 33, 24.5f);
        stroke.startNewSubPath(7, 24.5f);
        stroke.quadraticTo(20, 32.5f, 33, 24.5f);
        line(5, 3, 23, 11);
        line(35, 3, 17, 11);
        break;
    case Key::OH:                                  // two cymbals apart on a stand
        stand(3);
        cymbal(20, 8, 32, -3.0f, 0);
        cymbal(20, 15, 32, 3.0f, 0);
        break;
    case Key::CH:                                  // two cymbals closed on a stand
        stand(3);
        cymbal(20, 11, 32, -3.0f, 0);
        cymbal(20, 12.2f, 32, 3.0f, 0);
        break;
    case Key::CY:                                  // one wide cymbal, tilted
        stand(8);
        cymbal(20, 9, 38, -3.5f, -0.18f);
        break;
    case Key::CP: {                                // two hands meeting at the fingertips, with the clap's burst
        // One hand, palm out, fingers up, wrist at (0, 0); the thumb on the left.
        juce::Path hand, gaps;
        hand.addRoundedRectangle(-5.0f, -14.0f, 10.0f, 14.0f, 2.5f);
        const float tops[4] = { -24.0f, -26.5f, -25.5f, -22.5f };
        for (int i = 0; i < 4; ++i) hand.addRoundedRectangle(-5.0f + 2.5f * (float)i, tops[i], 2.5f, -10.0f - tops[i], 1.25f);
        juce::Path thumb;
        thumb.addRoundedRectangle(-1.6f, -9.5f, 3.2f, 9.5f, 1.6f);
        hand.addPath(thumb, juce::AffineTransform::rotation(-0.6f).translated(-4.0f, -4.5f));
        for (int i = 1; i < 4; ++i) {
            gaps.startNewSubPath(-5.0f + 2.5f * (float)i, juce::jmax(tops[i - 1], tops[i])); // from the shorter fingertip
            gaps.lineTo(-5.0f + 2.5f * (float)i, -14.0f);
        }
        const auto left = juce::AffineTransform::rotation(0.33f).translated(9.0f, 29.5f);
        const auto right = juce::AffineTransform::scale(-1.0f, 1.0f).followedBy(juce::AffineTransform::rotation(-0.33f)).translated(31.0f, 29.5f);
        fill.addPath(hand, left);
        fill.addPath(hand, right);
        cuts.addPath(gaps, left);
        cuts.addPath(gaps, right);
        line(5, 2.5f, 8, 6); line(2.5f, 9.5f, 6.5f, 10.5f); line(35, 2.5f, 32, 6); line(37.5f, 9.5f, 33.5f, 10.5f);
        break;
    }
    default: break;
    }
    g.fillPath(fill, tf);
    if (!cuts.isEmpty()) {
        g.setColour(bg);
        g.strokePath(cuts, juce::PathStrokeType(0.8f * sc), tf);
        g.setColour(ink);
    }
    g.strokePath(stroke, juce::PathStrokeType(2.3f * sc, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), tf);
}
}

// SwitchRow ------------------------------------------------------------------

SwitchRow::SwitchRow(juce::RangedAudioParameter& param, juce::StringArray labels, juce::Colour selected)
    : attachment(param, [this](float v) {
          const int idx = juce::roundToInt(v);
          for (int i = 0; i < buttons.size(); ++i) buttons[i]->setToggleState(i == idx, juce::dontSendNotification);
      })
{
    for (int i = 0; i < labels.size(); ++i) {
        auto* b = buttons.add(new juce::TextButton(labels[i]));
        b->setClickingTogglesState(false);
        b->setWantsKeyboardFocus(false);
        b->setColour(juce::TextButton::buttonOnColourId, selected);
        b->setConnectedEdges((i > 0 ? juce::Button::ConnectedOnLeft : 0) | (i < labels.size() - 1 ? juce::Button::ConnectedOnRight : 0));
        b->onClick = [this, i] { attachment.setValueAsCompleteGesture((float)i); };
        addAndMakeVisible(b);
    }
    attachment.sendInitialUpdate();
}

void SwitchRow::resized()
{
    auto r = getLocalBounds();
    const int w = r.getWidth() / juce::jmax(1, buttons.size());
    for (auto* b : buttons) b->setBounds(r.removeFromLeft(w));
}

// Look and feel ---------------------------------------------------------------

DefBoxLookAndFeel::DefBoxLookAndFeel()
{
    setColour(juce::TextButton::buttonColourId, kLight);
    setColour(juce::TextButton::buttonOnColourId, kBlue);
    setColour(juce::TextButton::textColourOffId, kInk);
    setColour(juce::TextButton::textColourOnId, kWhite);
    setColour(juce::ComboBox::outlineColourId, kDim);     // the switches' outline
    setColour(juce::TooltipWindow::backgroundColourId, kBlock);
    setColour(juce::TooltipWindow::textColourId, kWhite);
}

void DefBoxLookAndFeel::drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&)
{
    const auto area = juce::Rectangle<int>(x, y, w, h).toFloat().reduced(13.0f);
    const float radius = juce::jmin(area.getWidth(), area.getHeight()) * 0.5f;
    const auto c = area.getCentre();
    const float angle = start + pos * (end - start);

    g.setColour(kDim);                         // scale ticks round the knob
    for (int i = 0; i <= 10; ++i) {
        const float a = start + (end - start) * (float)i / 10.0f;
        const juce::Point<float> dir(std::sin(a), -std::cos(a));
        g.drawLine(juce::Line<float>(c + dir * (radius + 3.0f), c + dir * (radius + (i % 5 == 0 ? 9.0f : 6.5f))), 1.4f);
    }
    g.setColour(kCaseLow.darker(0.35f));       // shadow, then the black knob with a faint rim highlight
    g.fillEllipse(juce::Rectangle<float>(radius * 2, radius * 2).withCentre(c.translated(2, 3)));
    g.setColour(kKnob);
    g.fillEllipse(juce::Rectangle<float>(radius * 2, radius * 2).withCentre(c));
    g.setColour(juce::Colours::white.withAlpha(0.18f));
    g.drawEllipse(juce::Rectangle<float>(radius * 2 - 6, radius * 2 - 6).withCentre(c), 1.2f);
    juce::Path pointer;
    pointer.addRoundedRectangle(-1.8f, -radius + 4.0f, 3.6f, radius * 0.55f, 1.5f);
    g.setColour(kOrange);
    g.fillPath(pointer, juce::AffineTransform::rotation(angle).translated(c));
}

juce::Typeface::Ptr panelTypeface(bool bold)
{
    static const auto regular = juce::Typeface::createSystemTypefaceFor(BinaryData::DDIN_ttf, BinaryData::DDIN_ttfSize);
    static const auto heavy = juce::Typeface::createSystemTypefaceFor(BinaryData::DDINBold_ttf, BinaryData::DDINBold_ttfSize);
    return bold ? heavy : regular;
}

juce::Typeface::Ptr DefBoxLookAndFeel::getTypefaceForFont(const juce::Font& f)
{
    return panelTypeface(f.isBold() || f.getTypefaceStyle().containsIgnoreCase("Bold"));
}

juce::Font DefBoxLookAndFeel::getTextButtonFont(juce::TextButton&, int buttonHeight)
{
    return labelFont(juce::jmin(15.0f, (float)buttonHeight * 0.55f));
}

// Keys -----------------------------------------------------------------------

void PanelKey::paint(juce::Graphics& g)
{
    const bool lit = owner.keyLit(key);
    auto r = getLocalBounds().toFloat().reduced(1.5f);
    g.setColour(juce::Colour(0xff3c3d42));          // the key's dark skirt; a lit key is pressed down onto it
    g.fillRoundedRectangle(r.translated(0, 2), 4.0f);
    const auto face = r.withTrimmedBottom(lit ? 0.0f : 3.0f).translated(0, lit ? 1.0f : 0.0f);
    g.setGradientFill(juce::ColourGradient(lit ? kOrange.brighter(0.25f) : kBlue.brighter(0.18f), face.getTopLeft(),
                                           lit ? kOrange : kBlue.darker(0.12f), face.getBottomLeft(), false));
    g.fillRoundedRectangle(face, 4.0f);
    g.setColour((lit ? kOrange : kBlueDark).darker(0.2f));
    g.drawRoundedRectangle(face, 4.0f, 1.0f);
    const auto ink = lit ? kBlock : kWhite;
    g.setColour(ink);
    if (text.isEmpty()) {
        drawPicture(g, key, face.reduced(face.getWidth() * 0.12f, face.getHeight() * 0.1f), ink, lit ? kOrange : kBlue);
    } else if (text.length() == 1 && juce::CharacterFunctions::isDigit(text[0])) {
        const float dh = face.getHeight() * 0.56f;
        drawSevenSeg(g, juce::Rectangle<float>(dh * 0.6f, dh).withCentre(face.getCentre()), (char)text[0], ink,
                     juce::Colours::transparentBlack);
    } else {
        auto t = face.toNearestInt().reduced(3);
        if (key == Key::Start || key == Key::Stop) {    // START's dot, STOP's ring, over the word
            const auto dot = juce::Rectangle<float>(11.0f, 11.0f).withCentre({ face.getCentreX(), face.getY() + 17.0f });
            if (key == Key::Start) g.fillEllipse(dot);
            else g.drawEllipse(dot.reduced(0.8f), 1.6f);
            t = t.withTrimmedTop(20);
        }
        g.setFont(labelFont(text.containsChar('\n') ? 12.0f : 15.0f));
        g.drawFittedText(text, t, juce::Justification::centred, 2);
    }
}

void PanelKey::mouseDown(const juce::MouseEvent& e) { owner.keyDown(key, e.mods.isPopupMenu() || e.mods.isCtrlDown()); }

void PanelKey::mouseUp(const juce::MouseEvent&) { owner.keyUp(key); }

// Editor ---------------------------------------------------------------------

DefBoxEditor::DefBoxEditor(DefBoxProcessor& p)
    : AudioProcessorEditor(p), processor(p),
      seqmode(*p.apvts.getParameter("seqmode"), { "INT", "HOST", "OFF" }, kBlue),
      outBd(*p.apvts.getParameter("out_bd"), { "MAIN", "OWN" }, kBlue),
      outSd(*p.apvts.getParameter("out_sd"), { "MAIN", "OWN" }, kBlue),
      outCp(*p.apvts.getParameter("out_cp"), { "MAIN", "OWN" }, kBlue),
      outMetals(*p.apvts.getParameter("out_metals"), { "MAIN", "OWN" }, kBlue)
{
    setLookAndFeel(&lnf);

    logo = juce::Drawable::createFromImageData(BinaryData::defbox_logo_svg, BinaryData::defbox_logo_svgSize);
    if (logo != nullptr) logo->replaceColour(juce::Colour(0xff1a1a1a), kWhite); // drawn near-black in the file
    if (auto art = juce::Drawable::createFromImageData(BinaryData::myrtle_decal_svg, BinaryData::myrtle_decal_svgSize)) {
        art->replaceColour(juce::Colours::black, kWhite); // drawn black in the file; rendered once at 3x for HiDPI
        constexpr int px = 120;
        decal = juce::Image(juce::Image::ARGB, px, px, true);
        juce::Graphics dg(decal);
        art->drawWithin(dg, juce::Rectangle<float>((float)px, (float)px), juce::RectanglePlacement::centred, 1.0f);
    }

    sourceLink.setFont(labelFont(10.5f, false), false, juce::Justification::centredLeft);
    sourceLink.setColour(juce::HyperlinkButton::textColourId, kBlue);
    sourceLink.setTooltip("Source code (opens in your browser)");
    sourceLink.setWantsKeyboardFocus(false);
    addAndMakeVisible(sourceLink);

    addAndMakeVisible(lcd);
    for (auto* s : { &tempo, &balance, &accent, &volume }) setupKnob(*s);
    tempoAtt = std::make_unique<SA>(p.apvts, "tempo", tempo);
    balanceAtt = std::make_unique<SA>(p.apvts, "balance", balance);
    accentAtt = std::make_unique<SA>(p.apvts, "accent", accent);
    volumeAtt = std::make_unique<SA>(p.apvts, "volume", volume);
    tempo.onValueChange = [this] { repaint(kKnobX[0] - 10, kKnobY + kKnobSize, kKnobSize + 20, 30); };
    for (auto* row : { &seqmode, &outBd, &outSd, &outCp, &outMetals }) addAndMakeVisible(row);

    for (const auto& k : keyLayout()) {
        auto* key = keys.add(new PanelKey(*this, k.key, k.face));
        key->setBounds(k.bounds);
        key->setWantsKeyboardFocus(false);
        addAndMakeVisible(key);
    }

    setWantsKeyboardFocus(true);
    setSize(1000, 632);
    timerCallback();
    startTimerHz(30);
}

DefBoxEditor::~DefBoxEditor()
{
    // Nothing stays held down once the panel is gone.
    KeyEvent e[PanelKeys::kKeys];
    send(e, panelKeys.releaseAll(e));
    setLookAndFeel(nullptr);
}

void DefBoxEditor::send(const KeyEvent* e, int n)
{
    if (n <= 0) return;
    processor.pushKeys(e, n);
    for (auto* k : keys) k->repaint();
}

void DefBoxEditor::keyDown(Key k, bool latch)
{
    KeyEvent e[4];
    send(e, panelKeys.press(k, latch, e));
}

void DefBoxEditor::keyUp(Key k)
{
    KeyEvent e[4];
    send(e, panelKeys.release(k, e));
}

bool DefBoxEditor::keyPressed(const juce::KeyPress& key)
{
    if (!processor.uiKeysActive.load()) return false; // inactive here: let the DAW have Space / Enter
    Key k;
    if (key == juce::KeyPress::spaceKey) k = Key::Start;
    else if (key == juce::KeyPress::returnKey) k = Key::Stop;
    else return false;
    const KeyEvent e[2] = { { 0, k, true }, { 0, k, false } };
    processor.pushKeys(e, 2);
    return true;
}

void DefBoxEditor::setupKnob(juce::Slider& s)
{
    s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    s.setWantsKeyboardFocus(false);
    addAndMakeVisible(s);
}

void DefBoxEditor::timerCallback()
{
    lcd.show(processor.display(), (juce::Time::getMillisecondCounter() / 250) % 2 == 0);
    // Controls that do nothing right now are dimmed, not hidden.
    const bool tempoActive = !processor.uiHostDriven.load(), keysActive = processor.uiKeysActive.load();
    if (tempo.isEnabled() != tempoActive) {
        tempo.setEnabled(tempoActive);
        tempo.setAlpha(tempoActive ? 1.0f : 0.4f);
    }
    for (auto* k : keys)
        if (k->id() == Key::Start || k->id() == Key::Stop)
            k->setAlpha(keysActive ? 1.0f : 0.4f);
}

void DefBoxEditor::resized()
{
    lcd.setBounds(kLcd);
    juce::Slider* knobs[4] = { &tempo, &balance, &accent, &volume };
    for (int i = 0; i < 4; ++i) knobs[i]->setBounds(kKnobX[i], kKnobY, kKnobSize, kKnobSize);
    seqmode.setBounds(650, 46, 200, 26);
    int i = 0;
    for (auto* row : { &outBd, &outSd, &outCp, &outMetals }) row->setBounds(624 + 88 * i++, kStripY + 16, 76, 22);
    sourceLink.setBounds(72, 601, 190, 13);
}

void DefBoxEditor::paint(juce::Graphics& g)
{
    g.fillAll(kBody);
    juce::Path device;
    device.addRoundedRectangle(kDevice.toFloat(), 8.0f);
    g.setGradientFill(juce::ColourGradient(kCase, 0.0f, (float)kDevice.getY(), kCaseLow, 0.0f, (float)kDevice.getBottom(), false));
    g.fillPath(device);
    {
        juce::Graphics::ScopedSaveState clip(g);
        g.reduceClipRegion(device);
        g.setColour(kBlock);
        g.fillRect(juce::Rectangle<int>(kDevice.getX(), kDevice.getY(), kBlockRight - kDevice.getX(), kBlockBottom - kDevice.getY()));
    }
    // Grooves across the case right of the block, between the knobs and the outputs (as on the original).
    for (int i = 0; i < 3; ++i) {
        const int y = kStripY - 22 + i * 6;
        g.setColour(kCaseLow.darker(0.25f));
        g.drawHorizontalLine(y, (float)kBlockRight, (float)kDevice.getRight());
        g.setColour(kCase.brighter(0.3f));
        g.drawHorizontalLine(y + 1, (float)kBlockRight, (float)kDevice.getRight());
    }

    // Logo with the striped model number beside it, then the orange rule.
    const juce::Rectangle<float> logoArea { 24.0f, 9.0f, 196.0f, 24.0f };
    if (logo != nullptr) {
        logo->drawWithin(g, logoArea, juce::RectanglePlacement::xLeft | juce::RectanglePlacement::yTop, 1.0f);
        const auto ink = logo->getDrawableBounds().transformedBy(
            juce::RectanglePlacement(juce::RectanglePlacement::xLeft | juce::RectanglePlacement::yTop)
                .getTransformToFit(logo->getDrawableBounds(), logoArea));
        juce::GlyphArrangement glyphs;
        glyphs.addLineOfText(labelFont(100.0f), "110", 0.0f, 0.0f);
        juce::Path num;
        glyphs.createPath(num);
        const auto nb = num.getBounds();
        const float h = ink.getHeight(), slant = 0.24f;
        num.applyTransform(juce::AffineTransform::translation(-nb.getX(), -nb.getY())
                               .scaled(h / nb.getHeight())
                               .followedBy(juce::AffineTransform::shear(-slant, 0.0f))
                               .translated(ink.getRight() + 10.0f + slant * h, ink.getY()));
        g.setColour(kBlue);
        g.fillPath(num);
        g.setColour(kBlock);                   // the logo's speed-stripes cut through the number
        const auto nr = num.getBounds().expanded(2.0f, 0.0f);
        for (float f : { 0.709f, 0.777f, 0.849f, 0.925f })
            g.fillRect(juce::Rectangle<float>(nr.getX(), ink.getY() + f * h, nr.getWidth(), 0.037f * h));
    }
    // LCD window: a raised frame in the black block.
    g.setColour(juce::Colour(0xff2a2a2c));
    g.fillRoundedRectangle(kLcd.toFloat().expanded(9.0f), 8.0f);
    g.setColour(juce::Colour(0xff050505));
    g.fillRoundedRectangle(kLcd.toFloat().expanded(4.0f), 5.0f);

    // Top right: the SEQUENCER switch and the accent note's MIDI.
    g.setColour(kInk);
    g.setFont(labelFont(13.0f));
    g.drawText("SEQUENCER", 540, 46, 104, 26, juce::Justification::centredLeft);
    g.setColour(kDim);
    g.setFont(labelFont(10.5f, false));
    g.drawText("ACC NOTE OUT: MIDI 60", 860, 46, 120, 26, juce::Justification::centredRight);

    // Knob labels and the tempo in BPM.
    const char* names[4] = { "TEMPO", "BALANCE", "ACCENT", "VOLUME" };
    const char* lo[4] = { "SLOW", "DRUMS", "0", "0" };
    const char* hi[4] = { "FAST", "METALS", "10", "10" };
    for (int i = 0; i < 4; ++i) {
        const juce::Rectangle<int> r { kKnobX[i], kKnobY, kKnobSize, kKnobSize };
        g.setColour(kInk);
        g.setFont(labelFont(13.0f));
        g.drawText(names[i], r.getX() - 10, r.getY() - 18, r.getWidth() + 20, 16, juce::Justification::centred);
        g.setColour(kDim);
        g.setFont(labelFont(10.0f, false));
        g.drawText(lo[i], r.getX(), r.getBottom() - 4, r.getWidth() / 2, 12, juce::Justification::centredLeft);
        g.drawText(hi[i], r.getCentreX(), r.getBottom() - 4, r.getWidth() / 2, 12, juce::Justification::centredRight);
    }
    g.setColour(tempo.isEnabled() ? kBlueDark : kDim);
    g.setFont(labelFont(14.0f));
    g.drawText(tempo.isEnabled() ? juce::String(juce::roundToInt(tempo.getValue())) + " BPM" : juce::String("DAW TEMPO"),
               kKnobX[0] - 10, kKnobY + kKnobSize + 10, kKnobSize + 20, 18, juce::Justification::centred);

    // OUTPUTS strip.
    g.setColour(kInk);
    g.setFont(labelFont(12.0f));
    g.drawText("OUTPUTS", 540, kStripY + 16, 80, 22, juce::Justification::centredLeft);
    int col = 0;
    for (const char* name : { "BD", "SD", "CP", "METALS" })
        g.drawText(name, 624 + 88 * col++, kStripY - 2, 76, 16, juce::Justification::centred);

    // Labels over the number keys (their SHIFT functions) and over / under the instrument keys.
    auto over = [&](int x, int w, int y, const juce::String& text, float size = 10.5f) {
        g.setFont(labelFont(size));
        g.drawText(text, x, y, w, 14, juce::Justification::centred);
    };
    auto numX = [&](int i) { return kNumX0 + i * kNumStep; }; // 0 = BANK, 1..8
    g.setColour(kInk);
    over(numX(1) - 5, kNumStep * 2 - 0, 344, "PLAY");
    over(numX(3) - 5, kNumStep * 3, 344, "WRITE");
    over(numX(7) - 5, kNumStep * 2, 344, "PATTERN   MEASURE");
    g.setColour(kDim.withAlpha(0.7f));
    g.drawHorizontalLine(358, (float)numX(1), (float)numX(2) + kNumSize);
    g.drawHorizontalLine(358, (float)numX(3), (float)numX(5) + kNumSize);
    g.setColour(kInk);
    const char* shiftLabels[9] = { "I \xc2\xb7 II", "SONG", "PATTERN", "SONG", "STEP", "TAP", "12/16", "CLEAR", "RESET" };
    for (int i = 0; i < 9; ++i) over(numX(i) - 8, kNumSize + 16, 364, juce::String::fromUTF8(shiftLabels[i]));

    const auto instX = [&](int i) { return kInstX0 + i * kInstStep; };
    g.setColour(kInk);
    over(instX(1), kInstStep + kInstW, kRow2Y - 18, juce::String::fromUTF8("DOWN \xe2\x86\x90 MEASURE \xe2\x86\x92 UP"));
    over(instX(3), kInstW, kRow2Y - 18, "ENTER");
    over(instX(4), kInstW, kRow2Y - 18, "D.C.");
    const char* instNames[7] = { "ACCENT", "BASS DRUM", "SNARE DRUM", "O.HIHAT", "C.HIHAT", "CYMBAL", "HAND CLAP" };
    for (int i = 0; i < 7; ++i) over(instX(i) - 6, kInstW + 12, kRow2Y + kInstH + 6, instNames[i], 11.5f);

    g.setColour(kDim);
    g.setFont(labelFont(10.0f, false));
    g.drawText("SPACE = START    ENTER = STOP", 720, kRow1Y + 62, 230, 14, juce::Justification::centred);
    g.drawFittedText("SHIFT stays lit until the next key.\nRight-click (or Ctrl-click) holds\nany key down; click again to release.",
                     780, kRow2Y + 2, 200, 50, juce::Justification::centredLeft, 3);

    // Credits, below the case: Myrtle decal, copyright, source link (a component), licence.
    if (decal.isValid())
        g.drawImage(decal, juce::Rectangle<float>(24.0f, 582.0f, 42.0f, 42.0f), juce::RectanglePlacement::centred);
    g.setColour(kWhite);
    g.setFont(labelFont(10.5f));
    g.drawText(juce::String::fromUTF8("\xc2\xa9 2026 Anthony C. Bartman"), 72, 586, 200, 13, juce::Justification::centredLeft);
    g.setColour(juce::Colour(0xff9a9690));
    g.setFont(labelFont(10.0f, false));
    g.drawText(juce::String::fromUTF8("AGPLv3 \xc2\xb7 provided without warranty"), 72, 615, 200, 12, juce::Justification::centredLeft);
}
