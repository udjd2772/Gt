#pragma once
#include "Core/Common.h"

namespace sfim {

/** Constant 0 dB peak band-pass / two-pole resonator (RBJ form, TDF-II). */
struct Resonator {
    double b0 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void set(double hz, double q, double sampleRate) {
        const double w = kTwoPi * std::clamp(hz, 5.0, sampleRate * 0.45) / sampleRate;
        const double alpha = std::sin(w) / (2.0 * std::max(q, 0.1));
        const double a0 = 1.0 + alpha;
        b0 = alpha / a0; a1 = -2.0 * std::cos(w) / a0; a2 = (1.0 - alpha) / a0;
    }
    double process(double x) {
        const double y = b0 * x + z1;
        z1 = -a1 * y + z2;
        z2 = -b0 * x - a2 * y;
        return y;
    }
    void reset() { z1 = z2 = 0; }
};

struct DcBlocker {
    double x1 = 0, y1 = 0, r = 0.999;
    void prepare(double sampleRate) { r = 1.0 - kTwoPi * 8.0 / sampleRate; x1 = y1 = 0; }
    double process(double x) { const double y = x - x1 + r * y1; x1 = x; y1 = y; return y; }
};

} // namespace sfim
