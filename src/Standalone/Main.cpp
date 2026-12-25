#include <juce_gui_extra/juce_gui_extra.h>
#include "Audio/MmeDeviceType.h"
#include "GUI/Editor.h"

namespace sfim {

/** Audio and MIDI settings: driver type, device, rate, buffer, format, MIDI inputs. */
class SettingsPanel : public juce::Component, private juce::Timer {
public:
    SettingsPanel(juce::AudioDeviceManager& m, juce::PropertiesFile& s)
        : manager(m), settings(s), selector(m, 0, 0, 2, 2, true, false, true, false) {
        format.addItemList({"16-bit PCM", "24-bit PCM", "32-bit float"}, 1);
        format.setSelectedId(settings.getIntValue("mmeFormat", 1), juce::dontSendNotification);
        format.onChange = [this] {
            settings.setValue("mmeFormat", format.getSelectedId());
            if (manager.getCurrentAudioDeviceType() == "Windows MME") {
                manager.closeAudioDevice();
                manager.restartLastAudioDevice();
            }
        };
        formatLabel.setText("MME output format", juce::dontSendNotification);
        rescan.onClick = [this] {
            for (auto* type : manager.getAvailableDeviceTypes()) type->scanForDevices();
            selector.resized();
        };
        for (auto* c : std::initializer_list<juce::Component*>{&selector, &format, &formatLabel, &rescan, &status})
            addAndMakeVisible(c);
        startTimerHz(2);
    }
    void resized() override {
        auto r = getLocalBounds().reduced(10);
        status.setBounds(r.removeFromBottom(50));
        auto row = r.removeFromBottom(30);
        formatLabel.setBounds(row.removeFromLeft(140));
        format.setBounds(row.removeFromLeft(160));
        rescan.setBounds(row.removeFromRight(140));
        selector.setBounds(r);
    }
private:
    void timerCallback() override {
        juce::String s;
        if (auto* d = manager.getCurrentAudioDevice())
            s << d->getTypeName() << " | " << d->getName() << " | " << d->getCurrentSampleRate() << " Hz | "
              << d->getCurrentBufferSizeSamples() << " samples | output latency "
              << juce::String(1000.0 * d->getOutputLatencyInSamples() / juce::jmax(1.0, d->getCurrentSampleRate()), 1)
              << " ms | " << d->getCurrentBitDepth() << "-bit | xruns "
              << d->getXRunCount();
        else s = "No audio device is open. Select another device or driver type.";
        status.setText(s, juce::dontSendNotification);
    }
    juce::AudioDeviceManager& manager;
    juce::PropertiesFile& settings;
    juce::AudioDeviceSelectorComponent selector;
    juce::ComboBox format;
    juce::Label formatLabel, status;
    juce::TextButton rescan{"Rescan devices"};
};

/** Windows drivers: WASAPI low latency (default), shared and exclusive, ASIO, MME. */
class DeviceManager : public juce::AudioDeviceManager {
public:
    explicit DeviceManager(juce::PropertiesFile& s) : settings(s) {}
    void createAudioDeviceTypes(juce::OwnedArray<juce::AudioIODeviceType>& types) override {
#if JUCE_WINDOWS
        // The first type with devices becomes the default on a fresh install.
        for (const auto mode : {juce::WASAPIDeviceMode::sharedLowLatency, juce::WASAPIDeviceMode::shared,
                                juce::WASAPIDeviceMode::exclusive})
            if (auto* t = juce::AudioIODeviceType::createAudioIODeviceType_WASAPI(mode)) types.add(t);
        if (auto* asio = juce::AudioIODeviceType::createAudioIODeviceType_ASIO()) types.add(asio);
        types.add(createMmeDeviceType([this] {
            const int id = settings.getIntValue("mmeFormat", 1);
            return id == 3 ? PcmFormat::Float32 : id == 2 ? PcmFormat::Int24 : PcmFormat::Int16;
        }).release());
#else
        AudioDeviceManager::createAudioDeviceTypes(types);
#endif
    }
    /** First run only: fall back if low latency cannot open, then ask for a small buffer. */
    void preferLowLatency() {
        if (getCurrentAudioDevice() == nullptr) setCurrentAudioDeviceType("Windows Audio", true);
        auto* device = getCurrentAudioDevice();
        if (device == nullptr) return;
        for (const int size : device->getAvailableBufferSizes()) // ascending
            if (size >= kPreferredBuffer) {
                auto setup = getAudioDeviceSetup();
                if (size >= device->getCurrentBufferSizeSamples()) return;
                setup.bufferSize = size;
                const auto previous = getAudioDeviceSetup();
                if (setAudioDeviceSetup(setup, true).isNotEmpty()) setAudioDeviceSetup(previous, true);
                return;
            }
    }

private:
    static constexpr int kPreferredBuffer = 128; // 2.7 ms at 48 kHz
    juce::PropertiesFile& settings;
};

class MainWindow : public juce::DocumentWindow {
public:
    explicit MainWindow(juce::Component* content)
        : DocumentWindow("SFIM Instrument", juce::Colour(0xff20242b), DocumentWindow::allButtons) {
        setUsingNativeTitleBar(true);
        setContentNonOwned(content, true);
        setResizable(true, false);
        centreWithSize(getWidth(), getHeight());
        setVisible(true);
    }
    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
};

class Application : public juce::JUCEApplication {
public:
    const juce::String getApplicationName() override { return "SFIM Instrument"; }
    const juce::String getApplicationVersion() override { return "1.0.0"; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise(const juce::String& commandLine) override {
        juce::PropertiesFile::Options o;
        o.applicationName = "SFIM Instrument";
        o.filenameSuffix = ".settings";
        o.folderName = "SFIM";
        o.osxLibrarySubFolder = "Application Support";
        properties = std::make_unique<juce::PropertiesFile>(o);
        processor = std::make_unique<Processor>();
        if (const auto saved = properties->getValue("instrument"); saved.isNotEmpty()) {
            juce::MemoryBlock block;
            if (block.fromBase64Encoding(saved)) processor->setStateInformation(block.getData(), int(block.getSize()));
        }
        // CI smoke test: construct engine and GUI without needing audio hardware.
        smokeTest = commandLine.contains("--smoke-test");
        manager = std::make_unique<DeviceManager>(*properties);
        player.setDoublePrecisionProcessing(true);
        player.setProcessor(processor.get());
        if (!smokeTest) {
            const auto xml = properties->getXmlValue("audio");
            manager->initialise(0, 2, xml.get(), true);
           #if JUCE_WINDOWS
            if (xml == nullptr) manager->preferLowLatency();
           #endif
            manager->addAudioCallback(&player);
            manager->addMidiInputDeviceCallback({}, &player);
        }
        editor.reset(static_cast<Editor*>(processor->createEditorAndMakeActive()));
        settingsPanel = std::make_unique<SettingsPanel>(*manager, *properties);
        editor->addTab("Audio / MIDI", *settingsPanel);
        window = std::make_unique<MainWindow>(editor.get());
        if (smokeTest) juce::Timer::callAfterDelay(1500, [this] {
            std::vector<double> l(512), r(512);
            juce::AudioBuffer<float> b(2, 512);
            juce::MidiBuffer m;
            m.addEvent(juce::MidiMessage::noteOn(1, 60, 0.8f), 0);
            processor->prepareToPlay(48000, 512);
            processor->processBlock(b, m);
            setApplicationReturnValue(b.getMagnitude(0, 512) > 0.0f ? 0 : 1);
            quit();
        });
    }

    void shutdown() override {
        if (manager != nullptr && !smokeTest) {
            manager->removeMidiInputDeviceCallback({}, &player);
            manager->removeAudioCallback(&player);
        }
        player.setProcessor(nullptr);
        if (processor != nullptr && !smokeTest) {
            juce::MemoryBlock block;
            processor->getStateInformation(block);
            properties->setValue("instrument", block.toBase64Encoding());
            if (const auto xml = manager->createStateXml()) properties->setValue("audio", xml.get());
            properties->saveIfNeeded();
        }
        window.reset();
        editor.reset();
        settingsPanel.reset();
        manager.reset();
        processor.reset();
        properties.reset();
    }

private:
    std::unique_ptr<juce::PropertiesFile> properties;
    std::unique_ptr<Processor> processor;
    std::unique_ptr<DeviceManager> manager;
    juce::AudioProcessorPlayer player;
    std::unique_ptr<SettingsPanel> settingsPanel;
    std::unique_ptr<Editor> editor;
    std::unique_ptr<MainWindow> window;
    bool smokeTest = false;
};

} // namespace sfim

START_JUCE_APPLICATION(sfim::Application)
