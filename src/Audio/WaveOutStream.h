#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sfim {

enum class PcmFormat { Int16, Int24, Float32 };
inline int bitsOf(PcmFormat f) { return f == PcmFormat::Int16 ? 16 : f == PcmFormat::Int24 ? 24 : 32; }

/** Stereo Windows MME (waveOut) output. A no-op stub on other platforms. */
class WaveOutStream {
public:
    /** Fills two non-interleaved channels; called on the stream's own thread. */
    using Render = std::function<void(float* left, float* right, int frames)>;
    static constexpr int kBuffers = 4;

    WaveOutStream();
    ~WaveOutStream();
    static std::vector<std::string> deviceNames(); ///< UTF-8
    static bool isSupported(int device, double sampleRate, PcmFormat);
    bool open(int device, double sampleRate, int framesPerBuffer, PcmFormat, std::string& error);
    bool start(Render);
    void stop();
    void close();
    int underruns() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace sfim
