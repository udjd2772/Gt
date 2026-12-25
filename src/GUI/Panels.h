#pragma once
#include "VST3/PluginProcessor.h"

namespace sfim {

class LevelMeter : public juce::Component {
public:
    void push(float peak);
    void paint(juce::Graphics&) override;
private:
    float level = 0;
};

/** Performance screen: instrument, parameters, keyboard and live status. */
class PlayPanel : public juce::Component, private juce::Timer {
public:
    explicit PlayPanel(Processor&);
    void resized() override;
private:
    void timerCallback() override;
    void refreshInstruments();

    Processor& processor;
    juce::ComboBox instrument, polyphony, channel;
    juce::Label instrumentLabel, polyphonyLabel, channelLabel, status;
    std::array<juce::Slider, kNumParams> knobs;
    std::array<juce::Label, kNumParams> names;
    std::vector<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>> attachments;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> polyAttachment;
    LevelMeter meterL, meterR;
    juce::TextButton panic{"Panic"};
    juce::MidiKeyboardComponent keys;
    int seenRevision = -1, midiHold = 0;
    int seenPresets = 0;
    uint32_t seenMidi = 0;
};

class PresetPanel : public juce::Component, private juce::ListBoxModel, private juce::Timer {
public:
    explicit PresetPanel(Processor&);
    void resized() override;
    void visibilityChanged() override { if (isVisible()) refresh(); }
private:
    int getNumRows() override { return int(rows.size()); }
    void paintListBoxItem(int row, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemDoubleClicked(int, const juce::MouseEvent&) override { loadSelected(); }
    void timerCallback() override;
    void refresh();
    void loadSelected();
    int selected() const;
    void report(bool ok, const std::string& error);

    Processor& processor;
    juce::TextEditor search, newName;
    juce::ComboBox category;
    juce::ToggleButton favorites{"Favorites only"};
    juce::ListBox list;
    juce::TextButton load{"Load"}, favorite{"Favorite"}, duplicate{"Duplicate"}, rename{"Rename"},
        remove{"Delete"}, import{"Import..."}, exportButton{"Export..."};
    juce::Label message;
    std::vector<int> rows;
    int seenCount = 0;
    std::unique_ptr<juce::FileChooser> chooser;
};

/** Measurement Studio: deliberately separate from the performance screen. */
class MeasurementPanel : public juce::Component, private juce::TableListBoxModel, private juce::Timer {
public:
    explicit MeasurementPanel(Processor&);
    void resized() override;
private:
    int getNumRows() override { return int(samples.size()); }
    void paintRowBackground(juce::Graphics&, int row, int w, int h, bool selected) override;
    void paintCell(juce::Graphics&, int row, int column, int w, int h, bool selected) override;
    void selectedRowsChanged(int lastRow) override;
    void timerCallback() override;
    void chooseFolder();
    void applyMapping();
    void startMeasurement();

    Processor& processor;
    std::vector<SampleRef> samples;
    juce::TextButton choose{"Choose library folder..."}, apply{"Apply to selected"}, saveMap{"Save mapping..."},
        loadMap{"Load mapping..."}, start{"Start"}, pause{"Pause"}, cancel{"Cancel"}, retry{"Retry failed"},
        registerPreset{"Register preset"};
    juce::Label folder, nameLabel, mapLabel, optionLabel;
    juce::TextEditor profileName, midiField, loField, hiField, rrField, log, report;
    juce::ToggleButton releaseToggle{"Release sample"}, stringed{"Piano string layout"};
    juce::ComboBox resolution, seconds, threads;
    juce::TableListBox table;
    double progress = 0;
    juce::ProgressBar bar{progress};
    bool wasRunning = false;
    std::unique_ptr<juce::FileChooser> chooser;
};

} // namespace sfim
