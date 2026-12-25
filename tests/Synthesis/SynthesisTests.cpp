#include "TestFramework.h"
#include "TestHelpers.h"
#include <atomic>
#include <memory>

using namespace test;
extern std::atomic<long> gAllocations;

static std::unique_ptr<Engine> makeEngine(double sr = 48000, int workers = 0) {
    auto e = std::make_unique<Engine>();
    Engine::Options o;
    o.sampleRate = sr; o.workerThreads = workers;
    e->prepare(o);
    e->setProfile(std::make_unique<InstrumentProfile>(makeDefaultPiano()));
    return e;
}
static bool finite(const Render& r) {
    for (size_t i = 0; i < r.l.size(); ++i)
        if (!std::isfinite(r.l[i]) || !std::isfinite(r.r[i]) || std::abs(r.l[i]) > 1.0 || std::abs(r.r[i]) > 1.0) return false;
    return true;
}

TEST(Synthesis, NoteSoundsAndReleases) {
    auto e = makeEngine();
    const auto r = render(*e, 4.0, 48000, {MidiEvent::noteOn(60, 100), MidiEvent::noteOff(60, 48000)});
    CHECK(finite(r));
    CHECK(rms(r.l, 0.05, 0.5, 48000) > 0.005);
    CHECK(rms(r.l, 3.0, 4.0, 48000) < 0.1 * rms(r.l, 0.5, 1.0, 48000));
    CHECK(e->activeVoices() == 0);
}

TEST(Synthesis, SustainPedalHoldsNotes) {
    auto a = makeEngine(), b = makeEngine();
    makeDry(*a); makeDry(*b);
    const std::vector<MidiEvent> base{MidiEvent::noteOn(60, 100), MidiEvent::noteOff(60, 24000)};
    auto pedal = base;
    pedal.push_back(MidiEvent::controller(64, 127, 100));
    pedal.push_back(MidiEvent::controller(64, 0, 96000));
    const auto dry = render(*a, 3.0, 48000, base), held = render(*b, 3.0, 48000, pedal);
    CHECK(rms(held.l, 1.2, 1.8, 48000) > 5 * rms(dry.l, 1.2, 1.8, 48000));
    CHECK(rms(held.l, 2.6, 3.0, 48000) < 0.3 * rms(held.l, 1.2, 1.8, 48000));
}

TEST(Synthesis, AllKeysVelocitiesAndSampleRates) {
    for (const double sr : {22050.0, 44100.0, 96000.0, 192000.0}) {
        auto e = makeEngine(sr);
        std::vector<MidiEvent> ev;
        for (int k = 0; k < 128; k += 3) ev.push_back(MidiEvent::noteOn(k, 1 + k, int(k * 0.004 * sr)));
        const auto r = render(*e, 1.0, sr, ev, 113);
        CHECK(finite(r));
        CHECK(rms(r.l, 0.3, 1.0, sr) > 0.001);
    }
}

TEST(Synthesis, ExtremeParametersStayFinite) {
    for (const bool high : {false, true}) {
        auto e = makeEngine();
        for (int i = 0; i < kNumParams; ++i)
            e->parameters().set(Param(i), high ? kParamInfo[size_t(i)].max : kParamInfo[size_t(i)].min);
        std::vector<MidiEvent> ev{MidiEvent::controller(64, 127), MidiEvent::pitchBend(16383, 4000), MidiEvent::controller(1, 127, 5000)};
        for (int k = 21; k < 109; k += 5) ev.push_back(MidiEvent::noteOn(k, 127, 100 + k * 50));
        CHECK(finite(render(*e, 1.0, 48000, ev)));
    }
}

TEST(Synthesis, PolyphonyLimitsAndStealing) {
    for (const int poly : {64, 128, 256, 384}) {
        auto e = makeEngine();
        e->setPolyphony(poly);
        std::vector<MidiEvent> ev{MidiEvent::controller(64, 127)};
        // Repeated sweeps under the pedal leave re-strike tails, which fill the pool.
        for (int i = 0; i < 450; ++i) ev.push_back(MidiEvent::noteOn(21 + (i % 88), 80, i * 10));
        const auto r = render(*e, 0.3, 48000, ev);
        CHECK(finite(r));
        CHECK(e->activeVoices() <= poly + Engine::kFadeSlots);
        CHECK(e->activeVoices() >= std::min(poly, 384) - 4);
    }
}

