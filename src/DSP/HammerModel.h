#pragma once
#include "Core/Common.h"
#include <vector>

namespace sfim {

/**
    Felt hammer with hysteresis (Stulov form) striking a string treated as a
    resistive load of wave impedance Z:
        F = K [ x^p - eps * h ],   h' = (x^p - h) / tau
    The resulting force pulse shapes the partial spectrum: harder blows give
    shorter contact and therefore brighter tone.
*/
class HammerPulse {
public:
    static constexpr int kSteps = 512;

    void simulate(int midi, double velocity01) {
        const double x = std::clamp((midi - 21) / 87.0, 0.0, 1.0);
        const double mass = 0.0095 - 0.0055 * x;               // kg
        const double p = 2.3 + 0.9 * x;                        // felt nonlinearity
        const double contactRef = 0.0038 * std::pow(0.2, x);   // s
        const double vRef = 2.0;                               // m/s
        const double w = kPi / contactRef;
        const double xRef = vRef / w;                          // nominal compression
        const double k = mass * w * w * xRef / std::pow(xRef, p);
        const double z = mass * w * 0.55;                      // string load
        const double eps = 0.55, tau = contactRef * 0.12;
        dt = contactRef * 3.0 / kSteps;
        double pos = 0.0, vel = 0.35 + 4.2 * velocity01 * velocity01, str = 0.0, hist = 0.0;
        length = kSteps;
        for (int i = 0; i < kSteps; ++i) {
            const double comp = std::max(0.0, pos - str);
            const double xp = comp > 0.0 ? std::pow(comp, p) : 0.0;
            const double f = std::max(0.0, k * (xp - eps * hist));
            hist += dt * (xp - hist) / tau;
            force[static_cast<size_t>(i)] = static_cast<float>(f);
            vel -= dt * f / mass;
            pos += dt * vel;
            str += dt * f / (2.0 * z);
            if (i > 8 && comp <= 0.0 && vel < 0.0) { length = i + 1; break; }
        }
        dc = magnitude(0.0);
    }

    /** Force spectrum at hz normalised to its DC value (0..~1). */
    double response(double hz) const { return dc > 0.0 ? magnitude(hz) / dc : 1.0; }
    double contactSeconds() const { return length * dt; }

private:
    double magnitude(double hz) const {
        const double w = kTwoPi * hz * dt;
        const double cr = std::cos(w), sr = std::sin(w);
        double c = 1.0, s = 0.0, re = 0.0, im = 0.0;
        for (int i = 0; i < length; ++i) {
            re += force[static_cast<size_t>(i)] * c;
            im -= force[static_cast<size_t>(i)] * s;
            const double nc = c * cr - s * sr;
            s = s * cr + c * sr;
            c = nc;
        }
        return std::sqrt(re * re + im * im);
    }
    std::array<float, kSteps> force{};
    int length = kSteps;
    double dt = 1.0e-5, dc = 0.0;
};

/** Pulse spectra precomputed for every key and 32 dynamics, so note-on is a lookup. */
class HammerTable {
public:
    static constexpr int kKeys = 128, kVelocities = 32, kPoints = 64;
    static constexpr double kLoHz = 30.0, kOctaves = 9.1; // up to ~16 kHz

    /** Built once on first use; call from a non-realtime thread first. */
    static const HammerTable& get() {
        static const HammerTable table;
        return table;
    }
    double response(int key, double velocity01, double hz) const {
        const double v = std::clamp(velocity01, 0.0, 1.0) * (kVelocities - 1);
        const double f = std::clamp(std::log2(std::max(hz, kLoHz) / kLoHz) / kOctaves, 0.0, 1.0) * (kPoints - 1);
        const int v0 = std::min(int(v), kVelocities - 2), f0 = std::min(int(f), kPoints - 2);
        const double tv = v - v0, tf = f - f0;
        const auto at = [this, key](int vi, int fi) {
            return double(data[size_t((std::clamp(key, 0, kKeys - 1) * kVelocities + vi) * kPoints + fi)]);
        };
        return (at(v0, f0) * (1 - tf) + at(v0, f0 + 1) * tf) * (1 - tv)
               + (at(v0 + 1, f0) * (1 - tf) + at(v0 + 1, f0 + 1) * tf) * tv;
    }

private:
    HammerTable() : data(size_t(kKeys * kVelocities * kPoints)) {
        HammerPulse pulse;
        for (int k = 0; k < kKeys; ++k)
            for (int v = 0; v < kVelocities; ++v) {
                pulse.simulate(k, v / double(kVelocities - 1));
                for (int f = 0; f < kPoints; ++f)
                    data[size_t((k * kVelocities + v) * kPoints + f)] =
                        float(pulse.response(kLoHz * std::pow(2.0, kOctaves * f / (kPoints - 1))));
            }
    }
    std::vector<float> data;
};

} // namespace sfim
