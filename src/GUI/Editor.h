#pragma once
#include "GUI/Panels.h"

namespace sfim {

class Editor : public juce::AudioProcessorEditor {
public:
    explicit Editor(Processor&);
    ~Editor() override;
    void resized() override;
    void paint(juce::Graphics&) override;
    /** Standalone adds its audio/MIDI settings here. */
    void addTab(const juce::String& name, juce::Component& content);

private:
    juce::LookAndFeel_V4 look;
    PlayPanel play;
    PresetPanel presets;
    MeasurementPanel studio;
    juce::TabbedComponent tabs{juce::TabbedButtonBar::TabsAtTop};
};

} // namespace sfim
