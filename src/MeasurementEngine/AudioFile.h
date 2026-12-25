#pragma once
#include <functional>
#include <string>
#include <vector>

namespace sfim {

struct AudioData {
    double sampleRate = 0;
    std::vector<std::vector<float>> channels;
    size_t frames() const { return channels.empty() ? 0 : channels[0].size(); }
    std::vector<float> mono() const;
};

/** Pluggable decoder: the core reads WAV/AIFF, the application adds FLAC/OGG. */
using AudioLoader = std::function<bool(const std::string& utf8Path, AudioData&, std::string& error)>;

/** PCM 8/16/24/32 and float 32/64 WAV (incl. WAVE_FORMAT_EXTENSIBLE) and uncompressed AIFF. */
bool loadWavOrAiff(const std::string& utf8Path, AudioData& out, std::string& error);
/** 32-bit float WAV, used for tests and offline comparison renders. */
bool writeWav(const std::string& utf8Path, const AudioData& data, std::string& error);

} // namespace sfim
