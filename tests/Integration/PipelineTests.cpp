// Library on disk -> measurement job -> profile file -> library deleted -> play.
#include "TestFramework.h"
#include "TestHelpers.h"
#include "MeasurementEngine/MeasurementJob.h"
#include "Presets/PresetLibrary.h"
#include <memory>

using namespace test;

TEST(Integration, MeasureSaveDeleteLibraryAndPlay) {
    const auto lib = tempDir("library");
    const auto presets = tempDir("library_presets");
    const auto truth = knownInstrument();
    std::string err;
    for (int key = 48; key <= 72; key += 4) {
        auto e = std::make_unique<Engine>();
        Engine::Options o; o.workerThreads = 0;
        e->prepare(o);
        makeDry(*e);
        e->setProfile(std::make_unique<InstrumentProfile>(truth));
        const auto audio = toAudio(render(*e, 2.5, 48000, {MidiEvent::noteOn(key, 100, 240)}), 48000);
        CHECK(writeWav(lib + "/note_midi" + std::to_string(key) + "_v100.wav", audio, err));
    }
    std::vector<SampleRef> samples;
    std::vector<std::string> warnings;
    CHECK(scanLibrary(lib, samples, warnings, err));
    CHECK(samples.size() == 7);

    MeasurementJob job;
    AnalysisSettings cfg;
    cfg.threads = 2;
    CHECK(job.start(samples, cfg, "Measured Known"));
    job.wait();
    CHECK(job.failedCount() == 0);
    CHECK_NEAR(job.progress(), 1.0, 1e-6);
    InstrumentProfile measured;
    CHECK(job.result(measured));
    CHECK(measured.notes.size() == 7);
    CHECK(job.qualityReport().find("Measured notes: 7") != std::string::npos);

    PresetLibrary library;
    library.setDirectory(presets);
    CHECK(library.add(measured, err));
    std::filesystem::remove_all(lib);

    InstrumentProfile loaded;
    CHECK(library.load(int(library.all().size()) - 1, loaded, err));
    auto e = std::make_unique<Engine>();
    Engine::Options o; o.workerThreads = 0;
    e->prepare(o);
    e->setProfile(std::make_unique<InstrumentProfile>(loaded));
    const auto r = render(*e, 1.0, 48000, {MidiEvent::noteOn(62, 100)});
    CHECK(rms(r.l, 0.05, 1.0, 48000) > 0.005);
}

TEST(Integration, FailedFilesAreReportedAndRetryable) {
    MeasurementJob job;
    SampleRef bad; bad.path = "/nonexistent/x.wav"; bad.midi = 60;
    CHECK(job.start({bad}, {}, "x"));
    job.wait();
    CHECK(job.failedCount() == 1);
    InstrumentProfile p;
    CHECK(!job.result(p));
    CHECK(job.failureSummary().find("no note could be measured") != std::string::npos);
    CHECK(job.failureSummary().find("1 x ") != std::string::npos);
    CHECK(job.retryFailed());
    job.wait();
    CHECK(job.failedCount() == 1);
}

TEST(Integration, CancelWhilePaused) {
    MeasurementJob job;
    SampleRef s; s.path = "/nonexistent/x.wav"; s.midi = 60;
    CHECK(job.start(std::vector<SampleRef>(200, s), {}, "x"));
    job.pause(true);
    job.cancel();
    job.wait();
    CHECK(!job.isRunning());
}

TEST(Integration, DetectsOctaveConventionAndUnnamedKeys) {
    const auto lib = tempDir("conventions");
    const auto truth = knownInstrument();
    std::string err;
    const auto renderKey = [&](int key, const std::string& name) {
        auto e = std::make_unique<Engine>();
        Engine::Options o; o.workerThreads = 0;
        e->prepare(o);
        makeDry(*e);
        e->setProfile(std::make_unique<InstrumentProfile>(truth));
        const auto audio = toAudio(render(*e, 2.0, 48000, {MidiEvent::noteOn(key, 100, 240)}), 48000);
        CHECK(writeWav(lib + "/" + name, audio, err));
    };
    renderKey(48, "Keys_C2_v100.wav"); // this library calls middle C "C3"
    renderKey(52, "Keys_E2_v100.wav");
    renderKey(60, "Keys_C3_v100.wav");
    renderKey(67, "take seven.wav");   // no key in the name at all
    std::vector<SampleRef> samples;
    std::vector<std::string> warnings;
    CHECK(scanLibrary(lib, samples, warnings, err));
    CHECK(samples.size() == 4);

    MeasurementJob job;
    AnalysisSettings cfg;
    cfg.threads = 3;
    CHECK(job.start(samples, cfg, "Conventions"));
    job.wait();
    CHECK(job.failedCount() == 0);
    InstrumentProfile p;
    CHECK(job.result(p));
    std::vector<int> keys;
    for (const auto& n : p.notes) keys.push_back(n.midi);
    CHECK((keys == std::vector<int>{48, 52, 60, 67}));
}
