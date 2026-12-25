#pragma once
#include "DSP/Filters.h"
#include "Profiles/InstrumentProfile.h"

namespace sfim {

/**
    Procedural exciter / mechanical noise: PRNG noise through resonators with
    exponential envelopes. Fixed pool, no allocation.
*/
class NoiseBursts {
public:
    void prepare(double sr) { sampleRate = sr; for (auto& b : bursts) b.env = 0; rng.reseed(0x51F1Au); }

    /** amp is the approximate output RMS at onset. */
    void trigger(double hz, double q, double amp, double t60, double pan) {
        if (amp <= 1.0e-6 || hz >= sampleRate * 0.45) return;
        Burst* best = &bursts[0];
        for (auto& b : bursts) if (b.env < best->env) best = &b;
        best->filter.reset();
        best->filter.set(hz, q, sampleRate);
        // Uniform noise has variance 1/3; a band-pass keeps ~ pi*hz/(q*sampleRate) of it.
        const double passed = std::sqrt(std::max(1.0e-4, kPi * hz / (q * sampleRate)) / 3.0);
        best->env = amp / passed;
        best->decay = decayPerSample(t60, sampleRate);
        best->pan = pan;
    }
    void process(double* l, double* r, int n) {
        for (auto& b : bursts) {
            if (b.env < 1.0e-6) continue;
            for (int i = 0; i < n; ++i) {
                const double y = b.filter.process(rng.bipolar()) * b.env;
                b.env *= b.decay;
                l[i] += y * (1.0 - b.pan) * 1.414;
                r[i] += y * b.pan * 1.414;
            }
        }
    }
    void clear() { for (auto& b : bursts) b.env = 0; }
private:
    struct Burst { Resonator filter; double env = 0, decay = 0, pan = 0.5; };
    std::array<Burst, 96> bursts;
    Rng rng;
    double sampleRate = 48000;
};

} // namespace sfim
