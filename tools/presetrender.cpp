// presetrender: renders each of the 16 presets through the whole machine, for the listening round.
//   presetrender <out_dir>
// 44.1 kHz, own clock at the preset's tempo, balance 0.5, accent 0.5, volume 0.8: four bars, then 2 s of tail,
// written as <out_dir>/C1_rock.wav ... D8_fill_in_2.wav (32-bit float). Exit 1 on failure.
#include "Machine.h"
#include "Presets.h"
#include "wav.h"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

using namespace defbox;

int main(int argc, char** argv)
{
    if (argc < 2) { std::fprintf(stderr, "usage: presetrender <out_dir>\n"); return 1; }
    const std::filesystem::path dir = argv[1];
    std::filesystem::create_directories(dir);
    const int sr = 44100, block = 512;
    for (int i = 0; i < 16; ++i) {
        const Preset& p = preset(i);
        Machine m;
        std::string err;
        if (!m.prepare(sr, {}, &err)) { std::fprintf(stderr, "presetrender: %s\n", err.c_str()); return 1; }
        m.setControls(0.5f, 0.5f, 0.8f);
        m.setClock(Clock::Int);
        m.setTempo(p.bpm);
        m.sequencer().selectPattern(16 + i);
        m.sequencer().start();
        const long long bars = (long long)(4 * 240.0 / p.bpm * sr), total = bars + 2 * sr;
        std::vector<float> out((size_t)total), buf(block);
        for (long long done = 0; done < total; done += block) {
            const int n = (int)std::min<long long>(block, total - done);
            if (done < bars && done + n >= bars) m.sequencer().stop(); // the last bar ends inside this block
            m.process(buf.data(), nullptr, n, nullptr, 0, nullptr);
            std::copy(buf.begin(), buf.begin() + n, out.begin() + done);
        }
        std::string name = std::string(i < 8 ? "C" : "D") + std::to_string(i % 8 + 1) + "_";
        for (const char* c = p.name; *c; ++c) name += std::isalnum((unsigned char)*c) ? (char)std::tolower((unsigned char)*c) : '_';
        writeWavFloat((dir / (name + ".wav")).string().c_str(), out, sr);
        std::printf("%s.wav  %g BPM\n", name.c_str(), p.bpm);
    }
    return 0;
}
