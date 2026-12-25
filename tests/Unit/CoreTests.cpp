#include "TestFramework.h"
#include "Core/Common.h"
#include "Core/Json.h"
#include "MeasurementEngine/AudioFile.h"
#include "MeasurementEngine/Mapping.h"
#include "Presets/PresetLibrary.h"
#include "SynthesisEngine/Parameters.h"
#include <fstream>
#include <limits>

using namespace sfim;

TEST(Unit, JsonRoundTripAndRejection) {
    Json j = Json::object();
    j.set("a", 1.5).set("s", "q\"\\\n\xED\x94\xBC").set("b", true);
    Json out; std::string err;
    CHECK(Json::parse(j.dump(), out, err));
    CHECK(out["s"].str() == "q\"\\\n\xED\x94\xBC");
    CHECK_NEAR(out["a"].num(), 1.5, 1e-9);
    for (const char* bad : {"{", "[1,]", "{\"a\":}", "1 2", "\"x", "nan", ""}) CHECK(!Json::parse(bad, out, err));
    CHECK(!Json::parse(std::string(5000, '['), out, err));
}

TEST(Unit, ProfileSerializationAndIntegrity) {
    const auto p = makeDefaultPiano();
    std::string err;
    CHECK(p.validate(err));
    const auto text = p.serialize();
    InstrumentProfile q;
    CHECK(InstrumentProfile::deserialize(text, q, err));
    CHECK(q.notes.size() == p.notes.size());
    CHECK_NEAR(q.notes[10].f0, p.notes[10].f0, 1e-3);
    auto corrupt = text;
    corrupt[corrupt.size() / 2] ^= 1;
    CHECK(!InstrumentProfile::deserialize(corrupt, q, err));
    CHECK(!InstrumentProfile::deserialize("garbage", q, err));
    auto invalid = p;
    invalid.notes[0].f0 = -1;
    CHECK(!invalid.validate(err));
}

TEST(Unit, AllBuiltInInstrumentsAreValid) {
    std::string err;
    for (const auto& p : {makeDefaultPiano(), makeElectricPiano(), makeDrawbarOrgan(), makeNylonGuitar()})
        CHECK(p.validate(err));
}

TEST(Unit, ProfileInterpolationCoversKeyboard) {
    const auto p = makeDefaultPiano();
    NoteModel m;
    for (int key = 0; key < 128; ++key)
        for (const float v : {0.01f, 0.5f, 1.0f}) {
            p.build(key, v, 0, m);
            CHECK(m.partialCount > 0);
            CHECK(std::isfinite(m.f0) && m.f0 > 0);
        }
    p.build(69, 0.6f, 0, m);
    CHECK_NEAR(1200 * std::log2(m.f0 / 440.0), 0, 8);
}

TEST(Unit, NoteNamesAndFileNames) {
    CHECK(parseNoteName("C4") == 60);
    CHECK(parseNoteName("A0") == 21);
    CHECK(parseNoteName("F#3") == 54);
    CHECK(parseNoteName("Bb2") == 46);
    CHECK(parseNoteName("C-1") == 0);
    CHECK(parseNoteName("H2") == -1);
    CHECK(parseNoteName("close") == -1);
    const auto s = mappingFromFileName("Piano_C#4_v100_rr2.wav");
    CHECK(s.midi == 61); CHECK(s.loVel == 100); CHECK(s.roundRobin == 1); CHECK(!s.release);
    CHECK(mappingFromFileName("rel_A3.wav").release);
    std::vector<SampleRef> v{mappingFromFileName("C4_v1.wav"), mappingFromFileName("C4_v2.wav")};
    assignLayerRanges(v);
    CHECK(v[0].hiVel < v[1].hiVel); CHECK(v[1].hiVel == 127);
}

