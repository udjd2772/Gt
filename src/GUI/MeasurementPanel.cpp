#include "GUI/Panels.h"

namespace sfim {

static juce::String fromUtf8(const std::string& s) { return juce::String::fromUTF8(s.c_str()); }

MeasurementPanel::MeasurementPanel(Processor& p) : processor(p), table("samples", this) {
    auto& header = table.getHeader();
    header.addColumn("Key", 1, 60);
    header.addColumn("Vel lo", 2, 60);
    header.addColumn("Vel hi", 3, 60);
    header.addColumn("RR", 4, 40);
    header.addColumn("Type", 5, 70);
    header.addColumn("Mic", 6, 70);
    header.addColumn("File", 7, 600);
    table.setMultipleSelectionEnabled(true);

    profileName.setText("Measured Instrument");
    nameLabel.setText("Profile name", juce::dontSendNotification);
    mapLabel.setText("Manual mapping: key / lo / hi / RR", juce::dontSendNotification);
    optionLabel.setText("VQT bins/oct, seconds, threads", juce::dontSendNotification);
    resolution.addItemList({"36", "48", "96"}, 1);
    resolution.setSelectedId(1);
    seconds.addItemList({"4", "8", "12", "30"}, 1);
    seconds.setSelectedId(3);
    threads.addItem("Auto", 1);
    for (int i = 1; i <= 16; ++i) threads.addItem(juce::String(i), i + 1);
    threads.setSelectedId(1);
    stringed.setToggleState(true, juce::dontSendNotification);
    for (auto* e : {&log, &report}) {
        e->setMultiLine(true);
        e->setReadOnly(true);
        e->setFont(juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)));
    }
    log.setTextToShowWhenEmpty("Log", juce::Colours::grey);
    report.setTextToShowWhenEmpty("Quality report", juce::Colours::grey);

    choose.onClick = [this] { chooseFolder(); };
    apply.onClick = [this] { applyMapping(); };
    start.onClick = [this] { startMeasurement(); };
    pause.onClick = [this] {
        auto& job = processor.measurement();
        job.pause(!job.isPaused());
    };
    cancel.onClick = [this] { processor.measurement().cancel(); };
    retry.onClick = [this] { if (processor.measurement().retryFailed()) wasRunning = true; };
    registerPreset.onClick = [this] {
        InstrumentProfile profile;
        std::string error;
        auto& job = processor.measurement();
        log.moveCaretToEnd();
        if (job.isRunning()) { log.insertTextAtCaret("Still measuring: wait for it to finish\n"); return; }
        if (!job.result(profile)) {
            const auto why = job.failureSummary();
            log.insertTextAtCaret("No measured profile. " + (why.empty() ? juce::String("Press Start first.\n") : fromUtf8(why)));
            return;
        }
        if (!processor.presets().add(profile, error)) { log.insertTextAtCaret(fromUtf8(error) + "\n"); return; }
        processor.loadProfile(profile);
        log.insertTextAtCaret("Registered and loaded: " + fromUtf8(profile.name) + "\n");
    };
    saveMap.onClick = [this] {
        chooser = std::make_unique<juce::FileChooser>("Save mapping", juce::File(), "*.csv");
        chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                             [this](const juce::FileChooser& fc) {
                                 std::string error;
                                 if (fc.getResult() != juce::File() && !saveMappingCsv(fc.getResult().getFullPathName().toStdString(), samples, error))
                                     log.insertTextAtCaret(fromUtf8(error) + "\n");
                             });
    };
    loadMap.onClick = [this] {
        chooser = std::make_unique<juce::FileChooser>("Load mapping", juce::File(), "*.csv");
        chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                             [this](const juce::FileChooser& fc) {
                                 if (fc.getResult() == juce::File()) return;
                                 std::string error;
                                 if (!loadMappingCsv(fc.getResult().getFullPathName().toStdString(), samples, error))
                                     log.insertTextAtCaret(fromUtf8(error) + "\n");
                                 table.updateContent();
                                 table.repaint();
                             });
    };

    for (auto* c : std::initializer_list<juce::Component*>{&choose, &folder, &table, &mapLabel, &midiField, &loField, &hiField,
             &rrField, &releaseToggle, &apply, &saveMap, &loadMap, &nameLabel, &profileName, &optionLabel, &resolution,
             &seconds, &threads, &stringed, &start, &pause, &cancel, &retry, &registerPreset, &bar, &log, &report})
        addAndMakeVisible(c);
    // The job outlives the editor: show the last result again after reopening the window.
    auto& job = processor.measurement();
    if (!job.isRunning() && !job.reports().empty()) report.setText(fromUtf8(job.qualityReport()));
    startTimerHz(8);
}

