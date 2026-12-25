#pragma once
#include "MeasurementEngine/AudioFile.h"
#include "MeasurementEngine/Mapping.h"
#include "Profiles/InstrumentProfile.h"

namespace sfim {

struct AnalysisSettings {
    int binsPerOctave = 36;      ///< VQT resolution (36 or 48)
    double maxSeconds = 12.0;    ///< analysed length per sample
    int maxPartials = kMaxPartials;
    int threads = 0;             ///< 0 = automatic
    bool stringedKeyboard = true;///< assume piano string layout for unison count
    bool detectKeys = true;      ///< find missing keys and octave convention from the audio
};

struct NoteReport {
    std::string file;
    int midi = -1;
    float f0 = 0, inharmonicity = 0;
    float tuningCents = 0;     ///< measured f0 vs equal temperament
    float decayFit = 0;        ///< mean R^2 of the decay models
    float inharmonicityFit = 0;
    float noiseSnrDb = 0;      ///< peak level over the measured noise floor
    float confidence = 0;
    float brightnessStart = 0, brightnessEnd = 0; ///< VQT spectral centroid, Hz
    std::vector<std::string> warnings;
};

struct SampleAnalysis {
    NoteModel model;
    NoteReport report;
    std::vector<float> residualGrid; ///< log-frequency residual spectrum for body modes
};

inline constexpr int kBodyGridSize = 160; ///< 50 Hz upward, 24 points per octave

/** Fundamental as a (fractional) MIDI note number, or a negative value if nothing periodic is found. */
double estimateMidiPitch(const AudioData&);

/** Measures one note. Returns false (with error) if nothing reliable can be extracted. */
bool analyzeNote(const AudioData&, const SampleRef&, const AnalysisSettings&, SampleAnalysis&, std::string& error);

/** Level, centre frequency and decay of a noise-like (release or pedal) sample. */
struct NoiseMeasurement { float amp = 0, hz = 500, t60 = 0.1f; };
bool analyzeNoise(const AudioData&, NoiseMeasurement&, std::string& error);

} // namespace sfim
