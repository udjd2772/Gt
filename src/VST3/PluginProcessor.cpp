#include "VST3/PluginProcessor.h"
#include "GUI/Editor.h"

namespace sfim {

AudioLoader makeJuceAudioLoader() {
    return [](const std::string& path, AudioData& out, std::string& error) {
        const juce::File file(juce::String::fromUTF8(path.c_str()));
        juce::AudioFormatManager formats; // one per call: decoder threads stay independent
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
        if (reader == nullptr) { // NCW and layouts JUCE does not open
            if (!loadWavOrAiff(path, out, error)) return false;
            const auto limit = static_cast<size_t>(out.sampleRate * 60);
            for (auto& c : out.channels)
                if (c.size() > limit) c.resize(limit);
            return true;
        }
        if (reader->numChannels < 1 || reader->numChannels > 32 || reader->lengthInSamples <= 0) {
            error = "unsupported audio layout";
            return false;
        }
        const int n = static_cast<int>(std::min<juce::int64>(reader->lengthInSamples, static_cast<juce::int64>(reader->sampleRate * 60)));
        juce::AudioBuffer<float> buffer(static_cast<int>(reader->numChannels), n);
        if (!reader->read(&buffer, 0, n, 0, true, true)) { error = "decode failed"; return false; }
        // Float files can carry NaN/Inf; one such sample would invalidate the whole profile.
        for (int c = 0; c < buffer.getNumChannels(); ++c) {
            auto* samples = buffer.getWritePointer(c);
            for (int i = 0; i < n; ++i)
                if (!std::isfinite(samples[i])) samples[i] = 0.0f;
        }
        out.sampleRate = reader->sampleRate;
        out.channels.clear();
        for (int c = 0; c < buffer.getNumChannels(); ++c)
            out.channels.emplace_back(buffer.getReadPointer(c), buffer.getReadPointer(c) + n);
        return true;
    };
}

juce::AudioProcessorValueTreeState::ParameterLayout Processor::layout() {
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    for (const auto& p : kParamInfo)
        l.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{p.id, 1}, p.name,
                                                          juce::NormalisableRange<float>(p.min, p.max, 0.001f), p.def));
    l.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"Polyphony", 1}, "Polyphony",
                                                       juce::StringArray{"64", "128", "256", "384"}, 1));
    l.add(std::make_unique<juce::AudioParameterInt>(juce::ParameterID{"MidiChannel", 1}, "MIDI Channel (0 = all)", 0, 16, 0));
    return l;
}

Processor::Processor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      state(*this, nullptr, "SFIM", layout()) {
    for (int i = 0; i < kNumParams; ++i) raw[size_t(i)] = state.getRawParameterValue(kParamInfo[size_t(i)].id);
    const auto dir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                         .getChildFile("SFIM").getChildFile("Instruments");
    library.setDirectory(dir.getFullPathName().toStdString());
    events.reserve(4096);
    loadProfile(makeDefaultPiano());
    startTimer(500);
}

Processor::~Processor() {
    stopTimer();
    job.cancel();
    job.wait();
    engine.release();
}

void Processor::prepareToPlay(double sampleRate, int maximumBlock) {
    Engine::Options o;
    o.sampleRate = sampleRate;
    const int cores = static_cast<int>(std::thread::hardware_concurrency());
    o.workerThreads = isNonRealtime() ? 0 : std::clamp(cores / 2 - 1, 0, 3);
    {
        const std::lock_guard lock(profileMutex);
        engine.prepare(o);
    }
    left.assign(static_cast<size_t>(std::max(maximumBlock, 64)), 0.0);
    right = left;
    load.reset(sampleRate, maximumBlock);
    keyboard.reset();
}

void Processor::releaseResources() { engine.release(); }