void MeasurementPanel::chooseFolder() {
    chooser = std::make_unique<juce::FileChooser>("Choose a sample library folder");
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                         [this](const juce::FileChooser& fc) {
                             const auto dir = fc.getResult();
                             if (!dir.isDirectory()) return;
                             folder.setText(dir.getFullPathName(), juce::dontSendNotification);
                             std::vector<std::string> warnings;
                             std::string error;
                             // Scanning only lists files and parses SFZ; decoding happens in the job.
                             if (!scanLibrary(dir.getFullPathName().toStdString(), samples, warnings, error))
                                 log.insertTextAtCaret(fromUtf8(error) + "\n");
                             for (size_t i = 0; i < std::min<size_t>(warnings.size(), 200); ++i)
                                 log.insertTextAtCaret(fromUtf8(warnings[i]) + "\n");
                             log.insertTextAtCaret("Found " + juce::String(int(samples.size())) + " samples\n");
                             profileName.setText(dir.getFileName());
                             table.updateContent();
                             table.repaint();
                         });
}

void MeasurementPanel::applyMapping() {
    const auto rows = table.getSelectedRows();
    for (int i = 0; i < rows.size(); ++i) {
        const int row = rows[i];
        if (row < 0 || row >= int(samples.size())) continue;
        auto& s = samples[size_t(row)];
        const auto key = midiField.getText().trim();
        if (key.isNotEmpty()) {
            const int named = parseNoteName(key.toStdString());
            const int midi = named >= 0 ? named : (key.containsOnly("0123456789") ? key.getIntValue() : -1);
            if (midi >= 0 && midi <= 127) { s.midi = midi; s.keyFromName = false; }
        }
        if (loField.getText().isNotEmpty()) s.loVel = juce::jlimit(1, 127, loField.getText().getIntValue());
        if (hiField.getText().isNotEmpty()) s.hiVel = juce::jlimit(s.loVel, 127, hiField.getText().getIntValue());
        s.hiVel = std::max(s.hiVel, s.loVel);
        if (rrField.getText().isNotEmpty()) s.roundRobin = std::max(0, rrField.getText().getIntValue() - 1);
        s.release = releaseToggle.getToggleState();
    }
    table.repaint();
}

void MeasurementPanel::selectedRowsChanged(int row) {
    if (row < 0 || row >= int(samples.size())) return;
    releaseToggle.setToggleState(samples[size_t(row)].release, juce::dontSendNotification);
}

void MeasurementPanel::startMeasurement() {
    if (samples.empty()) { log.insertTextAtCaret("Choose a library first\n"); return; }
    AnalysisSettings s;
    s.binsPerOctave = resolution.getText().getIntValue();
    s.maxSeconds = seconds.getText().getDoubleValue();
    s.threads = threads.getSelectedId() - 1;
    s.stringedKeyboard = stringed.getToggleState();
    report.clear();
    if (!processor.measurement().start(samples, s, profileName.getText().trim().toStdString(), makeJuceAudioLoader()))
        log.insertTextAtCaret("A measurement is already running\n");
    else
        wasRunning = true; // a job that fails instantly must still produce its report
}

