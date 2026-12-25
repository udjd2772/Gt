#pragma once
#include "Core/Json.h"
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace sfim {

inline constexpr int kMaxPartials = 64;
inline constexpr int kNoiseBands = 8;
inline constexpr int kProfileFormatVersion = 1;
/** Centre frequencies of the residual-noise octave bands. */
inline constexpr std::array<double, kNoiseBands> kNoiseBandHz{62.5, 125, 250, 500, 1000, 2000, 4000, 8000};

struct PartialModel {
    float amp = 0;        ///< linear peak amplitude at onset
    float cents = 0;      ///< deviation from the stiff-string law
    float t60Fast = 1;    ///< prompt decay, seconds
    float t60Slow = 4;    ///< aftersound decay, seconds
    float slowMix = 0.3f; ///< fraction of amp in the aftersound
    float phase = 0;      ///< initial phase, radians
};

/** One measured (or designed) key at one dynamic level. Numbers only, no audio. */
struct NoteModel {
    int midi = 60;
    float velocity = 0.7f;  ///< 0..1 dynamic this model represents
    int roundRobin = 0;
    float f0 = 261.63f;     ///< frequency of partial 1
    float inharmonicity = 0.0004f;
    int strings = 3;
    float detuneCents = 0.8f;
    float attackMs = 2.0f;
    float releaseT60 = 0.25f;
    int partialCount = 0;
    std::array<PartialModel, kMaxPartials> partials{};
    std::array<float, kNoiseBands> noiseAmp{}; ///< RMS of the onset residual per band
    float noiseT60 = 0.08f;
    float confidence = 1.0f;
};

struct BodyMode { float hz = 100, q = 20, gain = 0.1f; };

struct MechanicalModel {
    float keyOffAmp = 0.006f, keyOffHz = 900, keyOffT60 = 0.06f;
    float pedalAmp = 0.010f, pedalHz = 220, pedalT60 = 0.35f;
    float thumpAmp = 0.02f, thumpHz = 110, thumpT60 = 0.07f;
};

struct SpaceModel { float reverbT60 = 1.8f, reverbDamping = 0.45f, reverbMix = 0.12f, width = 1.0f; };

struct InstrumentProfile {
    std::string name = "Untitled", category = "Piano", library, engineVersion = "1.0.0";
    int formatVersion = kProfileFormatVersion;
    bool hammered = true;   ///< struck strings: enables hammer model, dampers, pedals
    bool sustaining = false;///< organ/bowed style: no decay while the key is held
    int lowestUndamped = 90;///< keys from here up have no dampers
    MechanicalModel mechanical;
    SpaceModel space;
    std::vector<BodyMode> body;
    std::vector<NoteModel> notes;
    float qualityScore = 1.0f;

    /** Checks ranges and finiteness. Returns false with a reason. */
    bool validate(std::string& error) const;
    /** Sorts notes by (midi, velocity, roundRobin). Required before build(). */
    void sortNotes();
    /**
        Real-time safe: interpolates the model for a key and velocity into out.
        roundRobinCounter cycles measured repetitions.
    */
    void build(int midi, float velocity, unsigned roundRobinCounter, NoteModel& out) const;

    std::string serialize() const;                 ///< JSON with CRC32 integrity field
    static bool deserialize(const std::string& text, InstrumentProfile& out, std::string& error);
    bool saveFile(const std::string& utf8Path, std::string& error) const;
    static bool loadFile(const std::string& utf8Path, InstrumentProfile& out, std::string& error);
};

/** Built-in instruments designed analytically (not measured from recordings). */
InstrumentProfile makeDefaultPiano();
InstrumentProfile makeElectricPiano();
InstrumentProfile makeDrawbarOrgan();
InstrumentProfile makeNylonGuitar();

uint32_t crc32(const std::string& data);

} // namespace sfim
