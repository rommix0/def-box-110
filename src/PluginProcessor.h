#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include "Machine.h"
#include "Midi.h"

class DefBoxProcessor : public juce::AudioProcessor
{
public:
    DefBoxProcessor();

    void prepareToPlay(double sampleRate, int) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "Def Box 110"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    // Panel interface (message thread).
    bool pushKeys(const defbox::KeyEvent* e, int n);  // one thread (the panel's); false if full (nothing queued)
    defbox::Display display() const { return machine.display(); }
    std::atomic<bool> uiHostDriven { false };         // the DAW drives the sequencer (TEMPO dimmed)
    std::atomic<bool> uiKeysActive { true };          // START/STOP do something

    juce::AudioProcessorValueTreeState apvts;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static constexpr int kFormat = 1;                 // the saved memory's format

    defbox::Machine machine;
    defbox::AccentOut accentOut;

    // Key events from the panel: one writer (message thread), one reader (audio thread).
    static constexpr int kKeyQueue = 256;
    juce::AbstractFifo keyFifo { kKeyQueue };
    std::array<defbox::KeyEvent, kKeyQueue> keyQueue {};
    std::array<defbox::KeyEvent, kKeyQueue> keyBlock {};

    std::array<defbox::NoteEvent, 2 * defbox::Engine::kQueue + 2> notes {};
    bool wasRunning = false;
    int lastClock = -1;

    std::atomic<float>* pTempo = nullptr; std::atomic<float>* pBalance = nullptr;
    std::atomic<float>* pAccent = nullptr; std::atomic<float>* pVolume = nullptr;
    std::atomic<float>* pSeqMode = nullptr;
    std::atomic<float>* pOwn[4] = {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(DefBoxProcessor)
};