TEST(Synthesis, RepeatedStrikeKeepsBoundedTails) {
    auto e = makeEngine();
    std::vector<MidiEvent> ev{MidiEvent::controller(64, 127)};
    for (int i = 0; i < 100; ++i) ev.push_back(MidiEvent::noteOn(48, 110, i * 1200));
    const auto r = render(*e, 3.0, 48000, ev);
    CHECK(finite(r));
    CHECK(e->activeVoices() > 1 && e->activeVoices() <= 1 + Engine::kTailsPerKey);
}

TEST(Synthesis, MultithreadedMatchesSingleThreaded) {
    auto a = makeEngine(48000, 0), b = makeEngine(48000, 3);
    a->setPolyphony(128); b->setPolyphony(128);
    std::vector<MidiEvent> ev;
    for (int i = 0; i < 60; ++i) ev.push_back(MidiEvent::noteOn(30 + i, 90, i * 16));
    const auto x = render(*a, 1.0, 48000, ev), y = render(*b, 1.0, 48000, ev);
    double diff = 0;
    for (size_t i = 0; i < x.l.size(); ++i) diff = std::max(diff, std::abs(x.l[i] - y.l[i]));
    CHECK(diff < 1e-6);
}

TEST(Synthesis, ProcessDoesNotAllocate) {
    auto e = makeEngine(48000, 2);
    std::vector<double> l(512), r(512);
    e->process(l.data(), r.data(), 512, nullptr, 0); // adopts the profile
    std::vector<MidiEvent> ev;
    for (int i = 0; i < 40; ++i) ev.push_back(MidiEvent::noteOn(40 + i, 100, i));
    ev.push_back(MidiEvent::controller(64, 127, 50));
    for (int i = 0; i < 40; ++i) ev.push_back(MidiEvent::noteOff(40 + i, 100 + i));
    const long before = gAllocations.load();
    e->process(l.data(), r.data(), 512, ev.data(), int(ev.size()));
    for (int i = 0; i < 50; ++i) e->process(l.data(), r.data(), 512, nullptr, 0);
    CHECK(gAllocations.load() == before);
}

TEST(Synthesis, ProfileSwapWhilePlaying) {
    auto e = makeEngine();
    std::vector<double> l(256), r(256);
    const auto on = MidiEvent::noteOn(60, 100);
    for (int i = 0; i < 20; ++i) {
        e->setProfile(std::make_unique<InstrumentProfile>(i % 2 ? makeDrawbarOrgan() : makeNylonGuitar()));
        e->process(l.data(), r.data(), 256, &on, 1);
        e->collectGarbage();
    }
    e->panic();
    e->process(l.data(), r.data(), 256, nullptr, 0);
    CHECK(e->activeVoices() == 0);
}

TEST(Synthesis, MidiChannelFilterAndMasterVolume) {
    auto e = makeEngine();
    e->setMidiChannel(2);
    auto r = render(*e, 0.2, 48000, {MidiEvent::noteOn(60, 100)});
    CHECK(e->activeVoices() == 0);
    e->setMidiChannel(0);
    e->parameters().set(Param::MasterVolume, -60);
    const auto quiet = render(*e, 1.0, 48000, {MidiEvent::noteOn(60, 100)});
    CHECK(rms(quiet.l, 0.5, 1.0, 48000) < 0.001);
}

TEST(Synthesis, LongRunHasNoDrift) {
    auto e = makeEngine();
    e->setProfile(std::make_unique<InstrumentProfile>(makeDrawbarOrgan()));
    const auto r = render(*e, 30.0, 48000, {MidiEvent::noteOn(60, 100), MidiEvent::noteOn(67, 100)}, 512);
    CHECK(finite(r));
    CHECK_NEAR(rms(r.l, 25, 29, 48000) / rms(r.l, 5, 9, 48000), 1.0, 0.1);
    double dc = 0;
    for (size_t i = r.l.size() - 48000; i < r.l.size(); ++i) dc += r.l[i] / 48000.0;
    CHECK(std::abs(dc) < 0.002);
}
