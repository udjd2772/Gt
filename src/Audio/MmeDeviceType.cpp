#include "Audio/MmeDeviceType.h"

namespace sfim {
namespace {

class MmeDevice : public juce::AudioIODevice {
public:
    MmeDevice(const juce::String& name, int deviceIndex, std::function<PcmFormat()> f)
        : AudioIODevice(name, "Windows MME"), index(deviceIndex), wanted(std::move(f)) {}
    ~MmeDevice() override { close(); }

    juce::StringArray getOutputChannelNames() override { return {"Left", "Right"}; }
    juce::StringArray getInputChannelNames() override { return {}; }
    juce::Array<double> getAvailableSampleRates() override {
        juce::Array<double> rates;
        for (const double r : {22050.0, 32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0})
            if (WaveOutStream::isSupported(index, r, wanted())) rates.add(r);
        return rates;
    }
    juce::Array<int> getAvailableBufferSizes() override { return {128, 192, 256, 384, 512, 768, 1024, 2048, 4096}; }
    int getDefaultBufferSize() override { return 512; }

    juce::String open(const juce::BigInteger&, const juce::BigInteger&, double rate, int size) override {
        close();
        sampleRate = rate > 0 ? rate : 48000.0;
        frames = size > 0 ? size : getDefaultBufferSize();
        format = wanted();
        std::string error;
        opened = stream.open(index, sampleRate, frames, format, error);
        lastError = opened ? juce::String() : juce::String(error);
        return lastError;
    }
    void close() override { stop(); stream.close(); opened = false; }
    bool isOpen() override { return opened; }
    void start(juce::AudioIODeviceCallback* cb) override {
        if (!opened || cb == nullptr) return;
        stop();
        cb->audioDeviceAboutToStart(this);
        callback = cb;
        stream.start([this](float* l, float* r, int n) {
            float* out[2] = {l, r};
            callback->audioDeviceIOCallbackWithContext(nullptr, 0, out, 2, n, {});
        });
    }
    void stop() override {
        stream.stop();
        if (auto* cb = std::exchange(callback, nullptr)) cb->audioDeviceStopped();
    }
    bool isPlaying() override { return callback != nullptr; }
    juce::String getLastError() override { return lastError; }
    int getCurrentBufferSizeSamples() override { return frames; }
    double getCurrentSampleRate() override { return sampleRate; }
    int getCurrentBitDepth() override { return bitsOf(format); }
    juce::BigInteger getActiveOutputChannels() const override { juce::BigInteger b; b.setRange(0, 2, true); return b; }
    juce::BigInteger getActiveInputChannels() const override { return {}; }
    int getOutputLatencyInSamples() override { return frames * WaveOutStream::kBuffers; }
    int getInputLatencyInSamples() override { return 0; }
    int getXRunCount() const noexcept override { return stream.underruns(); }

private:
    int index;
    std::function<PcmFormat()> wanted;
    WaveOutStream stream;
    juce::AudioIODeviceCallback* callback = nullptr;
    PcmFormat format = PcmFormat::Int16;
    double sampleRate = 48000;
    int frames = 512;
    bool opened = false;
    juce::String lastError;
};

class MmeType : public juce::AudioIODeviceType {
public:
    explicit MmeType(std::function<PcmFormat()> f) : AudioIODeviceType("Windows MME"), format(std::move(f)) {}
    void scanForDevices() override {
        names.clear();
        for (const auto& n : WaveOutStream::deviceNames()) names.add(juce::String::fromUTF8(n.c_str()));
        names.appendNumbersToDuplicates(false, false);
    }
    juce::StringArray getDeviceNames(bool input) const override { return input ? juce::StringArray() : names; }
    int getDefaultDeviceIndex(bool) const override { return 0; }
    int getIndexOfDevice(juce::AudioIODevice* d, bool input) const override {
        return input || d == nullptr ? -1 : names.indexOf(d->getName());
    }
    bool hasSeparateInputsAndOutputs() const override { return true; }
    juce::AudioIODevice* createDevice(const juce::String& out, const juce::String&) override {
        const int i = names.indexOf(out);
        return i >= 0 ? new MmeDevice(out, i, format) : nullptr;
    }
private:
    juce::StringArray names;
    std::function<PcmFormat()> format;
};

} // namespace

std::unique_ptr<juce::AudioIODeviceType> createMmeDeviceType(std::function<PcmFormat()> f) {
    return std::make_unique<MmeType>(std::move(f));
}

} // namespace sfim