TEST(Unit, SfzAndCsvMapping) {
    const auto dir = tempDir("sfz");
    {
        std::ofstream f(dir + "/a.sfz");
        f << "// c\n<control> default_path=My Samples\\\n<global> lovel=1\n<group> hivel=64 seq_position=2\n"
             "<region> sample=Grand C4.wav key=c4\n<region> sample=x.wav lokey=62 pitch_keycenter=D4 lovel=65 hivel=127 trigger=release\n";
    }
    std::vector<SampleRef> v; std::vector<std::string> w; std::string err;
    CHECK(parseSfz(dir + "/a.sfz", v, w, err));
    CHECK(v.size() == 2);
    if (v.size() == 2) {
        CHECK(v[0].midi == 60); CHECK(v[0].hiVel == 64); CHECK(v[0].roundRobin == 1);
        CHECK(v[0].path.find("My Samples") != std::string::npos);
        CHECK(v[1].midi == 62); CHECK(v[1].release); CHECK(v[1].loVel == 65);
    }
    CHECK(saveMappingCsv(dir + "/m.csv", v, err));
    std::vector<SampleRef> back;
    CHECK(loadMappingCsv(dir + "/m.csv", back, err));
    CHECK(back.size() == v.size() && back[1].path == v[1].path && back[1].release);
}

TEST(Unit, PresetLibraryOperations) {
    PresetLibrary lib;
    lib.setDirectory(tempDir("presets"));
    const int builtIn = int(lib.all().size());
    CHECK(builtIn == 4);
    std::string err;
    CHECK(!lib.remove(0, err));
    CHECK(lib.duplicate(0, err));
    CHECK(int(lib.all().size()) == builtIn + 1);
    CHECK(lib.rename(builtIn, "My Grand", err));
    CHECK(lib.search("my gr", "", false).size() == 1);
    CHECK(lib.toggleFavorite(builtIn, err));
    CHECK(lib.search("", "", true).size() == 1);
    CHECK(lib.search("", "Organ", false).size() == 1);
    InstrumentProfile p;
    CHECK(lib.load(builtIn, p, err));
    CHECK(p.name == "My Grand");
    CHECK(lib.remove(builtIn, err));
    CHECK(int(lib.all().size()) == builtIn);
}

TEST(Unit, WavRoundTripAndBadInput) {
    const auto dir = tempDir("wav");
    AudioData a; a.sampleRate = 48000; a.channels = {{0.0f, 0.5f, -0.25f}, {1.0f, -1.0f, 0.125f}};
    AudioData b; std::string err;
    CHECK(writeWav(dir + "/a.wav", a, err));
    CHECK(loadWavOrAiff(dir + "/a.wav", b, err));
    CHECK(b.channels == a.channels && b.sampleRate == 48000);
    { std::ofstream f(dir + "/bad.wav", std::ios::binary); f << "RIFF" << std::string(100, 'x'); }
    CHECK(!loadWavOrAiff(dir + "/bad.wav", b, err));
    CHECK(!loadWavOrAiff(dir + "/missing.wav", b, err));
}

TEST(Unit, ParametersClampAndRejectNan) {
    Parameters p;
    p.set(Param::Brightness, 5.0f);
    CHECK_NEAR(p.get(Param::Brightness), 1.0, 0);
    p.set(Param::Brightness, std::nanf(""));
    CHECK_NEAR(p.get(Param::Brightness), 1.0, 0);
}

TEST(Unit, SpscQueue) {
    SpscQueue<int, 4> q;
    for (int i = 0; i < 4; ++i) CHECK(q.push(i));
    CHECK(!q.push(9));
    int v = -1;
    for (int i = 0; i < 4; ++i) { CHECK(q.pop(v)); CHECK(v == i); }
    CHECK(!q.pop(v));
}

TEST(Unit, RejectsFloatWavWithIntegerWidth) {
    const std::string path = tempDir("badfloat") + "/bad.wav";
    AudioData d;
    d.sampleRate = 48000;
    d.channels.assign(1, std::vector<float>(64, 0.25f));
    std::string err;
    CHECK(writeWav(path, d, err));
    {
        std::fstream f(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(34); // bits per sample: claim 16-bit while the format stays IEEE float
        f.put(16);
    }
    AudioData out;
    CHECK(!loadWavOrAiff(path, out, err));
}

TEST(Unit, RejectsOutOfRangeMechanicalNoise) {
    std::string err;
    auto p = makeDefaultPiano();
    p.mechanical.keyOffHz = -1.0f;
    CHECK(!p.validate(err));
    p = makeDefaultPiano();
    p.mechanical.pedalT60 = std::numeric_limits<float>::infinity();
    CHECK(!p.validate(err));
}
