#pragma once
#include "DSP/HammerModel.h"
#include "DSP/PartialKernel.h"
#include "Profiles/InstrumentProfile.h"
#include "SynthesisEngine/Parameters.h"

namespace sfim {

struct NoteOnContext {
    double sampleRate = 48000;
    const InstrumentProfile* profile = nullptr;
    const Parameters* params = nullptr;
    float velocity = 0.7f;   ///< after the velocity curve
    const HammerTable* hammer = nullptr;
    bool soft = false;       ///< una corda
    int maxLanes = kMaxLanes;
};

/** One sounding key: a resonator bank plus damper state. All storage is inline. */
class Voice {
public:
    enum class State { Idle, Held, Sustained, Released, Stolen };

    void start(const NoteOnContext&, const NoteModel&);
    /** 0 = damper fully lifted, 1 = fully down. */
    void setDamping(float amount);
    void setBend(double ratio);
    void steal();
    void kill() { state = State::Idle; lanes = 0; }
    /** Adds up to kChunk samples into left/right. */
    void render(KernelFn kernel, double* left, double* right, int n);

    bool active() const { return state != State::Idle; }
    float level() const { return lastLevel; }

    State state = State::Idle;
    int note = -1;
    uint64_t age = 0;
    bool keyDown = false, sostenutoHeld = false;
    bool restruck = false; ///< tail of a key that has been struck again

private:
    void updateDecays();
    PartialState bank{};
    float omega[kMaxLanes]{}, base1[kMaxLanes]{}, base2[kMaxLanes]{}, releaseRate[kMaxLanes]{};
    int lanes = 0;
    float damping = 0, lastLevel = 0;
    double bendRatio = 1.0;
    float gain = 1, attackGain = 0, attackStep = 1, stealStep = 0;
};

} // namespace sfim
