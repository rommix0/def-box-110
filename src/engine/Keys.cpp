#include "Keys.h"
#include <algorithm>
#include <cmath>

namespace defbox {

namespace {
uint8_t hitOf(Key k)
{
    switch (k) {
    case Key::Accent: return HAC;
    case Key::BD: return HBD;
    case Key::SD: return HSD;
    case Key::OH: return HOH;
    case Key::CH: return HCH;
    case Key::CY: return HCY;
    case Key::CP: return HCP;
    default: return 0;
    }
}

int rowOf(uint8_t hit) // display rows: CH, OH, SD, BD, then AC / CY / CP share the bottom row
{
    switch (hit) {
    case HCH: return 0;
    case HOH: return 1;
    case HSD: return 2;
    case HBD: return 3;
    default: return 4;
    }
}

int numberOf(Key k) { return (int)k - (int)Key::N1; } // N1..N8 -> 0..7
bool isNumber(Key k) { return k >= Key::N1 && k <= Key::N8; }
} // namespace

Keys::Keys(Sequencer& s) : seq(s)
{
    seq.selectPattern(bank * 8);                  // C1
    enterMode(Mode::PatternPlay);
}

Mode Keys::mode() const
{
    return modePend && !seq.targetPending() ? pendMode : current;
}

void Keys::sync()
{
    if (modePend && !seq.targetPending()) {
        current = pendMode;
        modePend = false;
        if (current == Mode::StepWrite) cursor = 0;
    }
}

void Keys::enterMode(Mode m)
{
    current = m;
    modePend = false;
    seq.setTarget(m == Mode::SongPlay ? Play::Song : Play::Pattern, m == Mode::StepWrite);
    if (m == Mode::StepWrite) cursor = 0;
}

void Keys::requestMode(Mode m)
{
    if (!seq.running()) { enterMode(m); return; }
    if (!seq.hostDriving()) return;               // own clock running: change modes while stopped (manual)
    pendMode = m;                                 // the DAW plays: the new mode takes over at the next bar line
    modePend = true;
    seq.setTarget(m == Mode::SongPlay ? Play::Song : Play::Pattern, m == Mode::StepWrite);
}

uint8_t Keys::live(uint8_t hit) const
{
    if (hit == HAC) return 0;
    return (uint8_t)(hit | (held(Key::Accent) ? HAC : 0));
}

uint8_t Keys::handle(const KeyEvent& e)
{
    sync();
    const uint32_t bit = 1u << keyIndex(e.key);
    if (!e.down) {
        heldKeys &= ~bit;
        keyUp(e.key);
        return 0;
    }
    heldKeys |= bit;
    return keyDown(e.key);
}

uint8_t Keys::keyDown(Key k)
{
    if (k == Key::Shift) return 0;
    const int p = seq.selectedPattern();
    if (held(Key::Shift)) {
        switch (k) {
        case Key::N1: requestMode(Mode::SongPlay); return 0;
        case Key::N2: requestMode(Mode::PatternPlay); return 0;
        case Key::N3: requestMode(Mode::SongWrite); return 0;
        case Key::N4: requestMode(Mode::StepWrite); return 0;
        case Key::N5: requestMode(Mode::TapWrite); return 0;
        case Key::N6:                             // 12/16
            if (current == Mode::StepWrite) {
                const int len = seq.pattern(p).length == 16 ? 12 : 16;
                if (seq.setLength(p, len) && cursor >= len) cursor = 0;
            }
            return 0;
        case Key::N7:                             // PATTERN CLEAR
            if (current == Mode::StepWrite) seq.clearPattern(p);
            return 0;
        case Key::N8:                             // MEASURE RESET
            if (current == Mode::SongWrite || current == Mode::SongPlay) seq.setSongPosition(0);
            return 0;
        case Key::Bank:                           // song I / II
            if (current == Mode::SongWrite || current == Mode::SongPlay) seq.selectSong(1 - seq.selectedSong());
            return 0;
        default:
            break;                                // other keys work as without SHIFT
        }
    }
    if (k == Key::Bank) {
        bank = (bank + 1) % 4;
        return 0;
    }
    if (isNumber(k)) {
        if (current == Mode::TapWrite && seq.running()) { // held with an instrument key it erases: wait for the release
            numbersDeferred = (uint8_t)(numbersDeferred | 1u << numberOf(k));
            numbersUsed = (uint8_t)(numbersUsed & ~(1u << numberOf(k)));
            return 0;
        }
        seq.selectPattern(bank * 8 + numberOf(k));
        if (current == Mode::StepWrite) cursor = 0;
        return 0;
    }
    if (k == Key::Start || k == Key::Stop) {
        if (current == Mode::StepWrite) {         // START writes a note, STOP a rest; both move on one step
            seq.setStep(p, cursor, writeRow, k == Key::Start);
            cursor = (cursor + 1) % seq.pattern(p).length;
        } else if (k == Key::Start) {
            seq.start();
        } else {
            seq.stop();
        }
        return 0;
    }
    const uint8_t hit = hitOf(k);
    if (current == Mode::StepWrite) {
        writeRow = hit;
        cursor = 0;
        if (hit == HAC || hit == HCY || hit == HCP) bottomSel = hit;
        return hit == HAC ? 0 : hit;
    }
    if (current == Mode::SongWrite) {
        songKey(k);
        return 0;
    }
    if (current == Mode::TapWrite) {
        numbersUsed |= numbersDeferred;
        if (held(Key::N7)) return 0;              // 7 + instrument key: erase that row (onStep)
        if (seq.running()) tapWrite(hit);
    }
    return live(hit);
}

void Keys::keyUp(Key k)
{
    if (!isNumber(k)) return;
    const uint8_t bit = (uint8_t)(1u << numberOf(k));
    if (numbersDeferred & bit) {
        if (!(numbersUsed & bit)) seq.selectPattern(bank * 8 + numberOf(k));
        numbersDeferred = (uint8_t)(numbersDeferred & ~bit);
        numbersUsed = (uint8_t)(numbersUsed & ~bit);
    }
}

void Keys::tapWrite(uint8_t hit)
{
    const int p = seq.playingPattern();
    if (p < 0) return;
    const int len = seq.pattern(p).length;
    const double pos = seq.stepPosition();
    int step = (int)std::floor(pos + 0.5);
    const bool wrapped = step >= len;
    if (wrapped) step = 0;                        // ponytail: rounds onto the next bar's step 1, which may sound twice
    const uint8_t bits = (uint8_t)(hit | (hit != HAC && held(Key::Accent) ? HAC : 0));
    // Heard live already: the step doesn't play it again this bar (a step that already fired is unaffected).
    if (seq.setStep(p, step, bits, true) && !wrapped) seq.suppressNext(step, bits);
}

void Keys::moveMeasure(int d)
{
    seq.setSongPosition(std::clamp(seq.songPosition() + d, 0, kMeasures - 1));
}

void Keys::songKey(Key k)
{
    const int song = seq.selectedSong(), pos = seq.songPosition();
    switch (k) {
    case Key::OH:                                 // ENTER: the selected pattern into this measure, then the next
        seq.setMeasure(song, pos, seq.selectedPattern());
        moveMeasure(1);
        break;
    case Key::CH:                                 // D.C. on this measure
        seq.setDc(song, pos);
        break;
    case Key::BD:                                 // MEASURE DOWN (with UP held: fast forward instead)
        if (held(Key::SD)) ffSamples = 0; else moveMeasure(-1);
        break;
    case Key::SD:                                 // MEASURE UP
        if (held(Key::BD)) ffSamples = 0; else moveMeasure(1);
        break;
    default:
        break;
    }
}

void Keys::onStep(StepEvent& ev)
{
    // TAP WRITE, 7 held with instrument keys: their rows are erased as the playhead passes, and don't sound.
    if (current != Mode::TapWrite || !held(Key::N7) || ev.pattern < 0) return;
    for (Key k : { Key::Accent, Key::BD, Key::SD, Key::OH, Key::CH, Key::CY, Key::CP })
        if (held(k) && seq.setStep(ev.pattern, ev.step, hitOf(k), false)) ev.hits = (uint8_t)(ev.hits & ~hitOf(k));
}

void Keys::advance(int n)
{
    sync();
    if (current != Mode::SongWrite || !held(Key::BD) || !held(Key::SD)) return;
    const int period = (int)(0.1 * sr);           // about 10 measures a second
    for (ffSamples += n; ffSamples >= period; ffSamples -= period) moveMeasure(1);
}

Display Keys::display() const
{
    Display d;
    const Mode m = mode();
    d.mode = m;
    d.bottomRow = m == Mode::StepWrite ? bottomSel : HAC;
    const int p = seq.playingPattern();
    if (p >= 0) {
        const Pattern& pat = seq.pattern(p);
        d.length = pat.length;
        const uint8_t rows[5] = { HCH, HOH, HSD, HBD, d.bottomRow };
        for (size_t r = 0; r < 5; ++r)
            for (size_t i = 0; i < 16; ++i) d.grid[r][i] = (pat.steps[i] & rows[r]) != 0;
    }
    if (m == Mode::StepWrite) {
        d.cursorStep = cursor;
        d.cursorRow = rowOf(writeRow);
    }
    d.song = seq.selectedSong();
    d.measure = m == Mode::SongWrite || m == Mode::SongPlay ? seq.songPosition() + 1 : 0;
    d.bank = bank;
    d.number = seq.selectedPattern() % 8 + 1;
    d.beatDot = seq.beatPhase() < 0.5;
    d.barFlash = seq.barFirstBeat();
    return d;
}

} // namespace defbox
