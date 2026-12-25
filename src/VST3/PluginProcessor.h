#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "MeasurementEngine/MeasurementJob.h"
#include "Presets/PresetLibrary.h"
#include "SynthesisEngine/Engine.h"

namespace sfim {

/** Decodes FLAC/OGG (and anything JUCE knows) for the measurement engine. */
AudioLoader makeJuceAudioLoader();

/** The one audio processor shared by the VST3 plugin and the Standalone app. */
class Processor : public juce::AudioProcessor, private juce::Timer {
public:
    Processor();
    ~Processor() override;

    void prepareToPlay(double sampleRate, int maximumBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout&) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlock(juce::AudioBuffer<double>&, juce::MidiBuffer&) override;
    bool supportsDoublePrecisionProcessing() const override { return true; }

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "SFIM Instrument"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 10.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override;
    void setStateInformation(const void*, int) override;

    // ---- message-thread API used by the editor ---------------------------------
    PresetLibrary& presets() { return library; }
    bool loadPreset(int index, juce::String& error);
    void loadProfile(const InstrumentProfile&);
    juce::String currentInstrument() const {
        const std::lock_guard lock(profileMutex);
        return juce::String::fromUTF8(profile.name.c_str());
    }
    int instrumentRevision() const { return revision.load(); }

    MeasurementJob& measurement() { return job; }
    juce::AudioProcessorValueTreeState state;
    juce::MidiKeyboardState keyboard;
    Engine engine;

    void setPolyphony(int voices) { engine.setPolyphony(voices); }
    double cpuLoad() const { return load.getLoadAsProportion(); }
    uint32_t midiEventCount() const { return midiCount.load(); }
    uint32_t lastMidiMessage() const { return lastMidi.load(); }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout layout();
    template <typename Sample> void render(juce::AudioBuffer<Sample>&, juce::MidiBuffer&);
    void timerCallback() override { engine.collectGarbage(); }

    std::array<std::atomic<float>*, kNumParams> raw{};
    PresetLibrary library;
    InstrumentProfile profile;
    mutable std::mutex profileMutex; ///< control threads only, never the audio thread
    std::atomic<int> revision{0};
    MeasurementJob job;
    juce::AudioProcessLoadMeasurer load;
    std::vector<MidiEvent> events;
    std::vector<double> left, right;
    std::atomic<uint32_t> midiCount{0}, lastMidi{0};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Processor)
};

} // namespace sfim
