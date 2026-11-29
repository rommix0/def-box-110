#include "Lcd.h"
#include "PluginEditor.h"

using namespace defbox;

namespace {
const juce::Colour kGlass { 0xffaab5a0 }, kInkOn { 0xff1d2420 }, kInkFaint { 0x261d2420 };

juce::Font lcdFont(float h, bool bold = true) { return juce::Font(juce::FontOptions(panelTypeface(bold)).withHeight(h)); }

bool sameDisplay(const Display& a, const Display& b)
{
    return a.grid == b.grid && a.bottomRow == b.bottomRow && a.length == b.length && a.cursorStep == b.cursorStep
        && a.cursorRow == b.cursorRow && a.song == b.song && a.measure == b.measure && a.bank == b.bank
        && a.number == b.number && a.mode == b.mode && a.beatDot == b.beatDot && a.barFlash == b.barFlash;
}

const char* modeName(Mode m)
{
    switch (m) {
    case Mode::PatternPlay: return "PATTERN PLAY";
    case Mode::StepWrite: return "STEP WRITE";
    case Mode::TapWrite: return "TAP WRITE";
    case Mode::SongWrite: return "SONG WRITE";
    case Mode::SongPlay: return "SONG PLAY";
    }
    return "";
}

const char* bottomName(uint8_t hit) { return hit == HCY ? "CYMBAL" : hit == HCP ? "CLAP" : "ACCENT"; }
}

void Lcd::show(const Display& d, bool blinkOn)
{
    const bool cursorMatters = d.cursorStep >= 0;
    if (!first && sameDisplay(d, shown) && (!cursorMatters || blinkOn == blink)) return;
    first = false;
    shown = d;
    blink = blinkOn;
    repaint();
}

void Lcd::paint(juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    g.setColour(kGlass);
    g.fillRoundedRectangle(r, 6.0f);

    // Grid: 16 step columns right of the row labels, five rows.
    const float labelW = 74.0f, top = 34.0f, rowH = 22.0f;
    const float gx = r.getX() + labelW, gw = r.getWidth() - labelW - 14.0f, colW = gw / 16.0f;
    const char* rows[5] = { "C.HIHAT", "O.HIHAT", "SNARE", "BASS", bottomName(shown.bottomRow) };

    g.setColour(kInkOn);
    g.setFont(lcdFont(11.0f));
    for (int s = 0; s < 16; ++s)
        g.drawText(juce::String(s + 1), juce::Rectangle<float>(gx + s * colW, top - 18.0f, colW, 14.0f), juce::Justification::centred);
    // Length marker: a triangle over the last step.
    {
        const float cx = gx + (shown.length - 0.5f) * colW;
        juce::Path tri;
        tri.addTriangle(cx - 5.0f, top - 30.0f, cx + 5.0f, top - 30.0f, cx, top - 21.0f);
        g.fillPath(tri);
    }
    for (int row = 0; row < 5; ++row) {
        const float y = top + row * rowH;
        g.setFont(lcdFont(10.5f));
        g.drawText(rows[row], juce::Rectangle<float>(r.getX() + 8.0f, y, labelW - 10.0f, rowH), juce::Justification::centredLeft);
    }
    // Lines through the dots, as on the original's grid.
    g.setColour(kInkOn.withAlpha(0.55f));
    for (int row = 0; row < 5; ++row) {
        const float y = top + (row + 0.5f) * rowH;
        g.drawHorizontalLine((int)y, gx + colW * 0.5f, gx + colW * 15.5f);
    }
    for (int s = 0; s < 16; ++s) {
        const float x = gx + (s + 0.5f) * colW;
        g.drawVerticalLine((int)x, top + rowH * 0.5f, top + rowH * 4.5f);
    }
    g.drawRect(juce::Rectangle<float>(r.getX() + 4.0f, top - 2.0f, r.getWidth() - 12.0f, rowH * 5 + 4.0f), 1.0f);

    for (int row = 0; row < 5; ++row)
        for (int s = 0; s < 16; ++s) {
            const auto c = juce::Point<float>(gx + (s + 0.5f) * colW, top + (row + 0.5f) * rowH);
            const bool on = shown.grid[(size_t)row][(size_t)s];
            const bool atCursor = shown.cursorStep == s && shown.cursorRow == row;
            if (on || (atCursor && blink)) {
                g.setColour(kInkOn);
                g.fillEllipse(juce::Rectangle<float>(11.0f, 11.0f).withCentre(c));
            } else if (s >= shown.length) {
                g.setColour(kInkFaint);              // steps past a 12-step pattern's end
                g.fillEllipse(juce::Rectangle<float>(5.0f, 5.0f).withCentre(c));
            }
            if (atCursor) {
                g.setColour(kInkOn);
                g.drawEllipse(juce::Rectangle<float>(15.0f, 15.0f).withCentre(c), 1.4f);
            }
        }

    // Lower boxes: SONG, MEASURE, BANK, RHYTHM, MODE.
    const float by = top + rowH * 5 + 14.0f, bh = r.getBottom() - by - 8.0f;
    auto box = [&](float x, float w, const char* title) {
        const juce::Rectangle<float> b(r.getX() + x, by, w, bh);
        g.setColour(kInkOn);
        g.drawRoundedRectangle(b, 3.0f, 1.2f);
        g.setFont(lcdFont(9.5f));
        g.drawText(title, b.withHeight(14.0f).reduced(4.0f, 0.0f), juce::Justification::centredLeft);
        return b.withTrimmedTop(14.0f);
    };
    const float big = juce::jmin(46.0f, bh - 18.0f);
    {
        auto b = box(4.0f, 40.0f, "SONG");
        g.setFont(lcdFont(big * 0.6f));
        g.drawText(shown.song == 0 ? "I" : "II", b, juce::Justification::centred);
    }
    {
        auto b = box(48.0f, 130.0f, "MEASURE");
        g.setFont(lcdFont(big));
        g.drawText(juce::String(shown.measure).paddedLeft('0', 3), b, juce::Justification::centred);
    }
    {
        auto b = box(182.0f, 46.0f, "BANK");
        g.setFont(lcdFont(big * 0.7f));
        g.drawText(juce::String::charToString((juce::juce_wchar)('A' + shown.bank)), b, juce::Justification::centred);
    }
    {
        auto b = box(232.0f, 56.0f, "RHYTHM");
        g.setFont(lcdFont(big));
        g.drawText(juce::String(shown.number), b, juce::Justification::centred);
    }
    {
        auto b = box(292.0f, r.getWidth() - 300.0f, "MODE");
        g.setFont(lcdFont(15.0f));
        g.drawText(modeName(shown.mode), b.reduced(6.0f, 0.0f), juce::Justification::centredLeft);
        // Beat dot: blinks at the tempo; bigger on the bar's first beat.
        const float d = shown.barFlash ? 13.0f : 9.0f;
        g.setColour(shown.beatDot ? kInkOn : kInkFaint);
        g.fillEllipse(juce::Rectangle<float>(d, d).withCentre({ b.getRight() - 14.0f, b.getY() - 7.0f }));
    }
}
