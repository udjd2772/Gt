#pragma once
#include "Core/Common.h"
#include <vector>

namespace sfim {

/**
    Digital-waveguide string: delay line, first-order all-pass fractional delay,
    one-zero loss filter and a small dispersion all-pass in the loop.
    Loop gain is strictly below one, so the structure is unconditionally stable.
*/
class WaveguideString {
public:
    void prepare(double hz, double sampleRate, double t60, double dispersion) {
        frequency = hz;
        disp = std::clamp(dispersion, 0.0, 0.5);
        const double w = kTwoPi * hz / sampleRate;
        // Phase delay of the in-loop filters at the fundamental.
        const double lossDelay = std::atan2(kLoss * std::sin(w), 1.0 - kLoss + kLoss * std::cos(w)) / w;
        const double a = -disp;
        const double apPhase = std::atan2(-std::sin(w), a + std::cos(w)) - std::atan2(-a * std::sin(w), 1.0 + a * std::cos(w));
        const double dispDelay = -apPhase / w;
        const double period = sampleRate / hz - lossDelay - dispDelay;
        int whole = static_cast<int>(std::floor(period - 0.3));
        whole = std::max(whole, 1);
        const double frac = period - whole;
        frac_a = (1.0 - frac) / (1.0 + frac);
        line.assign(static_cast<size_t>(whole), 0.0f);
        pos = 0;
        setT60(t60);
        clear();
    }
    void setT60(double t60) { gain = std::pow(10.0, -3.0 / (std::max(frequency, 1.0) * std::max(t60, 0.01))); }
    void clear() {
        std::fill(line.begin(), line.end(), 0.0f);
        lossState = apX = apY = dX = dY = 0.0;
        energy = 0.0;
    }
    double process(double in) {
        const double out = line[pos];
        const double lp = (1.0 - kLoss) * out + kLoss * lossState;
        lossState = out;
        const double d = -disp * lp + dX + disp * dY;
        dX = lp; dY = d;
        const double ap = frac_a * d + apX - frac_a * apY;
        apX = d; apY = ap;
        line[pos] = static_cast<float>(gain * ap + in);
        if (++pos == line.size()) pos = 0;
        return out;
    }
    double energy = 0.0;
private:
    static constexpr double kLoss = 0.18;
    std::vector<float> line{0.0f};
    size_t pos = 0;
    double frequency = 440, gain = 0.99, frac_a = 0, disp = 0;
    double lossState = 0, apX = 0, apY = 0, dX = 0, dY = 0;
};

/** Sympathetic resonance: waveguide strings driven by the bridge signal while undamped. */
class SympatheticBank {
public:
    static constexpr int kLow = 28, kCount = 61; // E1..E6

    void prepare(double sampleRate) {
        for (int i = 0; i < kCount; ++i) {
            const int key = kLow + i;
            strings[static_cast<size_t>(i)].prepare(midiToHz(key), sampleRate, kRingT60, 0.02 + 0.001 * i);
            active[static_cast<size_t>(i)] = false;
            damped[static_cast<size_t>(i)] = true;
        }
        dampedT60 = 0.08;
    }
    void setDamper(int key, bool lifted) {
        const int i = key - kLow;
        if (i < 0 || i >= kCount) return;
        const auto k = static_cast<size_t>(i);
        if (damped[k] == !lifted) return;
        damped[k] = !lifted;
        strings[k].setT60(lifted ? kRingT60 : dampedT60);
        if (lifted) active[k] = true;
    }
    void process(const double* bridge, double* outL, double* outR, int n, double amount) {
        for (int i = 0; i < kCount; ++i) {
            const auto k = static_cast<size_t>(i);
            if (!active[k]) continue;
            auto& s = strings[k];
            const double pan = 0.2 + 0.6 * i / (kCount - 1.0);
            const double drive = damped[k] ? 0.0 : 0.0025;
            double peak = 0.0;
            for (int j = 0; j < n; ++j) {
                const double y = s.process(bridge[j] * drive);
                peak = std::max(peak, std::abs(y));
                outL[j] += y * amount * (1.0 - pan);
                outR[j] += y * amount * pan;
            }
            s.energy = peak;
            if (damped[k] && peak < 1.0e-6) { s.clear(); active[k] = false; }
        }
    }
    void clear() {
        for (size_t i = 0; i < kCount; ++i) { strings[i].clear(); active[i] = !damped[i]; }
    }
private:
    static constexpr double kRingT60 = 7.0;
    std::array<WaveguideString, kCount> strings;
    std::array<bool, kCount> active{}, damped{};
    double dampedT60 = 0.08;
};

} // namespace sfim
