// Round trip: render an instrument with exactly known parameters, measure the
// audio, and compare the estimates with the truth.
#include "TestFramework.h"
#include "TestHelpers.h"
#include "MeasurementEngine/Analyzer.h"
#include <memory>

using namespace test;

static AudioData renderKnown(const InstrumentProfile& p, int key, double seconds) {
    auto e = std::make_unique<Engine>();
    Engine::Options o;
    o.workerThreads = 0;
    e->prepare(o);
    makeDry(*e);
    e->setProfile(std::make_unique<InstrumentProfile>(p));
    return toAudio(render(*e, seconds, 48000, {MidiEvent::noteOn(key, 100, 480)}), 48000);
}

TEST(Measurement, RecoversPitchInharmonicityAndDecay) {
    for (const int key : {48, 60, 72}) {
        const auto truth = knownInstrument(0.0004);
        SampleRef ref;
        ref.path = "synthetic"; ref.midi = key; ref.loVel = ref.hiVel = 100;
        SampleAnalysis a;
        std::string err;
        CHECK(analyzeNote(renderKnown(truth, key, 4.0), ref, {}, a, err));
        CHECK_NEAR(1200 * std::log2(a.model.f0 / midiToHz(key)), 0, 3);
        CHECK_NEAR(a.model.inharmonicity, 0.0004, 0.00006);
        CHECK(a.model.partialCount >= 10);
        CHECK_NEAR(a.model.partials[0].t60Slow, 4.0, 0.6);
        CHECK_NEAR(a.model.partials[1].amp / a.model.partials[0].amp, 0.5, 0.1);
        CHECK(a.report.confidence > 0.7f);
        CHECK(a.report.warnings.empty());
    }
}

TEST(Measurement, RejectsSilenceAndUnmapped) {
    AudioData quiet; quiet.sampleRate = 48000; quiet.channels = {std::vector<float>(48000, 0.0f)};
    SampleRef ref; ref.midi = 60;
    SampleAnalysis a; std::string err;
    CHECK(!analyzeNote(quiet, ref, {}, a, err));
    ref.midi = -1;
    CHECK(!analyzeNote(renderKnown(knownInstrument(), 60, 1.0), ref, {}, a, err));
}

TEST(Measurement, WarnsOnWrongMapping) {
    SampleRef ref; ref.midi = 66; ref.loVel = ref.hiVel = 100;
    SampleAnalysis a; std::string err;
    const bool ok = analyzeNote(renderKnown(knownInstrument(), 60, 2.0), ref, {}, a, err);
    CHECK(!ok || !a.report.warnings.empty());
}

TEST(Measurement, NoiseSample) {
    AudioData a; a.sampleRate = 48000; a.channels = {std::vector<float>(48000, 0.0f)};
    Rng r(3);
    for (int i = 0; i < 24000; ++i) a.channels[0][size_t(i)] = float(0.2 * r.bipolar() * std::pow(10.0, -3.0 * i / (0.2 * 48000)));
    NoiseMeasurement n; std::string err;
    CHECK(analyzeNoise(a, n, err));
    CHECK_NEAR(n.t60, 0.2, 0.1);
    CHECK(n.amp > 0.05f && n.hz > 1000);
}

TEST(Measurement, RecoversStronglyInharmonicTreble) {
    const auto truth = makeDefaultPiano();
    NoteModel t;
    truth.build(96, 100.0f / 127.0f, 0, t);
    SampleRef ref; ref.midi = 96; ref.loVel = ref.hiVel = 100;
    SampleAnalysis a; std::string err;
    CHECK(analyzeNote(renderKnown(truth, 96, 3.0), ref, {}, a, err));
    CHECK_NEAR(a.model.inharmonicity, t.inharmonicity, 0.1 * t.inharmonicity);
    CHECK_NEAR(1200 * std::log2(a.model.f0 / t.f0), 0, 3);
}
