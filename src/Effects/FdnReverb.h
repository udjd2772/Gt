#pragma once
#include "Core/Common.h"
#include <vector>

namespace sfim {

/** 8-line feedback delay network with a Householder (lossless) mixing matrix. */
class FdnReverb {
public:
    void prepare(double sr) {
        sampleRate = sr;
        static constexpr double ms[8] = {29.7, 37.1, 41.1, 43.7, 53.3, 59.9, 67.7, 73.1};
        for (int i = 0; i < 8; ++i) {
            lines[static_cast<size_t>(i)].assign(static_cast<size_t>(ms[i] * 0.001 * sr) | 1u, 0.0);
            pos[static_cast<size_t>(i)] = 0;
            lp[static_cast<size_t>(i)] = 0;
        }
        set(1.8, 0.45);
    }
    void set(double t60, double damping) {
        for (size_t i = 0; i < 8; ++i)
            fb[i] = std::pow(10.0, -3.0 * static_cast<double>(lines[i].size()) / (std::max(t60, 0.05) * sampleRate));
        damp = std::clamp(damping, 0.0, 0.95);
    }
    void process(double* l, double* r, int n, double mix) {
        for (int i = 0; i < n; ++i) {
            double v[8], sum = 0.0;
            for (size_t k = 0; k < 8; ++k) {
                const double out = lines[k][pos[k]];
                lp[k] = out * (1.0 - damp) + lp[k] * damp;
                v[k] = lp[k] * fb[k];
                sum += v[k];
            }
            const double h = sum * 0.25; // 2/N
            for (size_t k = 0; k < 8; ++k) {
                lines[k][pos[k]] = v[k] - h + ((k & 1) ? r[i] : l[i]) * 0.25;
                if (++pos[k] == lines[k].size()) pos[k] = 0;
            }
            const double wl = v[0] - v[2] + v[4] - v[6], wr = v[1] - v[3] + v[5] - v[7];
            l[i] += wl * mix;
            r[i] += wr * mix;
        }
    }
    void clear() {
        for (size_t k = 0; k < 8; ++k) { std::fill(lines[k].begin(), lines[k].end(), 0.0); lp[k] = 0; }
    }
private:
    std::array<std::vector<double>, 8> lines;
    std::array<size_t, 8> pos{};
    std::array<double, 8> lp{}, fb{};
    double damp = 0.45, sampleRate = 48000;
};

} // namespace sfim
