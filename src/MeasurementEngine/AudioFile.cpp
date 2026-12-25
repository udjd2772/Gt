#include "MeasurementEngine/AudioFile.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace sfim {

std::vector<float> AudioData::mono() const {
    std::vector<float> m(frames(), 0.0f);
    for (const auto& c : channels)
        for (size_t i = 0; i < m.size(); ++i) m[i] += c[i] / static_cast<float>(channels.size());
    return m;
}

static std::filesystem::path u8p(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

namespace {
uint32_t readUint(const uint8_t* p, int bytes, bool big) {
    uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= static_cast<uint32_t>(p[big ? bytes - 1 - i : i]) << (8 * i);
    return v;
}
double extended80(const uint8_t* p) {
    const int exponent = ((p[0] & 0x7F) << 8) | p[1];
    uint64_t mantissa = 0;
    for (int i = 0; i < 8; ++i) mantissa = (mantissa << 8) | p[2 + i];
    return std::ldexp(static_cast<double>(mantissa), exponent - 16383 - 63);
}
bool decode(const uint8_t* d, size_t bytes, int channels, int bits, bool isFloat, bool big, bool unsigned8, AudioData& out) {
    const int width = bits / 8;
    const size_t frames = bytes / (static_cast<size_t>(width) * static_cast<size_t>(channels));
    out.channels.assign(static_cast<size_t>(channels), std::vector<float>(frames));
    for (size_t f = 0; f < frames; ++f) {
        for (int c = 0; c < channels; ++c) {
            const uint8_t* p = d + (f * static_cast<size_t>(channels) + static_cast<size_t>(c)) * static_cast<size_t>(width);
            float v = 0;
            if (isFloat && width == 4) { const uint32_t u = readUint(p, 4, big); std::memcpy(&v, &u, 4); }
            else if (isFloat) {
                uint64_t u = 0;
                for (int i = 0; i < 8; ++i) u |= static_cast<uint64_t>(p[big ? 7 - i : i]) << (8 * i);
                double x; std::memcpy(&x, &u, 8); v = static_cast<float>(x);
            } else if (width == 1) v = unsigned8 ? (static_cast<int>(p[0]) - 128) / 128.0f : static_cast<int8_t>(p[0]) / 128.0f;
            else {
                const uint32_t u = readUint(p, width, big) << (32 - bits);
                v = static_cast<float>(static_cast<int32_t>(u) / 2147483648.0);
            }
            out.channels[static_cast<size_t>(c)][f] = std::isfinite(v) ? v : 0.0f;
        }
    }
    return frames > 0;
}
} // namespace

bool loadWavOrAiff(const std::string& path, AudioData& out, std::string& error) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(u8p(path), ec);
    if (ec) { error = "file not found: " + path; return false; }
    if (size < 44 || size > 1024ull * 1024 * 1024) { error = "unsupported file size: " + path; return false; }
    std::vector<uint8_t> f(static_cast<size_t>(size));
    std::ifstream in(u8p(path), std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(f.data()), static_cast<std::streamsize>(f.size()))) { error = "read failed: " + path; return false; }

    const bool rf64 = !std::memcmp(f.data(), "RF64", 4) || !std::memcmp(f.data(), "BW64", 4);
    const bool wav = (rf64 || !std::memcmp(f.data(), "RIFF", 4)) && !std::memcmp(f.data() + 8, "WAVE", 4);
    const bool aifc = !std::memcmp(f.data(), "FORM", 4) && !std::memcmp(f.data() + 8, "AIFC", 4);
    const bool aiff = aifc || (!std::memcmp(f.data(), "FORM", 4) && !std::memcmp(f.data() + 8, "AIFF", 4));
    if (!wav && !aiff) { error = "not a WAV or AIFF file: " + path; return false; }

    int channels = 0, bits = 0, format = 1;
    double rate = 0;
    const uint8_t* data = nullptr;
    size_t dataBytes = 0;
    uint64_t data64 = 0;      // RF64 keeps the real data size in the ds64 chunk
    bool little = false;      // AIFF-C "sowt"
    bool aifcFloat = false;
    bool badCompression = false;
    for (size_t pos = 12; pos + 8 <= f.size();) {
        const uint8_t* h = f.data() + pos;
        size_t len = readUint(h + 4, 4, aiff);
        if (rf64 && len == 0xFFFFFFFFu && !std::memcmp(h, "data", 4)) len = static_cast<size_t>(std::min<uint64_t>(data64, f.size()));
        const size_t avail = std::min(len, f.size() - pos - 8);
        const uint8_t* body = h + 8;
        if (rf64 && !std::memcmp(h, "ds64", 4) && avail >= 24) {
            data64 = readUint(body + 8, 4, false) | static_cast<uint64_t>(readUint(body + 12, 4, false)) << 32;
        } else if (wav && !std::memcmp(h, "fmt ", 4) && avail >= 16) {
            format = static_cast<int>(readUint(body, 2, false));
            channels = static_cast<int>(readUint(body + 2, 2, false));
            rate = readUint(body + 4, 4, false);
            bits = static_cast<int>(readUint(body + 14, 2, false));
            if (format == 0xFFFE && avail >= 26) format = static_cast<int>(readUint(body + 24, 2, false));
        } else if (wav && !std::memcmp(h, "data", 4)) {
            data = body; dataBytes = avail;
        } else if (aiff && !std::memcmp(h, "COMM", 4) && avail >= 18) {
            channels = static_cast<int>(readUint(body, 2, true));
            bits = static_cast<int>(readUint(body + 6, 2, true));
            rate = extended80(body + 8);
            if (aifc && avail >= 22) {
                const auto is = [body](const char* id) { return !std::memcmp(body + 18, id, 4); };
                little = is("sowt");
                aifcFloat = is("fl32") || is("FL32") || is("fl64") || is("FL64");
                if (is("fl32") || is("FL32")) bits = 32;
                else if (is("fl64") || is("FL64")) bits = 64;
                else if (is("in24")) bits = 24;
                else if (is("in32")) bits = 32;
                badCompression = !(little || aifcFloat || is("NONE") || is("twos") || is("in24") || is("in32"));
            }
        } else if (aiff && !std::memcmp(h, "SSND", 4) && avail >= 8) {
            const size_t offset = readUint(body, 4, true);
            if (8 + offset < avail) { data = body + 8 + offset; dataBytes = avail - 8 - offset; }
        }
        pos += 8 + len + (len & 1);
    }
    const bool isFloat = (wav && format == 3) || aifcFloat;
    if (!data || channels < 1 || channels > 32 || !(rate >= 8000 && rate <= 768000)
        || (bits != 8 && bits != 16 && bits != 24 && bits != 32 && !(isFloat && bits == 64))
        || (isFloat && bits != 32 && bits != 64) || (wav && format != 1 && format != 3) || badCompression) {
        error = "unsupported or damaged audio encoding: " + path;
        return false;
    }
    out.sampleRate = rate;
    if (!decode(data, dataBytes, channels, bits, isFloat, aiff && !little, wav, out)) { error = "no audio frames: " + path; return false; }
    return true;
}

bool writeWav(const std::string& path, const AudioData& d, std::string& error) {
    std::ofstream o(u8p(path), std::ios::binary);
    const uint32_t ch = static_cast<uint32_t>(d.channels.size()), rate = static_cast<uint32_t>(d.sampleRate);
    const uint32_t bytes = static_cast<uint32_t>(d.frames()) * ch * 4;
    const auto u = [&o](uint32_t v, int n) { for (int i = 0; i < n; ++i) o.put(static_cast<char>((v >> (8 * i)) & 255)); };
    o << "RIFF"; u(36 + bytes, 4); o << "WAVEfmt "; u(16, 4); u(3, 2); u(ch, 2); u(rate, 4);
    u(rate * ch * 4, 4); u(ch * 4, 2); u(32, 2); o << "data"; u(bytes, 4);
    for (size_t f = 0; f < d.frames(); ++f)
        for (const auto& c : d.channels) { uint32_t v; std::memcpy(&v, &c[f], 4); u(v, 4); }
    if (!o) { error = "cannot write " + path; return false; }
    return true;
}

} // namespace sfim
