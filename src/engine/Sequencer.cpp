#include "Sequencer.h"
#include "Presets.h"
#include <algorithm>
#include <cmath>

namespace defbox {

namespace {
constexpr uint8_t kMaxHits = 0x7F; // the seven trigger lines

void putByte(std::string& s, unsigned v)
{
    static const char* hex = "0123456789abcdef";
    s += hex[(v >> 4) & 15];
    s += hex[v & 15];
}

int nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
} // namespace

std::string memoryToHex(const Memory& m)
{
    std::string s = "01";
    for (const auto& p : m.user) {
        for (uint8_t b : p.steps) putByte(s, b);
        putByte(s, p.length);
    }
    for (const auto& song : m.songs) {
        for (uint8_t b : song.measures) putByte(s, b);
        putByte(s, song.dc < 0 ? 0xFF : (unsigned)song.dc);
    }
    return s;
}

bool memoryFromHex(const std::string& hex, Memory& out)
{
    constexpr size_t kBytes = 1 + kUserPatterns * 17 + kSongs * (kMeasures + 1);
    if (hex.size() != kBytes * 2) return false;
    std::array<uint8_t, kBytes> b{};
    for (size_t i = 0; i < kBytes; ++i) {
        const int hi = nibble(hex[2 * i]), lo = nibble(hex[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        b[i] = (uint8_t)(hi << 4 | lo);
    }
    if (b[0] != 1) return false;
    Memory m;
    size_t i = 1;
    for (auto& p : m.user) {
        for (auto& st : p.steps) { if (b[i] > kMaxHits) return false; st = b[i++]; }
        p.length = b[i++];
        if (p.length != 12 && p.length != 16) return false;
    }
    for (auto& song : m.songs) {
        for (auto& ms : song.measures) { if (b[i] >= kPatterns && b[i] != kEmptyMeasure) return false; ms = b[i++]; }
        const uint8_t dc = b[i++];
        if (dc >= kMeasures && dc != 0xFF) return false;
        song.dc = dc == 0xFF ? -1 : dc;
    }
    out = m;
    return true;
}

Sequencer::Sequencer() = default;

const Pattern& Sequencer::pattern(int p) const
{
    return isPreset(p) ? presetPattern(p - kUserPatterns) : mem.user[(size_t)p];
}

bool Sequencer::setStep(int p, int step, uint8_t hit, bool on)
{
    Pattern* q = user(p);
    if (!q || step < 0 || step >= 16 || hit > kMaxHits) return false;
    auto& b = q->steps[(size_t)step];
    b = on ? (uint8_t)(b | hit) : (uint8_t)(b & ~hit);
    return true;
}

bool Sequencer::clearRow(int p, uint8_t hit)
{
    Pattern* q = user(p);
    if (!q) return false;
    for (auto& b : q->steps) b = (uint8_t)(b & ~hit);
    return true;
}

bool Sequencer::clearPattern(int p)
{
    Pattern* q = user(p);
    if (!q) return false;
    *q = Pattern{};
    return true;
}

bool Sequencer::setLength(int p, int len)
{
    Pattern* q = user(p);
    if (!q || (len != 12 && len != 16)) return false;
    q->length = (uint8_t)len;
    return true;
}

bool Sequencer::setMeasure(int s, int m, int p)
{
    if (s < 0 || s >= kSongs || m < 0 || m >= kMeasures || ((p < 0 || p >= kPatterns) && p != kEmptyMeasure)) return false;
    mem.songs[(size_t)s].measures[(size_t)m] = (uint8_t)p;
    return true;
}

bool Sequencer::setDc(int s, int m)
{
    if (s < 0 || s >= kSongs || m < -1 || m >= kMeasures) return false;
    mem.songs[(size_t)s].dc = m;
    return true;
}

void Sequencer::setSampleRate(double rate)
{
    sr = rate;
}

void Sequencer::setTempo(double b)
{
    b = std::clamp(b, 45.0, 300.0);
    if (isRunning && nextStep > 0) {
        // Keep the last fired step where it was; the rest of the bar moves to the new tempo.
        const double len = barLength(), last = std::min(nextStep, barLength()) - 1;
        const double anchor = barStart + last * barSamples() / len;
        bpm = b;
        barStart = anchor - last * barSamples() / len;
    } else {
        bpm = b;
    }
}

void Sequencer::setTarget(Play p, bool h)
{
    if (isRunning) {
        pendPlay = p;
        pendHold = h;
        targetPend = true;
        return;
    }
    playing = p;
    hold = h;
    targetPend = false;
}

void Sequencer::selectPattern(int p)
{
    sel = std::clamp(p, 0, kPatterns - 1);
}

int Sequencer::playingPattern() const
{
    if (isRunning) return barPat;
    return playing == Play::Song ? measurePattern(songPosition()) : sel;
}

void Sequencer::selectSong(int s)
{
    if (!isRunning) songSel = std::clamp(s, 0, kSongs - 1);
}

void Sequencer::setSongPosition(int m)
{
    if (!isRunning) songPos[(size_t)songSel] = std::clamp(m, 0, kMeasures - 1);
}

int Sequencer::measurePattern(int m) const
{
    const uint8_t p = mem.songs[(size_t)songSel].measures[(size_t)m];
    return p == kEmptyMeasure ? -1 : p;
}

void Sequencer::beginBar()
{
    nextStep = 0;
    suppress = 0;
    barIsSong = playing == Play::Song;
    barPat = barIsSong ? measurePattern(songPosition()) : sel;
}

void Sequencer::start()
{
    if (hold || isRunning) return;
    isRunning = true;
    barStart = (double)now;
    beginBar();
}

void Sequencer::stop()
{
    isRunning = false;
    nextStep = 0;
}

void Sequencer::endBar()
{
    barStart += barSamples();
    const bool wasSong = barIsSong;
    if (targetPend) {
        playing = pendPlay;
        hold = pendHold;
        targetPend = false;
        if (hold) { stop(); return; }
    }
    if (wasSong && playing == Play::Song) {
        int& pos = songPos[(size_t)songSel];
        if (pos == mem.songs[(size_t)songSel].dc) pos = 0;
        else if (++pos >= kMeasures) { pos = 0; stop(); return; }
    }
    beginBar();
}

int Sequencer::process(int n, const HostTime*, StepEvent* out, int maxOut)
{
    auto offsetOf = [&](double t) { return std::max(0, (int)std::ceil(t - (double)now - 1e-9)); };
    int k = 0;
    while (isRunning) {
        const int len = barLength();
        if (nextStep >= len) {
            if (offsetOf(barStart + barSamples()) >= n) break;
            endBar();
            continue;
        }
        const int off = offsetOf(barStart + nextStep * barSamples() / len);
        if (off >= n) break;
        if (!(suppress >> nextStep & 1) && k < maxOut)
            out[k++] = { off, barPat < 0 ? (uint8_t)0 : pattern(barPat).steps[(size_t)nextStep], barPat, nextStep };
        suppress = (uint16_t)(suppress & ~(1u << nextStep));
        ++nextStep;
    }
    if (!isRunning) freeBeats += n * bpm / 60.0 / sr;
    now += n;
    return k;
}

double Sequencer::stepPosition() const
{
    return isRunning ? ((double)now - barStart) / barSamples() * barLength() : 0.0;
}

void Sequencer::suppressNext(int step)
{
    if (step >= 0 && step < 16) suppress = (uint16_t)(suppress | 1u << step);
}

double Sequencer::beatPhase() const
{
    const double q = isRunning ? ((double)now - barStart) / (barSamples() / 4.0) : freeBeats;
    return q - std::floor(q);
}

bool Sequencer::barFirstBeat() const
{
    return isRunning && (double)now - barStart < barSamples() / 4.0;
}

} // namespace defbox
