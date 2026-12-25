#include "Audio/WaveOutStream.h"

#if defined(_WIN32)
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #include <windows.h>
 #include <mmsystem.h>
 #include <mmreg.h>
 #include <avrt.h>
 #include <algorithm>
 #include <atomic>
 #include <cmath>
 #include <cstdint>
 #include <cstring>
 #include <thread>

namespace sfim {
namespace {
// Declared locally so no uuid library is needed.
const GUID kPcmGuid{0x00000001, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
const GUID kFloatGuid{0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};

WAVEFORMATEXTENSIBLE makeFormat(double rate, PcmFormat f) {
    WAVEFORMATEXTENSIBLE w{};
    w.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    w.Format.nChannels = 2;
    w.Format.nSamplesPerSec = static_cast<DWORD>(rate);
    w.Format.wBitsPerSample = static_cast<WORD>(bitsOf(f));
    w.Format.nBlockAlign = static_cast<WORD>(2 * bitsOf(f) / 8);
    w.Format.nAvgBytesPerSec = w.Format.nSamplesPerSec * w.Format.nBlockAlign;
    w.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    w.Samples.wValidBitsPerSample = w.Format.wBitsPerSample;
    w.dwChannelMask = 3; // front left | front right
    w.SubFormat = f == PcmFormat::Float32 ? kFloatGuid : kPcmGuid;
    return w;
}
} // namespace

struct WaveOutStream::Impl {
    HWAVEOUT handle = nullptr;
    HANDLE event = nullptr;
    std::thread thread;
    std::atomic<bool> running{false};
    std::atomic<int> underruns{0};
    Render render;
    PcmFormat format = PcmFormat::Int16;
    int frames = 512;
    WAVEHDR headers[kBuffers]{};
    std::vector<char> data[kBuffers];
    std::vector<float> left, right;

    void fill(int index) {
        std::fill(left.begin(), left.end(), 0.0f);
        std::fill(right.begin(), right.end(), 0.0f);
        render(left.data(), right.data(), frames);
        char* out = data[index].data();
        for (int i = 0; i < frames; ++i)
            for (int c = 0; c < 2; ++c) {
                const float v = std::clamp(c ? right[size_t(i)] : left[size_t(i)], -1.0f, 1.0f);
                if (format == PcmFormat::Float32) { std::memcpy(out, &v, 4); out += 4; }
                else if (format == PcmFormat::Int16) {
                    const auto s = static_cast<int16_t>(std::lrint(v * 32767.0f));
                    std::memcpy(out, &s, 2); out += 2;
                } else {
                    const auto s = static_cast<int32_t>(std::lrint(v * 8388607.0f));
                    std::memcpy(out, &s, 3); out += 3;
                }
            }
    }

