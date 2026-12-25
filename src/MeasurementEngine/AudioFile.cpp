#include "MeasurementEngine/AudioFile.h"
#include <algorithm>
#include <array>
#include <cstdlib>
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

/**
    Kontakt's lossless "NCW" compressed wave (unencrypted files). Written from the
    interoperability notes of github.com/monomadic/ncw: a 120 byte header, a block
    offset table, then per 512-frame block one delta or raw packed sub-block per channel.
*/
bool isNcw(const uint8_t* f) {
    return f[0] == 0x01 && f[1] == 0xA8 && f[2] == 0x9E && f[3] == 0xD6 && (f[4] == 0x30 || f[4] == 0x31)
        && f[5] == 0x01 && f[6] == 0 && f[7] == 0;
}

bool decodeNcw(const std::vector<uint8_t>& f, AudioData& out) {
    constexpr size_t kHeader = 120, kBlock = 512;
    if (f.size() < kHeader) return false;
    const int channels = static_cast<int>(readUint(&f[8], 2, false));
    const int bits = static_cast<int>(readUint(&f[10], 2, false));
    const double rate = readUint(&f[12], 4, false);
    const uint64_t frames = readUint(&f[16], 4, false);
    const uint64_t table = readUint(&f[20], 4, false), data = readUint(&f[24], 4, false), dataSize = readUint(&f[28], 4, false);
    const uint64_t blocks = (frames + kBlock - 1) / kBlock;
    if (channels < 1 || channels > 32 || (bits != 8 && bits != 16 && bits != 24 && bits != 32)
        || !(rate >= 8000 && rate <= 768000) || frames == 0 || frames * static_cast<uint64_t>(channels) > (1u << 28)
        || table < kHeader || data < table || data - table != (blocks + 1) * 4 || data > f.size() || dataSize > f.size() - data)
        return false;
    // Every sub-block occupies at least 16 + 128 bytes, so a tiny file cannot claim a huge length.
    if (blocks * static_cast<uint64_t>(channels) * (16 + 128) > dataSize) return false;

    out.sampleRate = rate;
    out.channels.assign(static_cast<size_t>(channels), std::vector<float>(static_cast<size_t>(frames)));
    std::vector<std::array<uint32_t, kBlock>> block(static_cast<size_t>(channels));
    std::vector<char> isFloat(static_cast<size_t>(channels));
    const float scale = 1.0f / static_cast<float>(uint64_t{1} << (bits - 1));
    for (uint64_t b = 0; b < blocks; ++b) {
        size_t pos = readUint(&f[table + b * 4], 4, false);
        const size_t end = readUint(&f[table + (b + 1) * 4], 4, false);
        if (end > dataSize || pos > end) return false;
        bool midSide = false;
        for (int c = 0; c < channels; ++c) {
            if (end - pos < 16) return false;
            const uint8_t* h = &f[data + pos];
            if (h[0] != 0x16 || h[1] != 0x0C || h[2] != 0x9A || h[3] != 0x3E) return false;
            uint32_t value = readUint(h + 4, 4, false);
            const int width = static_cast<int16_t>(readUint(h + 8, 2, false));
            const uint32_t flags = readUint(h + 10, 2, false);
            const int n = std::abs(width);
            // Widths 0 and 1 are not part of the format as far as it is understood.
            if (n < 2 || n > 32 || end - pos - 16 < static_cast<size_t>(n) * kBlock / 8) return false;
            if (c == 0) midSide = (flags & 1) != 0;
            isFloat[static_cast<size_t>(c)] = (flags & 2) != 0;
            const uint8_t* p = h + 16;
            const uint64_t mask = (uint64_t{1} << n) - 1;
            uint64_t acc = 0;
            int have = 0;
            for (size_t i = 0; i < kBlock; ++i) {
                while (have < n) { acc |= static_cast<uint64_t>(*p++) << have; have += 8; }
                uint32_t v = static_cast<uint32_t>(acc & mask);
                acc >>= n;
                have -= n;
                if (n < 32 && (v & (1u << (n - 1)))) v |= ~static_cast<uint32_t>(mask); // sign extend
                if (width > 0) { block[static_cast<size_t>(c)][i] = value; value += v; } // delta coded
                else block[static_cast<size_t>(c)][i] = v;
            }
            pos += 16 + static_cast<size_t>(n) * kBlock / 8;
        }
        if (midSide && channels != 2) return false;
        const size_t first = static_cast<size_t>(b) * kBlock;
        const size_t count = std::min<size_t>(kBlock, static_cast<size_t>(frames) - first);
        for (size_t i = 0; i < count; ++i) {
            if (midSide) {
                uint32_t& m = block[0][i];
                uint32_t& s = block[1][i];
                if (isFloat[0]) {
                    float fm, fs;
                    std::memcpy(&fm, &m, 4);
                    std::memcpy(&fs, &s, 4);
                    const float l = fm + fs, r = fm - fs;
                    std::memcpy(&m, &l, 4);
                    std::memcpy(&s, &r, 4);
                } else {
                    const uint32_t l = m + s, r = m - s;
                    m = l;
                    s = r;
                }
            }
            for (size_t c = 0; c < static_cast<size_t>(channels); ++c) {
                float v;
                if (isFloat[c]) std::memcpy(&v, &block[c][i], 4);
                else v = static_cast<float>(static_cast<int32_t>(block[c][i])) * scale;
                out.channels[c][first + i] = std::isfinite(v) ? v : 0.0f;
            }
        }
    }
    return true;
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
    if (isNcw(f.data())) {
        if (decodeNcw(f, out)) return true;
        error = "damaged, encrypted or unsupported NCW file: " + path;
        return false;
    }
    if (!wav && !aiff) { error = "not a WAV, AIFF or NCW file: " + path; return false; }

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
