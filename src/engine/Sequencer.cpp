#include "Sequencer.h"
#include "Presets.h"
#include <cstdio>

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

} // namespace defbox
