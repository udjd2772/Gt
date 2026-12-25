#include "GUI/Panels.h"

namespace sfim {

void LevelMeter::push(float peak) {
    level = std::max(peak, level * 0.82f);
    repaint();
}

void LevelMeter::paint(juce::Graphics& g) {
    g.fillAll(juce::Colours::black);
    const float db = static_cast<float>(gainToDb(level));
    const float fill = juce::jlimit(0.0f, 1.0f, (db + 60.0f) / 60.0f);
    auto area = getLocalBounds().toFloat().reduced(1);
    g.setColour(db > -1.5f ? juce::Colours::red : db > -12.0f ? juce::Colours::orange : juce::Colours::limegreen);
    g.fillRect(area.removeFromBottom(area.getHeight() * fill));
}

PlayPanel::PlayPanel(Processor& p)
    : processor(p), keys(p.keyboard, juce::MidiKeyboardComponent::horizontalKeyboard) {
    for (int i = 0; i < kNumParams; ++i) {
        auto& k = knobs[size_t(i)];
        k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        k.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 72, 18);
        addAndMakeVisible(k);
        names[size_t(i)].setText(kParamInfo[size_t(i)].name, juce::dontSendNotification);
        names[size_t(i)].setJustificationType(juce::Justification::centred);
        addAndMakeVisible(names[size_t(i)]);
        attachments.push_back(std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
            processor.state, kParamInfo[size_t(i)].id, k));
        k.setDoubleClickReturnValue(true, kParamInfo[size_t(i)].def);
    }
    polyphony.addItemList({"64", "128", "256", "384"}, 1);
    polyAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(processor.state, "Polyphony", polyphony);
    channel.addItem("Omni", 1);
    for (int c = 1; c <= 16; ++c) channel.addItem(juce::String(c), c + 1);
    channel.onChange = [this] {
        if (auto* param = processor.state.getParameter("MidiChannel"))
            param->setValueNotifyingHost(param->convertTo0to1(float(channel.getSelectedId() - 1)));
    };
    instrument.onChange = [this] {
        juce::String error;
        const int index = instrument.getSelectedId() - 1;
        if (index >= 0 && !processor.loadPreset(index, error)) status.setText(error, juce::dontSendNotification);
    };
    instrumentLabel.setText("Instrument", juce::dontSendNotification);
    polyphonyLabel.setText("Polyphony", juce::dontSendNotification);
    channelLabel.setText("MIDI Ch", juce::dontSendNotification);
    panic.onClick = [this] { processor.keyboard.allNotesOff(0); processor.engine.panic(); };
    for (auto* c : std::initializer_list<juce::Component*>{&instrument, &polyphony, &channel, &instrumentLabel, &polyphonyLabel,
                                                          &channelLabel, &status, &meterL, &meterR, &panic, &keys})
        addAndMakeVisible(c);
    keys.setAvailableRange(21, 108);
    keys.setOctaveForMiddleC(4);
    refreshInstruments();
    startTimerHz(30);
}

void PlayPanel::refreshInstruments() {
    instrument.clear(juce::dontSendNotification);
    const auto& all = processor.presets().all();
    for (size_t i = 0; i < all.size(); ++i)
        instrument.addItem(juce::String::fromUTF8(all[i].name.c_str()), int(i) + 1);
    seenPresets = processor.presets().revision();
    seenRevision = -1;
}

void PlayPanel::timerCallback() {
    if (processor.presets().revision() != seenPresets) refreshInstruments();
    if (processor.instrumentRevision() != seenRevision) {
        seenRevision = processor.instrumentRevision();
        instrument.setText(processor.currentInstrument(), juce::dontSendNotification);
    }
    channel.setSelectedId(int(processor.state.getRawParameterValue("MidiChannel")->load()) + 1, juce::dontSendNotification);
    meterL.push(processor.engine.peakLeft());
    meterR.push(processor.engine.peakRight());
    const auto count = processor.midiEventCount();
    midiHold = count != seenMidi ? 10 : std::max(0, midiHold - 1);
    seenMidi = count;
    const auto m = processor.lastMidiMessage();
    juce::String s;
    s << "CPU " << juce::String(processor.cpuLoad() * 100.0, 1) << "%   Voices " << processor.engine.activeVoices()
      << " / " << processor.engine.polyphony() << "   " << (processor.engine.usingAvx2() ? "AVX2" : "Scalar")
      << " + " << processor.engine.workers() << " workers   Audio "
      << (processor.getSampleRate() > 0 ? juce::String(processor.getSampleRate(), 0) + " Hz / " + juce::String(processor.getBlockSize()) : juce::String("stopped"))
      << "   MIDI " << (midiHold > 0 ? "* " : "- ")
      << juce::String::formatted("%02X %02X %02X", int(m & 255), int((m >> 8) & 255), int((m >> 16) & 255));
    status.setText(s, juce::dontSendNotification);
}

void PlayPanel::resized() {
    auto r = getLocalBounds().reduced(10);
    auto top = r.removeFromTop(28);
    instrumentLabel.setBounds(top.removeFromLeft(80));
    instrument.setBounds(top.removeFromLeft(300));
    top.removeFromLeft(16);
    polyphonyLabel.setBounds(top.removeFromLeft(70));
    polyphony.setBounds(top.removeFromLeft(80));
    top.removeFromLeft(16);
    channelLabel.setBounds(top.removeFromLeft(60));
    channel.setBounds(top.removeFromLeft(80));
    panic.setBounds(top.removeFromRight(70));
    status.setBounds(r.removeFromTop(28));
    keys.setBounds(r.removeFromBottom(110));
    keys.setKeyWidth(std::max(10.0f, float(keys.getWidth()) / 52.0f));
    r.removeFromBottom(8);
    auto meters = r.removeFromRight(40);
    meterL.setBounds(meters.removeFromLeft(18));
    meters.removeFromLeft(4);
    meterR.setBounds(meters);
    constexpr int columns = 5;
    const int rows = (kNumParams + columns - 1) / columns;
    const int w = r.getWidth() / columns, h = r.getHeight() / rows;
    for (int i = 0; i < kNumParams; ++i) {
        juce::Rectangle<int> cell(r.getX() + (i % columns) * w, r.getY() + (i / columns) * h, w, h);
        names[size_t(i)].setBounds(cell.removeFromTop(18));
        knobs[size_t(i)].setBounds(cell);
    }
}

} // namespace sfim
