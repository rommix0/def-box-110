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
    if (b == bpm) return;
    if (isRunning && nextStep > 0) {
        // Keep the last fired step where it was; the rest of the bar moves to the new tempo. A next step whose new
        // time has already passed plays now, not together with the ones after it.
        const double len = barLength(), last = std::min(nextStep, barLength()) - 1;
        const double anchor = barStart + last * barSamples() / len;
        bpm = b;
        barStart = anchor - last * barSamples() / len;
        if (nextStep < barLength()) barStart = std::max(barStart, (double)now - nextStep * barSamples() / len);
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
    if (!isRunning || hostDriven) songSel = std::clamp(s, 0, kSongs - 1); // under HOST: from the next bar
}

void Sequencer::setSongPosition(int m)
{
    if (!isRunning || !barIsSong || hostDriven) songPos[(size_t)songSel] = std::clamp(m, 0, kMeasures - 1);
}

int Sequencer::measurePattern(int m) const
{
    const uint8_t p = mem.songs[(size_t)songSel].measures[(size_t)m];
    return p == kEmptyMeasure ? -1 : p;
}

void Sequencer::beginBar()
{
    nextStep = 0;
    suppressed = {};
    barIsSong = playing == Play::Song;
    barPat = barIsSong ? measurePattern(songPosition()) : sel;
}

void Sequencer::setClock(Clock c)
{
    if (c == clk) return;
    clk = c;
    hostDriven = false;                         // until a block shows a valid host again
    halt();
}

void Sequencer::halt()
{
    if (targetPend) {                            // a change waiting for the bar line applies now: nothing plays
        playing = pendPlay;
        hold = pendHold;
        targetPend = false;
    }
    isRunning = false;
    nextStep = 0;
    syncCont = false;
    lastBar = -1;
    lastStep = -1;
}

void Sequencer::start()
{
    if (hold || isRunning || clk == Clock::Off || hostDriven) return;
    isRunning = true;
    barStart = (double)now;
    beginBar();
}

void Sequencer::stop()
{
    if (!hostDriven) halt();
}

void Sequencer::endBar()
{
    barStart += barSamples();
    ++barIndex;
    const bool wasSong = barIsSong;
    if (targetPend) {
        playing = pendPlay;
        hold = pendHold;
        targetPend = false;
        if (hold) { halt(); return; }
    }
    if (wasSong && playing == Play::Song) {
        int& pos = songPos[(size_t)songSel];
        if (pos == mem.songs[(size_t)songSel].dc) pos = 0;
        else if (++pos >= kMeasures) { pos = 0; halt(); return; }
    }
    beginBar();
}

int Sequencer::process(int n, const HostTime* host, StepEvent* out, int maxOut)
{
    int k = 0;
    if (clk == Clock::Off) {
        if (isRunning) halt();
        hostDriven = false;
    } else if (clk == Clock::Host && host && host->valid && host->bpm > 0.0) {
        k = processHost(n, *host, out, maxOut);
    } else {
        if (hostDriven) {
            // The DAW stopped reporting mid-play: carry on on our own clock from the same place in the bar.
            hostDriven = false;
            syncCont = false;
            if (isRunning) barStart = (double)now - (expectedPpq - 4.0 * (double)barIndex) / 4.0 * barSamples();
        }
        return processInt(n, out, maxOut);
    }
    if (!isRunning) freeBeats += n * bpm / 60.0 / sr;
    now += n;
    return k;
}

int Sequencer::processInt(int n, StepEvent* out, int maxOut)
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
        fire(off, out, k, maxOut);
    }
    if (!isRunning) freeBeats += n * bpm / 60.0 / sr;
    now += n;
    return k;
}

int Sequencer::processHost(int n, const HostTime& h, StepEvent* out, int maxOut)
{
    hostDriven = true;
    const double pps = h.bpm / 60.0 / sr;
    hostPpq = h.ppq + n * pps;
    if (!h.playing || hold) {
        // The DAW is stopped, or STEP WRITE holds the sequencer.
        if (isRunning) halt();
        syncCont = false;
        return 0;
    }
    isRunning = true;
    if (h.looping && h.loopEnd > h.loopStart && h.ppq < h.loopEnd && h.ppq + n * pps > h.loopEnd) {
        const int wrapAt = std::clamp((int)std::ceil((h.loopEnd - h.ppq) / pps - 1e-6), 0, n);
        const int a = syncSegment(wrapAt, h.ppq, pps, out, maxOut);
        syncCont = false;                         // the wrap is a jump
        const int b = syncSegment(n - wrapAt, h.loopStart, pps, out + a, maxOut - a);
        for (int i = a; i < a + b; ++i) out[i].offset += wrapAt;
        hostPpq = h.loopStart + (n - wrapAt) * pps;
        return a + b;
    }
    return syncSegment(n, h.ppq, pps, out, maxOut);
}

