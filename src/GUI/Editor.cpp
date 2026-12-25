#include "GUI/Editor.h"

namespace sfim {

Editor::Editor(Processor& p) : AudioProcessorEditor(p), play(p), presets(p), studio(p) {
    look.setColourScheme(juce::LookAndFeel_V4::getMidnightColourScheme());
    setLookAndFeel(&look);
    const auto bg = look.getCurrentColourScheme().getUIColour(juce::LookAndFeel_V4::ColourScheme::windowBackground);
    tabs.addTab("Play", bg, &play, false);
    tabs.addTab("Presets", bg, &presets, false);
    tabs.addTab("Measurement Studio", bg, &studio, false);
    addAndMakeVisible(tabs);
    setResizable(true, true);
    setResizeLimits(900, 600, 2200, 1500);
    setSize(1100, 720);
}

Editor::~Editor() {
    tabs.clearTabs();
    setLookAndFeel(nullptr);
}

void Editor::addTab(const juce::String& name, juce::Component& content) {
    tabs.addTab(name, findColour(juce::ResizableWindow::backgroundColourId), &content, false);
}

void Editor::resized() { tabs.setBounds(getLocalBounds()); }
void Editor::paint(juce::Graphics& g) { g.fillAll(findColour(juce::ResizableWindow::backgroundColourId)); }

} // namespace sfim
