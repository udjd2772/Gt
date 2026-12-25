#pragma once
#include <string>
#include <vector>

namespace sfim {

struct SampleRef {
    std::string path;          ///< absolute UTF-8 path
    int midi = -1;             ///< -1 = unknown, needs manual mapping
    int loVel = 1, hiVel = 127;
    int roundRobin = 0;
    bool release = false;      ///< key-off sample
    bool pedal = false;        ///< pedal noise sample
    bool keyFromName = false;  ///< key came from a note name, whose octave convention varies
    std::string mic;           ///< microphone/perspective tag, if detected
};

/** "C4", "F#3", "Bb-1" (C4 = 60). Returns -1 if not a note name. */
int parseNoteName(const std::string& token);
/** Guesses key, velocity, round robin and trigger from a file name. */
SampleRef mappingFromFileName(const std::string& path);
/** Reads regions of an SFZ file (global/master/group inheritance, default_path). */
bool parseSfz(const std::string& sfzPath, std::vector<SampleRef>& out, std::vector<std::string>& warnings, std::string& error);
/** Recursively finds audio files; uses SFZ files when present, file names otherwise. */
bool scanLibrary(const std::string& directory, std::vector<SampleRef>& out, std::vector<std::string>& warnings, std::string& error);
/** Narrows "v1, v2, v3..." layer indices into velocity ranges per key. */
void assignLayerRanges(std::vector<SampleRef>& samples);

bool saveMappingCsv(const std::string& path, const std::vector<SampleRef>&, std::string& error);
bool loadMappingCsv(const std::string& path, std::vector<SampleRef>&, std::string& error);

} // namespace sfim
