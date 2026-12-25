#include "GUI/Panels.h"

namespace sfim {

static juce::String fromUtf8(const std::string& s) { return juce::String::fromUTF8(s.c_str()); }

PresetPanel::PresetPanel(Processor& p) : processor(p), list("presets", this) {
    search.setTextToShowWhenEmpty("Search...", juce::Colours::grey);
    newName.setTextToShowWhenEmpty("New name", juce::Colours::grey);
    search.onTextChange = [this] { refresh(); };
    category.onChange = [this] { refresh(); };
    favorites.onClick = [this] { refresh(); };
    load.onClick = [this] { loadSelected(); };
    const auto act = [this](auto&& operation) {
        std::string error;
        const bool ok = operation(selected(), error);
        report(ok, error);
        refresh();
    };
    favorite.onClick = [this, act] { act([this](int i, std::string& e) { return processor.presets().toggleFavorite(i, e); }); };
    duplicate.onClick = [this, act] { act([this](int i, std::string& e) { return processor.presets().duplicate(i, e); }); };
    rename.onClick = [this, act] {
        act([this](int i, std::string& e) { return processor.presets().rename(i, newName.getText().trim().toStdString(), e); });
    };
    remove.onClick = [this, act] {
        const int index = selected();
        if (index < 0) return;
        const auto options = juce::MessageBoxOptions()
                                 .withTitle("Delete preset")
                                 .withMessage("Delete \"" + fromUtf8(processor.presets().all()[size_t(index)].name) + "\"?")
                                 .withButton("Delete").withButton("Cancel").withAssociatedComponent(this);
        juce::Component::SafePointer<PresetPanel> safe(this);
        juce::AlertWindow::showAsync(options, [safe, act, index](int button) {
            if (safe != nullptr && button == 1)
                act([&](int, std::string& e) { return safe->processor.presets().remove(index, e); });
        });
    };
    import.onClick = [this] {
        chooser = std::make_unique<juce::FileChooser>("Import instrument profile", juce::File(), "*.sfim");
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                             [this](const juce::FileChooser& fc) {
                                 if (fc.getResult() == juce::File()) return;
                                 InstrumentProfile profile;
                                 std::string error;
                                 const bool ok = InstrumentProfile::loadFile(fc.getResult().getFullPathName().toStdString(), profile, error)
                                                 && processor.presets().add(profile, error);
                                 report(ok, error);
                                 refresh();
                             });
    };
    exportButton.onClick = [this] {
        const int index = selected();
        if (index < 0) return;
        chooser = std::make_unique<juce::FileChooser>("Export instrument profile", juce::File(), "*.sfim");
        chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                             [this, index](const juce::FileChooser& fc) {
                                 if (fc.getResult() == juce::File()) return;
                                 InstrumentProfile profile;
                                 std::string error;
                                 const bool ok = processor.presets().load(index, profile, error)
                                                 && profile.saveFile(fc.getResult().withFileExtension("sfim").getFullPathName().toStdString(), error);
                                 report(ok, error);
                             });
    };
    for (auto* c : std::initializer_list<juce::Component*>{&search, &category, &favorites, &list, &load, &favorite, &duplicate,
                                                          &newName, &rename, &remove, &import, &exportButton, &message})
        addAndMakeVisible(c);
    refresh();
    startTimer(1000);
}

void PresetPanel::timerCallback() { if (processor.presets().revision() != seenCount) refresh(); }

void PresetPanel::refresh() {
    auto& library = processor.presets();
    seenCount = library.revision();
    const juce::String previous = category.getSelectedId() > 1 ? category.getText() : juce::String();
    category.clear(juce::dontSendNotification);
    category.addItem("All categories", 1);
    int id = 2;
    for (const auto& c : library.categories()) {
        category.addItem(fromUtf8(c), id);
        if (fromUtf8(c) == previous) category.setSelectedId(id, juce::dontSendNotification);
        ++id;
    }
    if (category.getSelectedId() == 0) category.setSelectedId(1, juce::dontSendNotification);
    rows = library.search(search.getText().toStdString(),
                          category.getSelectedId() > 1 ? category.getText().toStdString() : std::string(),
                          favorites.getToggleState());
    list.updateContent();
    list.repaint();
}

int PresetPanel::selected() const {
    const int row = list.getSelectedRow();
    return row >= 0 && row < int(rows.size()) ? rows[size_t(row)] : -1;
}

void PresetPanel::report(bool ok, const std::string& error) {
    message.setText(ok ? "Done" : fromUtf8(error), juce::dontSendNotification);
}

void PresetPanel::loadSelected() {
    juce::String error;
    const bool ok = selected() >= 0 && processor.loadPreset(selected(), error);
    message.setText(ok ? "Loaded " + processor.currentInstrument() : error, juce::dontSendNotification);
}

void PresetPanel::paintListBoxItem(int row, juce::Graphics& g, int w, int h, bool isSelected) {
    if (row < 0 || row >= int(rows.size())) return;
    const auto& all = processor.presets().all();
    if (rows[size_t(row)] >= int(all.size())) return;
    const auto& e = all[size_t(rows[size_t(row)])];
    if (isSelected) g.fillAll(juce::Colours::steelblue.withAlpha(0.6f));
    g.setColour(juce::Colours::white);
    g.drawText(juce::String(e.favorite ? "* " : "  ") + fromUtf8(e.name), 8, 0, w - 220, h, juce::Justification::centredLeft);
    g.setColour(juce::Colours::grey);
    g.drawText(fromUtf8(e.category) + (e.builtIn ? " (built-in)" : ""), w - 210, 0, 200, h, juce::Justification::centredRight);
}

void PresetPanel::resized() {
    auto r = getLocalBounds().reduced(10);
    auto top = r.removeFromTop(28);
    search.setBounds(top.removeFromLeft(280));
    top.removeFromLeft(8);
    category.setBounds(top.removeFromLeft(180));
    top.removeFromLeft(8);
    favorites.setBounds(top.removeFromLeft(150));
    message.setBounds(r.removeFromBottom(26));
    auto buttons = r.removeFromBottom(32);
    for (auto* b : {&load, &favorite, &duplicate}) b->setBounds(buttons.removeFromLeft(100).reduced(2));
    newName.setBounds(buttons.removeFromLeft(200).reduced(2));
    for (auto* b : {&rename, &remove, &import, &exportButton}) b->setBounds(buttons.removeFromLeft(100).reduced(2));
    r.removeFromTop(8);
    list.setBounds(r);
}

} // namespace sfim