bool Processor::isBusesLayoutSupported(const BusesLayout& l) const {
    const auto out = l.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

template <typename Sample>
void Processor::render(juce::AudioBuffer<Sample>& buffer, juce::MidiBuffer& midi) {
    const juce::AudioProcessLoadMeasurer::ScopedTimer timer(load, buffer.getNumSamples());
    const int total = buffer.getNumSamples(), capacity = static_cast<int>(left.size());
    buffer.clear();
    if (capacity == 0 || total == 0) return;
    keyboard.processNextMidiBuffer(midi, 0, total, true); // merges the on-screen keyboard

    for (int i = 0; i < kNumParams; ++i) engine.parameters().set(Param(i), raw[size_t(i)]->load());
    static constexpr int poly[] = {64, 128, 256, 384};
    engine.setPolyphony(poly[juce::jlimit(0, 3, int(state.getRawParameterValue("Polyphony")->load()))]);
    engine.setMidiChannel(int(state.getRawParameterValue("MidiChannel")->load()));

    auto it = midi.begin();
    for (int start = 0; start < total; start += capacity) {
        const int n = std::min(capacity, total - start);
        events.clear();
        for (; it != midi.end(); ++it) {
            const auto m = *it;
            if (m.samplePosition >= start + n) break;
            if (m.numBytes < 2 || m.numBytes > 3 || events.size() >= events.capacity()) continue;
            const MidiEvent e{std::max(0, m.samplePosition - start), m.data[0], m.data[1], m.numBytes > 2 ? m.data[2] : uint8_t(0)};
            events.push_back(e);
            midiCount.fetch_add(1, std::memory_order_relaxed);
            lastMidi.store(uint32_t(e.status) | uint32_t(e.data1) << 8 | uint32_t(e.data2) << 16, std::memory_order_relaxed);
        }
        engine.process(left.data(), right.data(), n, events.data(), int(events.size()));
        if (buffer.getNumChannels() == 1) {
            auto* out = buffer.getWritePointer(0, start);
            for (int i = 0; i < n; ++i) out[i] = static_cast<Sample>(0.5 * (left[size_t(i)] + right[size_t(i)]));
        } else {
            auto* l = buffer.getWritePointer(0, start);
            auto* r = buffer.getWritePointer(1, start);
            for (int i = 0; i < n; ++i) { l[i] = static_cast<Sample>(left[size_t(i)]); r[i] = static_cast<Sample>(right[size_t(i)]); }
        }
    }
    midi.clear();
}

void Processor::processBlock(juce::AudioBuffer<float>& b, juce::MidiBuffer& m) { render(b, m); }
void Processor::processBlock(juce::AudioBuffer<double>& b, juce::MidiBuffer& m) { render(b, m); }

void Processor::loadProfile(const InstrumentProfile& p) {
    std::string error;
    if (!p.validate(error)) return;
    const std::lock_guard lock(profileMutex);
    profile = p;
    ++revision;
    engine.setProfile(std::make_unique<InstrumentProfile>(p));
}

bool Processor::loadPreset(int index, juce::String& error) {
    InstrumentProfile p;
    std::string e;
    if (!library.load(index, p, e)) { error = juce::String::fromUTF8(e.c_str()); return false; }
    loadProfile(p);
    return true;
}

// The state embeds the numeric profile so a DAW project recalls it anywhere.
void Processor::getStateInformation(juce::MemoryBlock& data) {
    auto tree = state.copyState();
    {
        const std::lock_guard lock(profileMutex);
        tree.setProperty("profile", juce::String::fromUTF8(profile.serialize().c_str()), nullptr);
    }
    if (const auto xml = tree.createXml()) copyXmlToBinary(*xml, data);
}

void Processor::setStateInformation(const void* data, int size) {
    const auto xml = getXmlFromBinary(data, size);
    if (xml == nullptr || !xml->hasTagName(state.state.getType())) return;
    auto tree = juce::ValueTree::fromXml(*xml);
    const auto text = tree.getProperty("profile").toString().toStdString();
    tree.removeProperty("profile", nullptr);
    state.replaceState(tree);
    InstrumentProfile p;
    std::string error;
    if (!text.empty() && InstrumentProfile::deserialize(text, p, error)) loadProfile(p);
}

juce::AudioProcessorEditor* Processor::createEditor() { return new Editor(*this); }

} // namespace sfim
