#pragma once
#include "DSP/Filters.h"
#include "Profiles/InstrumentProfile.h"

namespace sfim {

/** Soundboard / body modes excited by the string mix. */
class ModalBank {
public:
    void configure(const std::vector<BodyMode>& modes, double sampleRate) {
        count = static_cast<int>(std::min<size_t>(modes.size(), res.size()));
        for (int i = 0; i < count; ++i) {
            const auto k = static_cast<size_t>(i);
            res[k].reset();
            res[k].set(modes[k].hz, modes[k].q, sampleRate);
            gain[k] = modes[k].gain;
        }
    }
    void process(const double* in, double* l, double* r, int n, double amount) {
        for (int m = 0; m < count; ++m) {
            const auto k = static_cast<size_t>(m);
            const double g = gain[k] * amount;
            const double gl = (m & 1) ? g * 0.6 : g, gr = (m & 1) ? g : g * 0.6;
            for (int i = 0; i < n; ++i) {
                const double y = res[k].process(in[i]);
                l[i] += y * gl;
                r[i] += y * gr;
            }
        }
    }
    void clear() { for (auto& r : res) r.reset(); }
private:
    std::array<Resonator, 64> res;
    std::array<double, 64> gain{};
    int count = 0;
};

} // namespace sfim