void Sequencer::hostBar(long long b)
{
    barIndex = b;
    nextStep = 0;
    suppressed = {};
    if (targetPend) {
        playing = pendPlay;
        hold = pendHold;
        targetPend = false;
        if (hold) isRunning = false;
    }
    barIsSong = playing == Play::Song;
    if (!barIsSong) { barPat = sel; return; }
    // Song: DAW bar b is measure b, wrapped at the D.C.; with no D.C., bars past measure 128 are silent.
    const int dc = mem.songs[(size_t)songSel].dc;
    const long long m = dc >= 0 ? b % (dc + 1) : b;
    if (m >= kMeasures) { barPat = -1; return; }
    songPos[(size_t)songSel] = (int)m;
    barPat = measurePattern((int)m);
}

int Sequencer::syncSegment(int n, double p0, double pps, StepEvent* out, int maxOut)
{
    if (n <= 0) return 0;
    const bool cont = syncCont && std::fabs(p0 - expectedPpq) < 0.5 * 4.0 / barLength();
    if (!cont) {
        hostBar(std::max(0LL, (long long)std::floor(p0 / 4.0 + 1e-9)));
        nextStep = std::max(0, (int)std::floor((p0 - 4.0 * (double)barIndex) / (4.0 / barLength()) + 1e-9));
    }
    auto offsetOf = [&](double ppq) { return (int)std::ceil((ppq - p0) / pps - 1e-6); };
    int k = 0;
    while (isRunning) {
        const int len = barLength();
        if (nextStep >= len) {
            const int off = offsetOf(4.0 * (double)(barIndex + 1));
            if (off >= n) break;
            hostBar(barIndex + 1);
            continue;
        }
        int off = offsetOf(4.0 * (double)barIndex + nextStep * 4.0 / len);
        if (off < 0) {
            if (!cont) { ++nextStep; continue; } // started mid-step: that step is not played
            off = 0;                             // continuing: a step the host's position skipped plays now
        }
        if (off >= n) break;
        if (barIndex == lastBar && nextStep == lastStep) ++nextStep; // never the same step twice in a row
        else fire(off, out, k, maxOut);
    }
    expectedPpq = p0 + n * pps;
    syncCont = true;
    return k;
}

double Sequencer::stepPosition() const
{
    if (!isRunning) return 0.0;
    if (hostDriven) return (expectedPpq - 4.0 * (double)barIndex) / 4.0 * barLength();
    return ((double)now - barStart) / barSamples() * barLength();
}

void Sequencer::suppressNext(int step, uint8_t hits)
{
    if (step >= 0 && step < 16) suppressed[(size_t)step] |= hits;
}

bool Sequencer::fire(int off, StepEvent* out, int& k, int maxOut)
{
    const size_t i = (size_t)nextStep;
    const uint8_t all = barPat < 0 ? (uint8_t)0 : pattern(barPat).steps[i];
    const uint8_t hits = (uint8_t)(all & ~suppressed[i]);
    const bool skip = suppressed[i] != 0 && hits == 0;
    suppressed[i] = 0;
    lastBar = barIndex;
    lastStep = nextStep;
    ++nextStep;
    if (skip || k >= maxOut) return false;
    out[k++] = { off, hits, barPat, (int)i };
    return true;
}

double Sequencer::beatPhase() const
{
    const double q = hostDriven ? hostPpq : isRunning ? ((double)now - barStart) / (barSamples() / 4.0) : freeBeats;
    return q - std::floor(q);
}

bool Sequencer::barFirstBeat() const
{
    if (!isRunning) return false;
    if (hostDriven) return expectedPpq - 4.0 * (double)barIndex < 1.0;
    return (double)now - barStart < barSamples() / 4.0;
}

} // namespace defbox