    void run() {
        DWORD task = 0;
        HANDLE mm = AvSetMmThreadCharacteristicsW(L"Pro Audio", &task);
        for (int i = 0; i < kBuffers && running.load(); ++i) { fill(i); waveOutWrite(handle, &headers[i], sizeof(WAVEHDR)); }
        int next = 0;
        while (running.load()) {
            WaitForSingleObject(event, 100);
            int refilled = 0;
            while (running.load() && (headers[next].dwFlags & WHDR_DONE) != 0 && refilled < kBuffers) {
                fill(next);
                waveOutWrite(handle, &headers[next], sizeof(WAVEHDR));
                next = (next + 1) % kBuffers;
                ++refilled;
            }
            if (refilled == kBuffers) underruns.fetch_add(1);
        }
        if (mm != nullptr) AvRevertMmThreadCharacteristics(mm);
    }
};

WaveOutStream::WaveOutStream() : impl(std::make_unique<Impl>()) {}
WaveOutStream::~WaveOutStream() { close(); }

std::vector<std::string> WaveOutStream::deviceNames() {
    std::vector<std::string> names;
    for (UINT i = 0, n = waveOutGetNumDevs(); i < n; ++i) {
        WAVEOUTCAPSW caps{};
        if (waveOutGetDevCapsW(i, &caps, sizeof caps) != MMSYSERR_NOERROR) continue;
        char utf8[256]{};
        WideCharToMultiByte(CP_UTF8, 0, caps.szPname, -1, utf8, sizeof utf8 - 1, nullptr, nullptr);
        names.emplace_back(utf8);
    }
    return names;
}

bool WaveOutStream::isSupported(int device, double rate, PcmFormat f) {
    const auto w = makeFormat(rate, f);
    // WAVE_FORMAT_DIRECT asks the driver itself, without the system resampler.
    return waveOutOpen(nullptr, static_cast<UINT>(device), &w.Format, 0, 0, WAVE_FORMAT_QUERY) == MMSYSERR_NOERROR;
}

bool WaveOutStream::open(int device, double rate, int frames, PcmFormat f, std::string& error) {
    close();
    const auto w = makeFormat(rate, f);
    impl->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (impl->event == nullptr) { error = "cannot create event"; return false; }
    const MMRESULT r = waveOutOpen(&impl->handle, static_cast<UINT>(device), &w.Format,
                                   reinterpret_cast<DWORD_PTR>(impl->event), 0, CALLBACK_EVENT);
    if (r != MMSYSERR_NOERROR) {
        error = "waveOutOpen failed (MMRESULT " + std::to_string(r) + ")";
        impl->handle = nullptr;
        close();
        return false;
    }
    impl->format = f;
    impl->frames = std::clamp(frames, 64, 8192);
    impl->left.assign(size_t(impl->frames), 0.0f);
    impl->right.assign(size_t(impl->frames), 0.0f);
    for (int i = 0; i < kBuffers; ++i) {
        impl->data[i].assign(size_t(impl->frames) * w.Format.nBlockAlign, 0);
        impl->headers[i] = {};
        impl->headers[i].lpData = impl->data[i].data();
        impl->headers[i].dwBufferLength = static_cast<DWORD>(impl->data[i].size());
        if (waveOutPrepareHeader(impl->handle, &impl->headers[i], sizeof(WAVEHDR)) != MMSYSERR_NOERROR) {
            error = "waveOutPrepareHeader failed";
            close();
            return false;
        }
    }
    return true;
}

bool WaveOutStream::start(Render r) {
    if (impl->handle == nullptr || !r) return false;
    stop();
    impl->render = std::move(r);
    impl->running.store(true);
    impl->thread = std::thread([this] { impl->run(); });
    return true;
}

void WaveOutStream::stop() {
    impl->running.store(false);
    if (impl->event != nullptr) SetEvent(impl->event);
    if (impl->thread.joinable()) impl->thread.join();
    if (impl->handle != nullptr) waveOutReset(impl->handle);
}

void WaveOutStream::close() {
    stop();
    if (impl->handle != nullptr) {
        for (auto& h : impl->headers)
            if ((h.dwFlags & WHDR_PREPARED) != 0) waveOutUnprepareHeader(impl->handle, &h, sizeof(WAVEHDR));
        waveOutClose(impl->handle);
        impl->handle = nullptr;
    }
    if (impl->event != nullptr) { CloseHandle(impl->event); impl->event = nullptr; }
}

int WaveOutStream::underruns() const { return impl->underruns.load(); }

} // namespace sfim

#else

namespace sfim {
struct WaveOutStream::Impl {};
WaveOutStream::WaveOutStream() = default;
WaveOutStream::~WaveOutStream() = default;
std::vector<std::string> WaveOutStream::deviceNames() { return {}; }
bool WaveOutStream::isSupported(int, double, PcmFormat) { return false; }
bool WaveOutStream::open(int, double, int, PcmFormat, std::string& e) { e = "MME is only available on Windows"; return false; }
bool WaveOutStream::start(Render) { return false; }
void WaveOutStream::stop() {}
void WaveOutStream::close() {}
int WaveOutStream::underruns() const { return 0; }
} // namespace sfim

#endif
