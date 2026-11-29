// Smoke test for the JUCE processor and editor: parameters, buses, keys, MIDI in and out, saved state, CPU.
// Prints ALL PASS and exits 0, or lists failures and exits 1.
#include "../src/PluginProcessor.h"
#include "../src/PluginEditor.h"
#include <BinaryData.h>
#include <array>
#include <cstdio>
#include <vector>

using namespace defbox;

static int failures = 0;
#define CHECK(cond, msg) do { if (!(cond)) { ++failures; std::printf("FAIL: %s (%s)\n", msg, #cond); } } while (0)

// Peak of the main output over several blocks (2-channel buffer: main only).
static float renderPeak(DefBoxProcessor& p, int blocks, juce::MidiBuffer midi = {}, int block = 512)
{
    juce::AudioBuffer<float> buf(2, block);
    float peak = 0;
    for (int b = 0; b < blocks; ++b) {
        buf.clear();
        p.processBlock(buf, midi);
        midi.clear();
        peak = juce::jmax(peak, buf.getMagnitude(0, 0, block));
        CHECK(buf.getMagnitude(1, 0, block) == buf.getMagnitude(0, 0, block), "right channel mirrors left");
    }
    return peak;
}

// Peak per channel over several blocks of a multi-channel buffer (all output buses together).
static std::vector<float> renderChannels(DefBoxProcessor& p, int channels, int blocks, juce::MidiBuffer midi = {})
{
    juce::AudioBuffer<float> buf(channels, 512);
    std::vector<float> peak((size_t)channels, 0.0f);
    for (int b = 0; b < blocks; ++b) {
        buf.clear();
        p.processBlock(buf, midi);
        midi.clear();
        for (int c = 0; c < channels; ++c) peak[(size_t)c] = juce::jmax(peak[(size_t)c], buf.getMagnitude(c, 0, 512));
    }
    return peak;
}

static juce::AudioProcessor::BusesLayout layoutOf(juce::AudioChannelSet main, std::array<juce::AudioChannelSet, 4> extra)
{
    juce::AudioProcessor::BusesLayout l;
    l.outputBuses.add(main);
    for (auto& e : extra) l.outputBuses.add(e);
    return l;
}

static void setChoice(DefBoxProcessor& p, const char* id, int index)
{
    auto* param = p.apvts.getParameter(id);
    param->setValueNotifyingHost(param->convertTo0to1((float)index));
}

// Key presses through the processor's FIFO: each pair is (key, down).
static void keys(DefBoxProcessor& p, std::initializer_list<std::pair<Key, bool>> ev)
{
    std::vector<KeyEvent> v;
    for (auto [k, d] : ev) v.push_back({ 0, k, d });
    CHECK(p.pushKeys(v.data(), (int)v.size()), "keys queued");
}
static void tap(DefBoxProcessor& p, Key k) { keys(p, { { k, true }, { k, false } }); }

// MIDI the processor sent in one block.
struct Note { int at; bool on; int note, vel, ch; };
static std::vector<Note> renderMidi(DefBoxProcessor& p, int block, juce::MidiBuffer in = {})
{
    juce::AudioBuffer<float> buf(2, block);
    buf.clear();
    p.processBlock(buf, in);
    std::vector<Note> v;
    for (const auto m : in) {
        const auto msg = m.getMessage();
        if (msg.isNoteOnOrOff())
            v.push_back({ m.samplePosition, msg.isNoteOn(), msg.getNoteNumber(), msg.getVelocity(), msg.getChannel() });
    }
    return v;
}

static std::string memoryOf(DefBoxProcessor& p)
{
    juce::MemoryBlock st;
    p.getStateInformation(st);
    auto xml = juce::AudioProcessor::getXmlFromBinary(st.getData(), (int)st.getSize());
    return xml ? xml->getStringAttribute("memory").toStdString() : std::string();
}

static juce::MemoryBlock stateWith(DefBoxProcessor& p, const char* attr, const juce::String& value)
{
    juce::MemoryBlock st;
    p.getStateInformation(st);
    auto xml = juce::AudioProcessor::getXmlFromBinary(st.getData(), (int)st.getSize());
    xml->setAttribute(attr, value);
    juce::MemoryBlock out;
    juce::AudioProcessor::copyXmlToBinary(*xml, out);
    return out;
}

// A DAW transport: 120 BPM, position advanced by the caller.
struct FakeHead : juce::AudioPlayHead
{
    double ppq = 0.0, bpm = 120.0;
    bool playing = true;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm(bpm);
        info.setPpqPosition(ppq);
        info.setIsPlaying(playing);
        return info;
    }
};

