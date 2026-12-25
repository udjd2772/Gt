#pragma once
#include "MeasurementEngine/AudioFile.h"
#include "SynthesisEngine/Engine.h"
#include <algorithm>

namespace test {
using namespace sfim;

struct Render { std::vector<double> l, r; };

/** Runs the engine in host-sized blocks; events use absolute sample offsets. */
inline Render render(Engine& e, double seconds, double sr, std::vector<MidiEvent> events, int block = 256) {
    const int total = int(seconds * sr);
    Render out{std::vector<double>(size_t(total)), std::vector<double>(size_t(total))};
    std::stable_sort(events.begin(), events.end(), [](const auto& a, const auto& b) { return a.offset < b.offset; });
    size_t ev = 0;
    std::vector<MidiEvent> local;
    local.reserve(events.size());
    for (int pos = 0; pos < total; pos += block) {
        const int n = std::min(block, total - pos);
        local.clear();
        while (ev < events.size() && events[ev].offset < pos + n) {
            auto m = events[ev++];
            m.offset -= pos;
            local.push_back(m);
        }
        e.process(out.l.data() + pos, out.r.data() + pos, n, local.data(), int(local.size()));
    }
    return out;
}

inline double rms(const std::vector<double>& v, double from, double to, double sr) {
    double s = 0;
    const size_t a = size_t(from * sr), b = std::min(v.size(), size_t(to * sr));
    for (size_t i = a; i < b; ++i) s += v[i] * v[i];
    return b > a ? std::sqrt(s / double(b - a)) : 0.0;
}

/** Engine configured for clean, repeatable measurement renders. */
inline void makeDry(Engine& e) {
    for (const auto p : {Param::Resonance, Param::Sympathetic, Param::HammerNoise, Param::MechanicalNoise,
                         Param::PedalNoise, Param::Reverb})
        e.parameters().set(p, 0.0f);
}

/** A single-velocity instrument with exactly known physical parameters. */
inline InstrumentProfile knownInstrument(double B = 0.0004) {
    InstrumentProfile p;
    p.name = "Known";
    p.hammered = false;
    for (int key = 48; key <= 72; key += 4) {
        NoteModel n;
        n.midi = key; n.velocity = 100.0f / 127.0f; n.f0 = float(midiToHz(key)); n.inharmonicity = float(B);
        n.strings = 1; n.detuneCents = 0; n.attackMs = 2; n.releaseT60 = 0.2f;
        n.partialCount = 12;
        for (int h = 1; h <= 12; ++h) n.partials[size_t(h - 1)] = {0.12f / float(h), 0, 4.0f, 4.0f, 0.5f, 0};
        p.notes.push_back(n);
    }
    p.sortNotes();
    return p;
}

inline AudioData toAudio(const Render& r, double sr) {
    AudioData a;
    a.sampleRate = sr;
    a.channels.resize(2);
    for (const auto x : r.l) a.channels[0].push_back(static_cast<float>(x));
    for (const auto x : r.r) a.channels[1].push_back(static_cast<float>(x));
    return a;
}
} // namespace test
