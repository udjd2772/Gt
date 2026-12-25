// Analytically designed instruments. These are physics-informed formulas,
// NOT measurements of any recording.
#include "Profiles/InstrumentProfile.h"
#include "Core/Common.h"

namespace sfim {

InstrumentProfile makeDefaultPiano() {
    InstrumentProfile p;
    p.name = "Concert Grand (designed)";
    p.category = "Piano";
    for (int key = 21; key <= 108; key += 3) {
        for (const float vel : {0.25f, 0.62f, 1.0f}) {
            const double x = (key - 21) / 87.0;
            NoteModel n;
            n.midi = key; n.velocity = vel;
            // Railsback-style stretch: flat bass, sharp treble.
            const double stretch = 18.0 * std::pow((key - 66) / 42.0, 3.0);
            n.f0 = static_cast<float>(midiToHz(key + stretch / 100.0));
            // Inharmonicity: minimum in the tenor, rising both ways.
            n.inharmonicity = static_cast<float>(std::exp(-0.0846 * key - 3.64) + std::exp(0.0936 * key - 13.6));
            n.inharmonicity = std::clamp(n.inharmonicity, 5.0e-5f, 0.02f);
            n.strings = key < 33 ? 1 : (key < 45 ? 2 : 3);
            n.detuneCents = static_cast<float>(0.35 + 0.9 * x);
            n.attackMs = static_cast<float>(4.0 - 3.0 * x - 0.8 * vel);
            n.releaseT60 = static_cast<float>(0.45 - 0.3 * x);
            const double baseSlow = 28.0 * std::exp(-3.0 * x) + 0.9;
            const double strike = 1.0 / 8.3; // hammer strike position
            int count = 0;
            double sum = 0.0;
            for (int h = 1; h <= kMaxPartials; ++h) {
                const double f = h * n.f0 * std::sqrt((1.0 + n.inharmonicity * h * h) / (1.0 + n.inharmonicity));
                if (f > 15000.0) break;
                auto& q = n.partials[static_cast<size_t>(h - 1)];
                const double comb = std::abs(std::sin(kPi * h * strike)) + 0.04;
                const double tilt = 1.0 / std::pow(double(h), 0.85);
                const double cutoff = (700.0 + 5200.0 * vel * vel) * (0.7 + 0.8 * x);
                const double hammer = 1.0 / (1.0 + std::pow(f / cutoff, 2.0));
                // Soundboard radiates the lowest fundamentals weakly.
                const double radiation = (f * f) / (f * f + 70.0 * 70.0);
                q.amp = static_cast<float>(comb * tilt * hammer * radiation);
                const double loss = 1.0 + 0.12 * (h - 1) + std::pow(f / 3500.0, 2.0);
                q.t60Slow = static_cast<float>(std::max(0.08, baseSlow / loss));
                q.t60Fast = static_cast<float>(std::max(0.05, baseSlow * 0.22 / loss));
                q.slowMix = 0.28f;
                q.phase = 0.0f;
                sum += q.amp * q.amp;
                count = h;
            }
            n.partialCount = std::max(1, count);
            const double target = 0.11 * std::pow(double(vel), 1.6) * (1.0 - 0.3 * x);
            const float g = static_cast<float>(target / std::sqrt(std::max(sum, 1.0e-12)));
            for (int i = 0; i < n.partialCount; ++i) n.partials[static_cast<size_t>(i)].amp *= g;
            for (int b = 0; b < kNoiseBands; ++b) {
                const double f = kNoiseBandHz[static_cast<size_t>(b)];
                const double centre = 500.0 + 3500.0 * x + 1500.0 * vel;
                const double shape = std::exp(-0.5 * std::pow(std::log2(f / centre) / 1.6, 2.0));
                n.noiseAmp[static_cast<size_t>(b)] = static_cast<float>(0.012 * shape * vel * vel);
            }
            n.noiseT60 = static_cast<float>(0.09 - 0.05 * x);
            p.notes.push_back(n);
        }
    }
    // Log-spaced soundboard modes with slight irregularity.
    for (int i = 0; i < 24; ++i) {
        const double hz = 55.0 * std::pow(2.0, i * 0.245) * (1.0 + 0.03 * std::sin(i * 2.7));
        p.body.push_back({static_cast<float>(hz), static_cast<float>(18.0 + 1.4 * i),
                          static_cast<float>(0.10 / (1.0 + i * 0.07))});
    }
    p.sortNotes();
    return p;
}

namespace {
InstrumentProfile designedTone(const std::string& name, const std::string& category,
                               const std::vector<std::pair<int, float>>& harmonics,
                               double slow, bool sustaining, double attackMs, double release) {
    InstrumentProfile p;
    p.name = name; p.category = category; p.hammered = false; p.sustaining = sustaining;
    p.lowestUndamped = 128;
    p.mechanical.thumpAmp = 0; p.mechanical.pedalAmp = 0; p.mechanical.keyOffAmp = 0.002f;
    for (int key = 24; key <= 96; key += 12) {
        for (const float vel : {0.3f, 1.0f}) {
            NoteModel n;
            n.midi = key; n.velocity = vel; n.f0 = static_cast<float>(midiToHz(key));
            n.inharmonicity = sustaining ? 0.0f : 0.00002f;
            n.strings = 1; n.detuneCents = 0; n.attackMs = static_cast<float>(attackMs);
            n.releaseT60 = static_cast<float>(release);
            for (const auto& [h, a] : harmonics) {
                if (h * n.f0 > 16000.0f) continue;
                auto& q = n.partials[static_cast<size_t>(h - 1)];
                q.amp = static_cast<float>(0.08 * a * (sustaining ? 1.0 : std::pow(double(vel), 0.4 + 0.25 * h)) * (0.4 + 0.6 * vel));
                const double loss = 1.0 + 0.25 * (h - 1) + (key - 24) / 36.0;
                q.t60Slow = static_cast<float>(slow / loss);
                q.t60Fast = static_cast<float>(slow * 0.3 / loss);
                q.slowMix = 0.45f;
                n.partialCount = std::max(n.partialCount, h);
            }
            if (n.partialCount > 0) p.notes.push_back(n);
        }
    }
    p.sortNotes();
    return p;
}
} // namespace

InstrumentProfile makeElectricPiano() {
    auto p = designedTone("Tine Electric Piano (designed)", "Keyboard",
                          {{1, 1.0f}, {2, 0.35f}, {3, 0.12f}, {4, 0.08f}, {7, 0.14f}}, 9.0, false, 1.5, 0.2);
    p.space.reverbMix = 0.15f;
    return p;
}

InstrumentProfile makeDrawbarOrgan() {
    auto p = designedTone("Drawbar Organ (designed)", "Organ",
                          {{1, 1.0f}, {2, 0.8f}, {3, 0.6f}, {4, 0.4f}, {6, 0.3f}, {8, 0.25f}}, 10.0, true, 6.0, 0.05);
    p.space.reverbMix = 0.2f;
    return p;
}

InstrumentProfile makeNylonGuitar() {
    std::vector<std::pair<int, float>> h;
    for (int k = 1; k <= 20; ++k)
        h.push_back({k, static_cast<float>(std::abs(std::sin(kPi * k / 5.0)) / std::pow(double(k), 1.3) + 0.002)});
    auto p = designedTone("Nylon Plucked String (designed)", "Guitar", h, 6.0, false, 1.0, 0.12);
    p.body = {{98, 22, 0.35f}, {196, 28, 0.25f}, {392, 30, 0.12f}};
    return p;
}

} // namespace sfim
