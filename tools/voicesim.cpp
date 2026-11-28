// voicesim: renders one voice through the simulated engine, for tools/tune.py.
//   voicesim <voice> <seconds> <out.wav> [block.PART=value ...] [pulse_ms=x] [cpi2_ms=x] [cpi3_ms=x] [cpii_ms=x] [sim_hz=x]
// voice: bd sd ch oh cy cp choh (choh = CH and OH on the same step). block: sources bd sdcp metals (sd and cp
// also name sdcp). Values take SPICE suffixes (f p n u k meg). 44.1 kHz, volume 1, balance centre, accent 0;
// writes that voice's separate output, resampler delay removed, as a 32-bit float WAV. Exit 1 on bad input.
#include "Engine.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace defbox;

namespace {
bool parseValue(const std::string& t, double& v)
{
    char* end = nullptr;
    v = std::strtod(t.c_str(), &end);
    if (end == t.c_str()) return false;
    const std::string rest = end;
    if (rest.empty()) return true;
    if (rest == "f") v *= 1e-15; else if (rest == "p") v *= 1e-12; else if (rest == "n") v *= 1e-9;
    else if (rest == "u") v *= 1e-6; else if (rest == "k") v *= 1e3; else if (rest == "meg") v *= 1e6;
    else return false;
    return true;
}

void writeWavFloat(const char* path, const std::vector<float>& x, int sr)
{
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t bytes = (uint32_t)x.size() * 4;
    f.write("RIFF", 4); u32(36 + bytes); f.write("WAVEfmt ", 8);
    u32(16); u16(3); u16(1); u32(sr); u32(sr * 4); u16(4); u16(32);
    f.write("data", 4); u32(bytes);
    f.write(reinterpret_cast<const char*>(x.data()), bytes);
}

int fail(const std::string& why)
{
    std::fprintf(stderr, "voicesim: %s\n", why.c_str());
    return 1;
}
}

int main(int argc, char** argv)
{
    if (argc < 4) return fail("usage: voicesim <voice> <seconds> <out.wav> [block.PART=value ...] [pulse_ms=x] [cpi2_ms=x] [cpi3_ms=x] [cpii_ms=x]");
    const std::string voice = argv[1];
    const double seconds = std::atof(argv[2]);
    struct V { const char* name; uint8_t mask; int out; };
    const V voices[] = { { "bd", HBD, OBD }, { "sd", HSD, OSD }, { "ch", HCH, OMetals }, { "oh", HOH, OMetals },
                         { "cy", HCY, OMetals }, { "cp", HCP, OCP }, { "choh", HCH | HOH, OMetals } };
    const V* v = nullptr;
    for (const auto& c : voices) if (voice == c.name) v = &c;
    if (!v) return fail("unknown voice " + voice);
    if (!(seconds > 0 && seconds <= 30)) return fail("seconds must be in (0, 30]");

    Tuning t;
    for (int i = 4; i < argc; ++i) {
        const std::string a = argv[i];
        const auto eq = a.find('=');
        double val;
        if (eq == std::string::npos || !parseValue(a.substr(eq + 1), val)) return fail("bad argument " + a);
        const std::string key = a.substr(0, eq);
        if (key == "pulse_ms") { t.pulseMs = val; continue; }
        if (key == "sim_hz") { t.simRate = val; continue; }
        if (key == "cpi2_ms") { t.clap.cpiMs[1] = val; continue; }
        if (key == "cpi3_ms") { t.clap.cpiMs[2] = val; continue; }
        if (key == "cpii_ms") { t.clap.cpiiMs = val; continue; }
        const auto dot = key.find('.');
        if (dot == std::string::npos) return fail("expected block.PART=value: " + a);
        const std::string block = key.substr(0, dot), part = key.substr(dot + 1);
        int b = -1;
        if (block == "sources") b = Tuning::Sources;
        else if (block == "bd") b = Tuning::Bd;
        else if (block == "sdcp" || block == "sd" || block == "cp") b = Tuning::SdCp;
        else if (block == "metals") b = Tuning::Metals;
        else return fail("unknown block " + block);
        t.parts[b].push_back({ part, val });
    }

    Engine e;
    std::string err;
    if (!e.prepare(44100, t, &err)) return fail(err);
    e.setControls(0.5f, 0.0f, 1.0f);
    const int lat = e.latencySamples(), n = (int)(seconds * 44100) + lat, block = 512;
    std::vector<float> main(block), own[4], out;
    for (auto& o : own) o.resize(block);
    float* ptr[4] = { own[0].data(), own[1].data(), own[2].data(), own[3].data() };
    for (int pos = 0; pos < n; pos += block) {
        const int len = std::min(block, n - pos);
        if (pos == 0) e.trigger(v->mask, 0);
        e.process(main.data(), ptr, len);
        for (int i = 0; i < len; ++i) if (pos + i >= lat) out.push_back(own[v->out][i]);
    }
    writeWavFloat(argv[3], out, 44100);
    return 0;
}