void MeasurementPanel::timerCallback() {
    auto& job = processor.measurement();
    const bool running = job.isRunning();
    progress = job.progress();
    for (const auto& m : job.takeLog()) { log.moveCaretToEnd(); log.insertTextAtCaret(fromUtf8(m) + "\n"); }
    if (wasRunning && !running) {
        report.setText(fromUtf8(job.qualityReport()));
        InstrumentProfile profile;
        log.moveCaretToEnd();
        log.insertTextAtCaret(job.result(profile) ? juce::String("Done: press Register preset\n")
                                                  : "Finished WITHOUT a profile:\n" + fromUtf8(job.failureSummary()));
    }
    wasRunning = running;
    start.setEnabled(!running);
    choose.setEnabled(!running);
    pause.setEnabled(running);
    pause.setButtonText(job.isPaused() ? "Resume" : "Pause");
    cancel.setEnabled(running);
    retry.setEnabled(!running && job.failedCount() > 0);
    if (running)
        optionLabel.setText("Measuring... audio CPU " + juce::String(processor.cpuLoad() * 100.0, 0) + "%", juce::dontSendNotification);
    else
        optionLabel.setText("VQT bins/oct, seconds, threads", juce::dontSendNotification);
}

void MeasurementPanel::paintRowBackground(juce::Graphics& g, int row, int, int, bool selected) {
    if (selected) g.fillAll(juce::Colours::steelblue.withAlpha(0.5f));
    else if (row % 2) g.fillAll(juce::Colours::white.withAlpha(0.04f));
}

void MeasurementPanel::paintCell(juce::Graphics& g, int row, int column, int w, int h, bool) {
    if (row < 0 || row >= int(samples.size())) return;
    const auto& s = samples[size_t(row)];
    juce::String text;
    switch (column) {
        case 1: text = s.midi >= 0 ? juce::MidiMessage::getMidiNoteName(s.midi, true, true, 4) : juce::String(s.release || s.pedal ? "-" : "auto"); break;
        case 2: text = juce::String(s.loVel); break;
        case 3: text = juce::String(s.hiVel); break;
        case 4: text = juce::String(s.roundRobin + 1); break;
        case 5: text = s.pedal ? "pedal" : s.release ? "release" : "note"; break;
        case 6: text = fromUtf8(s.mic); break;
        default: text = fromUtf8(s.path); break;
    }
    g.setColour(s.midi < 0 && !s.pedal ? juce::Colours::orange : juce::Colours::white);
    g.drawText(text, 4, 0, w - 8, h, juce::Justification::centredLeft);
}

void MeasurementPanel::resized() {
    auto r = getLocalBounds().reduced(8);
    auto top = r.removeFromTop(28);
    choose.setBounds(top.removeFromLeft(200));
    folder.setBounds(top);
    r.removeFromTop(4);
    auto bottom = r.removeFromBottom(r.getHeight() * 2 / 5);
    table.setBounds(r.removeFromTop(r.getHeight() - 96));
    auto map = r.removeFromTop(30).reduced(0, 2);
    mapLabel.setBounds(map.removeFromLeft(240));
    for (auto* e : {&midiField, &loField, &hiField, &rrField}) e->setBounds(map.removeFromLeft(56).reduced(2, 0));
    releaseToggle.setBounds(map.removeFromLeft(130));
    apply.setBounds(map.removeFromLeft(140).reduced(2, 0));
    saveMap.setBounds(map.removeFromLeft(130).reduced(2, 0));
    loadMap.setBounds(map.removeFromLeft(130).reduced(2, 0));
    auto options = r.removeFromTop(30).reduced(0, 2);
    nameLabel.setBounds(options.removeFromLeft(90));
    profileName.setBounds(options.removeFromLeft(200));
    optionLabel.setBounds(options.removeFromLeft(230));
    for (auto* c : {&resolution, &seconds, &threads}) c->setBounds(options.removeFromLeft(70).reduced(2, 0));
    stringed.setBounds(options.removeFromLeft(170));
    auto run = r.removeFromTop(32).reduced(0, 2);
    for (auto* b : {&start, &pause, &cancel, &retry}) b->setBounds(run.removeFromLeft(100).reduced(2, 0));
    registerPreset.setBounds(run.removeFromLeft(140).reduced(2, 0));
    bar.setBounds(run.reduced(6, 2));
    log.setBounds(bottom.removeFromLeft(bottom.getWidth() / 2).reduced(2));
    report.setBounds(bottom.reduced(2));
}

} // namespace sfim