// STEP WRITE on pattern A1, then BD on step 1: the instrument key picks the row, START writes a note.
static void writeA1Kick(DefBoxProcessor& p)
{
    keys(p, { { Key::Shift, true }, { Key::N4, true }, { Key::N4, false }, { Key::Shift, false } });
    tap(p, Key::Bank);
    tap(p, Key::Bank);
    tap(p, Key::N1);
    tap(p, Key::BD);
    tap(p, Key::Start);
    renderPeak(p, 1);
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInit;

    // assets
    {
        auto logo = juce::Drawable::createFromImageData(BinaryData::defbox_logo_svg, BinaryData::defbox_logo_svgSize);
        CHECK(logo != nullptr, "embedded logo loads");
        auto decal = juce::Drawable::createFromImageData(BinaryData::myrtle_decal_svg, BinaryData::myrtle_decal_svgSize);
        CHECK(decal != nullptr, "embedded Myrtle decal loads");
        for (bool bold : { false, true }) {
            auto tf = panelTypeface(bold);
            CHECK(tf != nullptr && tf->getName() == "D-DIN", "embedded D-DIN loads");
        }
    }

    // params
    {
        DefBoxProcessor p;
        for (const char* id : { "tempo", "balance", "accent", "volume", "seqmode", "out_bd", "out_sd", "out_cp", "out_metals" })
            CHECK(p.apvts.getParameter(id) != nullptr, id);
        CHECK(p.apvts.getRawParameterValue("tempo")->load() == 120.0f, "tempo defaults to 120 BPM");
        CHECK(std::abs(p.apvts.getParameter("tempo")->getValue() - 0.5f) < 0.01f, "120 BPM sits in the middle of the knob");
        CHECK(p.apvts.getRawParameterValue("seqmode")->load() == 1.0f, "sequencer defaults to HOST");
        for (const char* id : { "out_bd", "out_sd", "out_cp", "out_metals" })
            CHECK(p.apvts.getRawParameterValue(id)->load() == 0.0f, "outputs default to MAIN");
        CHECK(p.getName() == "Def Box 110", "name");
        CHECK(p.acceptsMidi() && p.producesMidi(), "MIDI in and out");
    }

    // midi_in_sounds
    {
        DefBoxProcessor p;
        p.prepareToPlay(44100, 512);
        CHECK(renderPeak(p, 4) < 1e-6f, "silent at rest");
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)64), 10);
        CHECK(renderPeak(p, 8, midi) > 0.005f, "MIDI note 36 plays the kick");
        DefBoxProcessor q;
        q.prepareToPlay(44100, 512);
        juce::MidiBuffer other;
        other.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8)127), 10);
        CHECK(renderPeak(q, 8, other) < 1e-6f, "note 60 plays nothing");
        setChoice(q, "seqmode", 2);
        juce::MidiBuffer off;
        off.addEvent(juce::MidiMessage::noteOn(1, 38, (juce::uint8)64), 0);
        CHECK(renderPeak(q, 8, off) > 0.005f, "MIDI plays with the sequencer OFF too");
    }

    // keys_play_pattern
    {
        DefBoxProcessor p;
        p.prepareToPlay(44100, 512);
        setChoice(p, "seqmode", 0);
        renderPeak(p, 1);
        CHECK(p.display().bank == 2 && p.display().number == 1, "starts on C1");
        tap(p, Key::Start);
        CHECK(renderPeak(p, 40) > 0.05f, "START from the panel plays C1");
        tap(p, Key::Stop);
        bool more = false;                                      // C1 accents steps 5 and 13 of every bar
        for (int b = 0; b < 200; ++b) for (const auto& n : renderMidi(p, 512)) more |= n.on;
        CHECK(!more, "STOP stops: no more accented steps");
    }

    // accent_note_out
    {
        DefBoxProcessor p;
        p.prepareToPlay(44100, 512);
        setChoice(p, "seqmode", 0);
        tap(p, Key::Start);
        int ons = 0, offs = 0, open = 0;
        bool bad = false;
        for (int b = 0; b < 200; ++b)
            for (const auto& n : renderMidi(p, 512)) {
                bad |= n.note != 60 || n.ch != 1 || (n.on && n.vel != 127);
                if (n.on) { ++ons; bad |= open != 0; open = 1; }
                else { ++offs; bad |= open != 1; open = 0; }
            }
        CHECK(ons >= 2 && !bad, "accented steps send note 60, velocity 127, channel 1, each with its note-off");
        CHECK(offs >= ons - 1, "note-offs follow");

        DefBoxProcessor q;
        q.prepareToPlay(44100, 512);
        setChoice(q, "seqmode", 2);
        juce::MidiBuffer in;
        in.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)127), 5);
        bool echoed = false;
        for (const auto& n : renderMidi(q, 512, in)) echoed |= n.on;
        for (int b = 0; b < 4; ++b) for (const auto& n : renderMidi(q, 512)) echoed |= n.on;
        CHECK(!echoed, "MIDI-in accents are not echoed");

        DefBoxProcessor r;
        r.prepareToPlay(44100, 512);
        setChoice(r, "seqmode", 2);
        keys(r, { { Key::Accent, true }, { Key::BD, true }, { Key::BD, false }, { Key::Accent, false } });
        bool sent = false;
        for (const auto& n : renderMidi(r, 512)) sent |= n.on && n.note == 60;
        CHECK(sent, "an accented hit from the panel's keys sends the note");
    }

    // stop_flushes_note: an accent whose note-off would fall in the next block; STOP there ends it at once
    {
        DefBoxProcessor p;
        p.prepareToPlay(44100, 256);
        setChoice(p, "seqmode", 0);
        tap(p, Key::Start);
        int onAt = -1;
        for (int b = 0; b < 400 && onAt < 0; ++b)
            for (const auto& n : renderMidi(p, 256)) if (n.on) onAt = n.at; // its 10 ms note-off falls in a later block
        CHECK(onAt >= 0, "an accent");
        tap(p, Key::Stop);
        const auto v = renderMidi(p, 256);
        CHECK(v.size() == 1 && !v[0].on && v[0].at == 0, "STOP ends the note at the block's start");
    }

    // routing
    {
        DefBoxProcessor p;
        const auto st = juce::AudioChannelSet::stereo();
        CHECK(p.setBusesLayout(layoutOf(st, { st, st, st, st })), "five stereo buses");
        p.prepareToPlay(44100, 512);
        setChoice(p, "out_bd", 1);
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)64), 0);
        auto pk = renderChannels(p, 10, 8, midi);
        CHECK(pk[2] > 0.005f && pk[3] == pk[2], "BD OWN: the kick on the BD bus, both channels");
        CHECK(pk[0] < 1e-6f, "and not in Main");

        // own_disabled_bus_stays_in_main
        DefBoxProcessor q;
        const auto off = juce::AudioChannelSet::disabled();
        CHECK(q.setBusesLayout(layoutOf(st, { off, st, st, st })), "BD bus disabled");
        q.prepareToPlay(44100, 512);
        setChoice(q, "out_bd", 1);
        auto qk = renderChannels(q, 8, 8, midi);
        CHECK(qk[0] > 0.005f, "OWN with its bus disabled: the kick stays in Main");

        // mono_main
        DefBoxProcessor m;
        CHECK(m.setBusesLayout(layoutOf(juce::AudioChannelSet::mono(), { off, off, off, off })), "mono main accepted");
        m.prepareToPlay(44100, 512);
        auto mk = renderChannels(m, 1, 8, midi);
        CHECK(mk[0] > 0.005f, "mono main sounds");
    }

    // host_sync
    {
        DefBoxProcessor p;
        FakeHead head;
        p.setPlayHead(&head);
        p.prepareToPlay(44100, 512);
        float peak = 0;
        for (int b = 0; b < 40; ++b) {
            peak = juce::jmax(peak, renderPeak(p, 1));
            head.ppq += 512.0 / 44100.0 * 2.0;
        }
        CHECK(peak > 0.05f, "HOST: the DAW's transport runs C1 without START");
        CHECK(p.uiHostDriven.load(), "uiHostDriven while the DAW plays");
        CHECK(!p.uiKeysActive.load(), "START/STOP inactive while the DAW drives (outside STEP WRITE)");
        setChoice(p, "seqmode", 0);
        renderPeak(p, 1);
        CHECK(!p.uiHostDriven.load() && p.uiKeysActive.load(), "INT: tempo knob and START/STOP active");
        setChoice(p, "seqmode", 2);
        renderPeak(p, 1);
        CHECK(!p.uiKeysActive.load(), "OFF: START/STOP inactive outside STEP WRITE");
        keys(p, { { Key::Shift, true }, { Key::N4, true }, { Key::N4, false }, { Key::Shift, false } });
        renderPeak(p, 1);
        CHECK(p.uiKeysActive.load(), "OFF but STEP WRITE: START/STOP write");
    }

    // state_round_trip
    {
        DefBoxProcessor p;
        p.prepareToPlay(44100, 512);
        writeA1Kick(p);
        setChoice(p, "out_cp", 1);
        const auto mem = memoryOf(p);
        CHECK(mem.size() > 100, "memory saved");
        juce::MemoryBlock st;
        p.getStateInformation(st);
        DefBoxProcessor q;
        q.prepareToPlay(44100, 512);
        q.setStateInformation(st.getData(), (int)st.getSize());
        renderPeak(q, 1);
        CHECK(memoryOf(q) == mem, "patterns restored");
        CHECK(q.apvts.getRawParameterValue("out_cp")->load() == 1.0f, "CP OWN restored");

        // state_before_prepare
        DefBoxProcessor r;
        r.setStateInformation(st.getData(), (int)st.getSize());
        r.prepareToPlay(48000, 512);
        CHECK(memoryOf(r) == mem, "a session restored before prepareToPlay keeps its patterns");

        // state_bad_memory_kept / state_newer_format_kept
        for (auto [attr, value] : { std::pair { "memory", juce::String("zz") }, std::pair { "format", juce::String("2") } }) {
            DefBoxProcessor s;
            s.prepareToPlay(44100, 512);             // empty A1, unlike p's save
            const auto before = memoryOf(s);
            const auto bad = stateWith(p, attr, value);
            setChoice(s, "out_cp", 0);
            s.setStateInformation(bad.getData(), (int)bad.getSize());
            renderPeak(s, 1);
            CHECK(memoryOf(s) == before, "a bad memory or a newer format leaves the patterns alone");
            CHECK(s.apvts.getRawParameterValue("out_cp")->load() == 1.0f, "but the parameters load");
        }
    }

    // reprepare_keeps_memory
    {
        DefBoxProcessor p;
        p.prepareToPlay(44100, 512);
        writeA1Kick(p);
        keys(p, { { Key::Shift, true }, { Key::N2, true }, { Key::N2, false }, { Key::Shift, false } }); // PATTERN PLAY
        setChoice(p, "seqmode", 0);
        tap(p, Key::Start);
        renderPeak(p, 10);
        const auto mem = memoryOf(p);
        p.prepareToPlay(44100, 512);
        p.prepareToPlay(96000, 1024);
        CHECK(memoryOf(p) == mem, "prepareToPlay twice keeps the patterns");
        CHECK(p.getLatencySamples() > 0, "latency reported at the new rate");
        juce::MidiBuffer midi;
        midi.addEvent(juce::MidiMessage::noteOn(1, 36, (juce::uint8)64), 0);
        CHECK(renderPeak(p, 8, midi) > 0.005f, "still sounds at 96 kHz");
    }

    // zero_sample_block_keeps_keys: a host may call processBlock with 0 samples; queued keys and MIDI wait
    {
        DefBoxProcessor p;
        p.prepareToPlay(44100, 512);
        setChoice(p, "seqmode", 0);
        keys(p, { { Key::Shift, true }, { Key::N4, true }, { Key::N4, false }, { Key::Shift, false } });
        juce::AudioBuffer<float> empty(2, 0);
        juce::MidiBuffer midi;
        p.processBlock(empty, midi);
        renderPeak(p, 1);
        CHECK(p.display().mode == Mode::StepWrite, "keys queued before a 0-sample block still arrive");
    }

    // editor_keys: the panel's keys reach the machine; sticky SHIFT works
    {
        DefBoxProcessor p;
        p.prepareToPlay(44100, 512);
        setChoice(p, "seqmode", 0);
        std::unique_ptr<DefBoxEditor> ed(dynamic_cast<DefBoxEditor*>(p.createEditor()));
        ed->keyDown(Key::Start, false);
        ed->keyUp(Key::Start);
        CHECK(renderPeak(p, 40) > 0.05f, "START on the panel plays C1");
        ed->keyDown(Key::Stop, false);
        ed->keyUp(Key::Stop);
        ed->keyDown(Key::Shift, false);
        ed->keyUp(Key::Shift);
        CHECK(ed->keyLit(Key::Shift), "SHIFT clicked alone stays lit");
        ed->keyDown(Key::N4, false);
        ed->keyUp(Key::N4);
        CHECK(!ed->keyLit(Key::Shift), "and goes out after the next key");
        renderPeak(p, 2);
        CHECK(p.display().mode == Mode::StepWrite, "sticky SHIFT, then 4: STEP WRITE");
    }

    // editor_space: Space is START only when START does something
    {
        DefBoxProcessor p;
        p.prepareToPlay(44100, 512);
        setChoice(p, "seqmode", 2);
        renderPeak(p, 1);
        std::unique_ptr<juce::AudioProcessorEditor> ed(p.createEditor());
        CHECK(!ed->keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)), "OFF: Space is passed on to the DAW");
        setChoice(p, "seqmode", 0);
        renderPeak(p, 1);
        CHECK(ed->keyPressed(juce::KeyPress(juce::KeyPress::spaceKey)), "INT: Space is START");
        CHECK(renderPeak(p, 40) > 0.05f, "and plays");
    }

    // editor_close_releases_keys: 7 + BD latched in TAP WRITE would erase the BD row; closing the panel lets go
    {
        DefBoxProcessor p;
        p.prepareToPlay(44100, 512);
        setChoice(p, "seqmode", 0);
        keys(p, { { Key::Shift, true }, { Key::N4, true }, { Key::N4, false }, { Key::Shift, false } });
        tap(p, Key::Bank);
        tap(p, Key::Bank);
        tap(p, Key::N1);
        tap(p, Key::BD);
        for (int i = 0; i < 16; ++i) tap(p, Key::Start);           // BD on every step of A1
        keys(p, { { Key::Shift, true }, { Key::N5, true }, { Key::N5, false }, { Key::Shift, false } }); // TAP WRITE
        renderPeak(p, 1);
        const auto full = memoryOf(p);
        tap(p, Key::Start);
        renderPeak(p, 1);
        {
            std::unique_ptr<DefBoxEditor> ed(dynamic_cast<DefBoxEditor*>(p.createEditor()));
            ed->keyDown(Key::N7, true);
            ed->keyDown(Key::BD, true);
        }
        renderPeak(p, 2 * 44100 * 2 / 512);                         // two bars at 120 BPM
        CHECK(memoryOf(p) == full, "closing the panel releases latched keys: the BD row is still full");
    }

    // editor_snapshot: the panel as a PNG, for checking the layout (build/renders/panel.png)
    {
        DefBoxProcessor p;
        p.prepareToPlay(44100, 512);
        std::unique_ptr<juce::AudioProcessorEditor> ed(p.createEditor());
        const auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, 1.5f);
        CHECK(img.getWidth() == 1500, "snapshot at 1.5x");
        const auto dir = juce::File::getSpecialLocation(juce::File::currentExecutableFile)
                             .getParentDirectory().getParentDirectory().getParentDirectory().getChildFile("renders");
        dir.createDirectory();
        juce::FileOutputStream out(dir.getChildFile("panel.png"));
        out.setPosition(0);
        out.truncate();
        juce::PNGImageFormat png;
        CHECK(out.openedOk() && png.writeImageToStream(img, out), "panel.png written");
    }

    // cpu: real-time factors at 48 kHz, 512-sample blocks, 10 s of audio each
    {
        auto measure = [](const char* what, int seqmode, bool pressStart, int retriggerEvery, bool onceAtStart) {
            DefBoxProcessor p;
            p.prepareToPlay(48000, 512);
            setChoice(p, "seqmode", seqmode);
            if (pressStart) tap(p, Key::Start);
            juce::AudioBuffer<float> buf(2, 512);
            const int blocks = 48000 * 10 / 512;
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            for (int b = 0; b < blocks; ++b) {
                juce::MidiBuffer midi;
                const bool fire = (onceAtStart && b == 0)
                               || (retriggerEvery > 0 && (b * 512) / retriggerEvery != ((b + 1) * 512) / retriggerEvery);
                if (fire)
                    for (int note : { 36, 38, 39, 42, 46, 49 }) midi.addEvent(juce::MidiMessage::noteOn(1, note, (juce::uint8)127), 0);
                buf.clear();
                p.processBlock(buf, midi);
            }
            const double secs = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
            const double factor = (blocks * 512 / 48000.0) / secs;
            std::printf("cpu, %s: %.2fx real time\n", what, factor);
            return factor;
        };
        // Measured on the reference PC with the snare circuit on a second core: 11.2x, 2.6x, 2.3x. Guarded with room for
        // a busy machine.
        const double once = measure("every voice once, tails decay (piece 1's case)", 2, false, 0, true);
        const double preset = measure("preset C1 playing", 0, true, 0, false);
        const double busy = measure("every voice retriggered every 250 ms (nothing sleeps)", 2, false, 12000, false);
        CHECK(once >= 6.0, "piece 1's case at 6x real time or better");
        CHECK(preset >= 1.8, "preset C1 at 1.8x real time or better");
        CHECK(busy >= 1.6, "every voice every 250 ms at 1.6x real time or better");
    }

    if (failures == 0) std::printf("ALL PASS\n");
    return failures == 0 ? 0 : 1;
}
