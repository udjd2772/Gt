#pragma once
#include <array>
#include <atomic>

namespace sfim {

/** id, display name, minimum, maximum, default */
#define SFIM_PARAMETERS(X) \
    X(MasterVolume, "Master Volume", -60.0f, 12.0f, 0.0f) \
    X(Brightness, "Brightness", 0.0f, 1.0f, 0.5f) \
    X(Velocity, "Velocity Curve", 0.0f, 1.0f, 0.5f) \
    X(Attack, "Attack", 0.0f, 1.0f, 0.5f) \
    X(Decay, "Decay", 0.0f, 1.0f, 0.5f) \
    X(Release, "Release", 0.0f, 1.0f, 0.5f) \
    X(Inharmonicity, "Inharmonicity", 0.0f, 2.0f, 1.0f) \
    X(Detune, "Detuning", 0.0f, 3.0f, 1.0f) \
    X(Resonance, "Body Resonance", 0.0f, 2.0f, 1.0f) \
    X(Sympathetic, "Sympathetic Resonance", 0.0f, 2.0f, 1.0f) \
    X(HammerNoise, "Hammer Noise", 0.0f, 2.0f, 1.0f) \
    X(MechanicalNoise, "Mechanical Noise", 0.0f, 2.0f, 1.0f) \
    X(PedalNoise, "Pedal Noise", 0.0f, 2.0f, 1.0f) \
    X(Reverb, "Reverb", 0.0f, 2.0f, 1.0f) \
    X(Width, "Stereo Width", 0.0f, 2.0f, 1.0f)

enum class Param : int {
#define SFIM_ENUM(id, name, lo, hi, def) id,
    SFIM_PARAMETERS(SFIM_ENUM)
#undef SFIM_ENUM
    Count
};

inline constexpr int kNumParams = static_cast<int>(Param::Count);

struct ParamInfo { const char* id; const char* name; float min, max, def; };

inline constexpr std::array<ParamInfo, kNumParams> kParamInfo{{
#define SFIM_INFO(id, name, lo, hi, def) {#id, name, lo, hi, def},
    SFIM_PARAMETERS(SFIM_INFO)
#undef SFIM_INFO
}};

/** Lock-free parameter store shared between UI/host and the audio thread. */
class Parameters {
public:
    Parameters() { reset(); }
    void reset() { for (int i = 0; i < kNumParams; ++i) values[size_t(i)].store(kParamInfo[size_t(i)].def); }
    void set(Param p, float v) {
        const auto& i = kParamInfo[size_t(p)];
        if (v != v) return; // reject NaN
        values[size_t(p)].store(v < i.min ? i.min : (v > i.max ? i.max : v), std::memory_order_relaxed);
    }
    float get(Param p) const { return values[size_t(p)].load(std::memory_order_relaxed); }
private:
    std::array<std::atomic<float>, kNumParams> values;
};

} // namespace sfim
