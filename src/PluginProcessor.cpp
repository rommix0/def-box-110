#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace defbox;

juce::AudioProcessorValueTreeState::ParameterLayout DefBoxProcessor::createLayout()
{
    using F = juce::AudioParameterFloat;
    using C = juce::AudioParameterChoice;
    using ID = juce::ParameterID;
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    juce::NormalisableRange<float> tempo(45.0f, 300.0f);
    tempo.setSkewForCentre(120.0f);                    // 120 BPM in the middle of the knob
    l.add(std::make_unique<F>(ID { "tempo", 1 }, "Tempo", tempo, 120.0f, juce::AudioParameterFloatAttributes().withLabel("BPM")));
    l.add(std::make_unique<F>(ID { "balance", 1 }, "Balance", 0.0f, 1.0f, 0.5f));
    l.add(std::make_unique<F>(ID { "accent", 1 }, "Accent", 0.0f, 1.0f, 0.5f));
    l.add(std::make_unique<F>(ID { "volume", 1 }, "Volume", 0.0f, 1.0f, 0.8f));
    l.add(std::make_unique<C>(ID { "seqmode", 1 }, "Sequencer", juce::StringArray { "INT", "HOST", "OFF" }, 1));
    for (auto [id, name] : { std::pair { "out_bd", "BD Output" }, std::pair { "out_sd", "SD Output" },
                             std::pair { "out_cp", "CP Output" }, std::pair { "out_metals", "Metals Output" } })
        l.add(std::make_unique<C>(ID { id, 1 }, name, juce::StringArray { "MAIN", "OWN" }, 0));
    return l;
}

DefBoxProcessor::DefBoxProcessor()
    : AudioProcessor(BusesProperties()
                         .withOutput("Main", juce::AudioChannelSet::stereo(), true)
                         .withOutput("BD", juce::AudioChannelSet::stereo(), false) // extra outputs start disabled;
                         .withOutput("SD", juce::AudioChannelSet::stereo(), false) // the DAW enables them
                         .withOutput("CP", juce::AudioChannelSet::stereo(), false)
                         .withOutput("Metals", juce::AudioChannelSet::stereo(), false)),
      apvts(*this, nullptr, "DefBox110", createLayout())
{
    pTempo = apvts.getRawParameterValue("tempo");
    pBalance = apvts.getRawParameterValue("balance");
    pAccent = apvts.getRawParameterValue("accent");
    pVolume = apvts.getRawParameterValue("volume");
    pSeqMode = apvts.getRawParameterValue("seqmode");
    const char* ownIds[4] = { "out_bd", "out_sd", "out_cp", "out_metals" }; // Out order: BD, SD, CP, Metals
    for (int v = 0; v < 4; ++v) pOwn[v] = apvts.getRawParameterValue(ownIds[v]);
}

bool DefBoxProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    if (layouts.outputBuses.size() != 5) return false;
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo()) return false;
    for (int b = 1; b < 5; ++b) {
        const auto set = layouts.getChannelSet(false, b);
        if (!set.isDisabled() && set != juce::AudioChannelSet::stereo()) return false;
    }
    return true;
}

void DefBoxProcessor::prepareToPlay(double sampleRate, int)
{
    machine.prepare(sampleRate);
    accentOut.prepare(sampleRate);
    setLatencySamples(machine.latencySamples());
    wasRunning = false;
}

bool DefBoxProcessor::pushKeys(const KeyEvent* e, int n)
{
    if (n <= 0) return true;
    if (keyFifo.getFreeSpace() < n) return false;
    const auto w = keyFifo.write(n);
    for (int i = 0; i < w.blockSize1; ++i) keyQueue[(size_t)(w.startIndex1 + i)] = e[i];
    for (int i = 0; i < w.blockSize2; ++i) keyQueue[(size_t)(w.startIndex2 + i)] = e[w.blockSize1 + i];
    return true;
}

void DefBoxProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    if (n == 0) {                                      // a host's parameter flush: queued keys and MIDI wait for audio
        midi.clear();
        return;
    }

    // The panel's key events, all at the block's start.
    int nKeys = 0;
    {
        const auto r = keyFifo.read(keyFifo.getNumReady());
        for (int i = 0; i < r.blockSize1; ++i) keyBlock[(size_t)nKeys++] = keyQueue[(size_t)(r.startIndex1 + i)];
        for (int i = 0; i < r.blockSize2; ++i) keyBlock[(size_t)nKeys++] = keyQueue[(size_t)(r.startIndex2 + i)];
        for (int i = 0; i < nKeys; ++i) keyBlock[(size_t)i].offset = 0;
    }

    // MIDI in plays the voices directly (never writes). At most 256 notes a block.
    int nMidi = 0;
    for (const auto m : midi) {
        const auto msg = m.getMessage();
        if (!msg.isNoteOn() || nMidi >= 256) continue;
        if (const uint8_t h = hitForNote(msg.getNoteNumber(), msg.getVelocity())) {
            machine.playHit(h, m.samplePosition);
            ++nMidi;
        }
    }
    midi.clear();

    machine.setControls(pBalance->load(), pAccent->load(), pVolume->load());
    machine.setTempo(pTempo->load());
    const int clock = juce::jlimit(0, 2, (int)pSeqMode->load());
    machine.setClock((Clock)clock);

    // The DAW's transport. Valid only when it reports tempo, position and play state.
    HostTime host { false, false, 0.0, 0.0, false, 0.0, 0.0 };
    if (auto* head = getPlayHead())
        if (auto pos = head->getPosition()) {
            const auto bpm = pos->getBpm();
            const auto ppq = pos->getPpqPosition();
            host = { bpm.hasValue() && ppq.hasValue(), pos->getIsPlaying(), ppq.orFallback(0.0), bpm.orFallback(0.0), false, 0.0, 0.0 };
            if (const auto loop = pos->getLoopPoints(); loop.hasValue() && pos->getIsLooping()) {
                host.looping = true;
                host.loopStart = loop->ppqStart;
                host.loopEnd = loop->ppqEnd;
            }
        }

    // Main plus each voice switched to OWN whose output the DAW has enabled; the others stay in Main.
    buffer.clear();
    auto mainBus = getBusBuffer(buffer, false, 0);
    float* own[4] = {};
    for (int v = 0; v < 4; ++v)
        if (auto* bus = getBus(false, v + 1); pOwn[v]->load() > 0.5f && bus != nullptr && bus->isEnabled() && bus->getNumberOfChannels() == 2)
            own[v] = getBusBuffer(buffer, false, v + 1).getWritePointer(0);

    machine.process(mainBus.getWritePointer(0), own, n, keyBlock.data(), nKeys, &host);
    for (int ch = 1; ch < mainBus.getNumChannels(); ++ch) mainBus.copyFrom(ch, 0, mainBus, 0, 0, n);
    for (int v = 0; v < 4; ++v)
        if (own[v] != nullptr) {
            auto ob = getBusBuffer(buffer, false, v + 1);
            ob.copyFrom(1, 0, ob, 0, 0, n);
        }

    // The accent note (ACC TRIG OUT): every accented hit the sequencer or the keys sounded.
    auto& seq = machine.sequencer();                   // audio thread, after process(): safe
    const bool running = seq.running();
    int nNotes = 0;
    if ((wasRunning && !running) || (lastClock >= 0 && clock != lastClock)) nNotes = accentOut.flush(notes.data());
    int nHits = 0;
    const Fired* hits = machine.lastHits(nHits);
    nNotes += accentOut.process(hits, nHits, n, notes.data() + nNotes);
    for (int i = 0; i < nNotes; ++i) {
        const auto& e = notes[(size_t)i];
        midi.addEvent(e.on ? juce::MidiMessage::noteOn(kAccentChannel, kAccentNote, (juce::uint8)kAccentVelocity)
                           : juce::MidiMessage::noteOff(kAccentChannel, kAccentNote),
                      juce::jlimit(0, n - 1, e.offset));
    }
    wasRunning = running;
    lastClock = clock;

    uiHostDriven = seq.hostDriving();
    uiKeysActive = machine.mode() == Mode::StepWrite || (clock != (int)Clock::Off && !seq.hostDriving());
}

void DefBoxProcessor::getStateInformation(juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    state.setProperty("memory", juce::String(machine.toHex()), nullptr);
    state.setProperty("format", kFormat, nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary(*xml, dest);
}

void DefBoxProcessor::setStateInformation(const void* data, int size)
{
    auto xml = getXmlFromBinary(data, size);
    if (xml == nullptr || !xml->hasTagName(apvts.state.getType())) return;
    auto state = juce::ValueTree::fromXml(*xml);
    // A newer format than this build knows, or memory that doesn't parse: keep the patterns we have.
    const int format = state.getProperty("format", kFormat);
    const auto mem = state.getProperty("memory").toString();
    if (format > kFormat || !machine.fromHex(mem.toStdString())) {
        DBG("Def Box 110: saved patterns not loaded (format " << format << "); kept the current ones");
    }
    state.removeProperty("memory", nullptr);
    state.removeProperty("format", nullptr);
    apvts.replaceState(state);
}

juce::AudioProcessorEditor* DefBoxProcessor::createEditor() { return new DefBoxEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new DefBoxProcessor(); }
