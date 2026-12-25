#include <algorithm>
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

namespace {
std::string writeFile(const std::string& path, const std::string& bytes) {
    std::ofstream o(std::filesystem::path(std::u8string(path.begin(), path.end())), std::ios::binary);
    o << bytes;
    return path;
}
std::string le(uint64_t v, int n) { std::string s; for (int i = 0; i < n; ++i) s += char((v >> (8 * i)) & 255); return s; }
std::string be(uint64_t v, int n) { std::string s = le(v, n); std::reverse(s.begin(), s.end()); return s; }
}

TEST(Unit, SfzExpandsDefinesAndIncludes) {
    const std::string dir = tempDir("sfzinc");
    writeFile(dir + "/regions.sfz", "<region> sample=$NAME.wav key=$KEY /* block\n comment */ lovel=$LO\n");
    const std::string main = writeFile(dir + "/main.sfz",
        "\xEF\xBB\xBF#define $NAME piano\n#define $KEY c4\n#define $LO 20\n<control> note_offset=1\n#include \"regions.sfz\"\n#include \"absent.sfz\"\n");
    std::vector<SampleRef> out;
    std::vector<std::string> warnings;
    std::string err;
    CHECK(parseSfz(main, out, warnings, err));
    CHECK(out.size() == 1);
    CHECK(out[0].midi == 61);
    CHECK(out[0].loVel == 20);
    CHECK(out[0].path.find("piano.wav") != std::string::npos);
    CHECK(warnings.size() == 1); // the missing include
}

TEST(Unit, SfzSelfIncludeIsRejected) {
    const std::string dir = tempDir("sfzloop");
    const std::string main = writeFile(dir + "/loop.sfz", "#include \"loop.sfz\"\n");
    std::vector<SampleRef> out;
    std::vector<std::string> warnings;
    std::string err;
    CHECK(!parseSfz(main, out, warnings, err));
}

TEST(Unit, LoadsAifcLittleEndianAndFloat) {
    const std::string dir = tempDir("aifc");
    const std::string rate = std::string("\x40\x0e\xbb\x80", 4) + std::string(6, '\0'); // 48000
    const auto make = [&](const std::string& type, int bits, const std::string& pcm) {
        const std::string comm = be(1, 2) + be(4, 4) + be(uint64_t(bits), 2) + rate + type;
        const std::string body = "AIFCCOMM" + be(comm.size(), 4) + comm + "SSND" + be(pcm.size() + 8, 4) + be(0, 8) + pcm;
        return "FORM" + be(body.size(), 4) + body;
    };
    std::string sowt, fl32;
    for (int i = 0; i < 4; ++i) { sowt += le(16384, 2); fl32 += be(0x3F000000u, 4); }
    for (const auto& file : {writeFile(dir + "/a.aifc", make("sowt", 16, sowt)), writeFile(dir + "/b.aifc", make("fl32", 32, fl32))}) {
        AudioData d;
        std::string err;
        CHECK(loadWavOrAiff(file, d, err));
        CHECK(d.frames() == 4);
        CHECK_NEAR(d.channels[0][0], 0.5, 1e-6);
    }
}

TEST(Unit, LoadsRf64Wave) {
    std::string pcm;
    for (int i = 0; i < 8; ++i) pcm += le(16384, 2);
    const std::string ds64 = le(0, 8) + le(pcm.size(), 8) + le(8, 8) + le(0, 4);
    const std::string fmt = le(1, 2) + le(1, 2) + le(48000, 4) + le(96000, 4) + le(2, 2) + le(16, 2);
    const std::string file = writeFile(tempDir("rf64") + "/a.wav",
        "RF64" + le(0xFFFFFFFFu, 4) + "WAVEds64" + le(ds64.size(), 4) + ds64 + "fmt " + le(fmt.size(), 4) + fmt
        + "data" + le(0xFFFFFFFFu, 4) + pcm);
    AudioData d;
    std::string err;
    CHECK(loadWavOrAiff(file, d, err));
    CHECK(d.frames() == 8);
    CHECK_NEAR(d.channels[0][7], 0.5, 1e-6);
}

namespace {
// Minimal NCW writer: one sub-block per channel per 512 frames. width > 0 stores deltas, width < 0 raw values.
std::string makeNcw(const std::vector<std::vector<int32_t>>& stored, int bits, size_t frames, int width, int flags) {
    const size_t blocks = (frames + 511) / 512, n = size_t(std::abs(width));
    std::string table, data;
    for (size_t b = 0; b < blocks; ++b) {
        table += le(data.size(), 4);
        for (const auto& ch : stored) {
            const auto at = [&](size_t i) { const size_t k = b * 512 + i; return k < ch.size() ? uint32_t(ch[k]) : 0u; };
            data += std::string("\x16\x0C\x9A\x3E", 4) + le(at(0), 4) + le(uint16_t(width), 2) + le(uint64_t(flags), 2) + le(0, 4);
            uint64_t acc = 0;
            int have = 0;
            for (size_t i = 0; i < 512; ++i) {
                const uint32_t v = width < 0 ? at(i) : (i < 511 ? at(i + 1) - at(i) : 0u);
                acc |= (uint64_t(v) & ((uint64_t(1) << n) - 1)) << have;
                have += int(n);
                while (have >= 8) { data += char(acc & 255); acc >>= 8; have -= 8; }
            }
        }
    }
    table += le(data.size(), 4);
    return std::string("\x01\xA8\x9E\xD6\x31\x01\x00\x00", 8) + le(stored.size(), 2) + le(uint64_t(bits), 2) + le(48000, 4)
        + le(frames, 4) + le(120, 4) + le(120 + table.size(), 4) + le(data.size(), 4) + std::string(88, '\0') + table + data;
}
}

TEST(Unit, LoadsNcwDeltaRawAndMidSide) {
    const std::string dir = tempDir("ncw");
    const size_t frames = 700;
    std::vector<int32_t> a(frames), b(frames);
    for (size_t i = 0; i < frames; ++i) { a[i] = int32_t(i % 97) * 50 - 2000; b[i] = int32_t(i % 31) - 15; }
    for (const int width : {16, -16}) {
        for (const int midSide : {0, 1}) {
            AudioData d;
            std::string err;
            CHECK(loadWavOrAiff(writeFile(dir + "/a.ncw", makeNcw({a, b}, 16, frames, width, midSide)), d, err));
            CHECK(d.frames() == frames && d.channels.size() == 2);
            for (const size_t i : {size_t(0), size_t(511), size_t(512), frames - 1}) {
                const int32_t l = midSide ? a[i] + b[i] : a[i], r = midSide ? a[i] - b[i] : b[i];
                CHECK_NEAR(d.channels[0][i], float(l) / 32768.0f, 1e-7);
                CHECK_NEAR(d.channels[1][i], float(r) / 32768.0f, 1e-7);
            }
        }
    }
    std::vector<int32_t> quarter(frames, 0x3E800000), eighth(frames, 0x3E000000); // 0.25f and 0.125f bit patterns
    AudioData d;
    std::string err;
    CHECK(loadWavOrAiff(writeFile(dir + "/f.ncw", makeNcw({quarter, eighth}, 32, frames, -32, 3)), d, err));
    CHECK_NEAR(d.channels[0][600], 0.375, 1e-7);
    CHECK_NEAR(d.channels[1][600], 0.125, 1e-7);
}

TEST(Unit, RejectsDamagedNcw) {
    const std::string dir = tempDir("ncwbad");
    const std::vector<int32_t> a(1000, 100);
    const std::string good = makeNcw({a}, 16, a.size(), 8, 0);
    AudioData d;
    std::string err;
    CHECK(loadWavOrAiff(writeFile(dir + "/good.ncw", good), d, err));
    std::string huge = good;
    huge.replace(16, 4, le(0x7FFFFFFFu, 4)); // absurd frame count
    std::string badBlock = good;
    badBlock[120 + 3 * 4] = 'X'; // first sub-block magic (two blocks: three table entries)
    std::string badTable = good;
    badTable.replace(124, 4, le(0xFFFFFFF0u, 4));
    for (const auto& bytes : {good.substr(0, 200), good.substr(0, good.size() - 1), huge, badBlock, badTable})
        CHECK(!loadWavOrAiff(writeFile(dir + "/bad.ncw", bytes), d, err));
}

TEST(Unit, MapsKontaktStyleNames) {
    auto r = mappingFromFileName("Piano_Cs3_vel100_rr2.ncw");
    CHECK(r.midi == 49 && r.loVel == 100 && r.roundRobin == 1 && r.keyFromName);
    r = mappingFromFileName("Grand C4 ff RR 3.ncw");
    CHECK(r.midi == 60 && r.loVel < 0 && r.roundRobin == 2);
    r = mappingFromFileName("Str-F#2-velocity64-round1.wav");
    CHECK(r.midi == 42 && r.loVel == 64 && r.roundRobin == 0);
    r = mappingFromFileName("Keys_A3_112.wav");
    CHECK(r.midi == 57 && r.loVel == 112);
    r = mappingFromFileName("Keys_A3_02.wav");
    CHECK(r.midi == 57 && r.loVel == 1 && r.hiVel == 127);

    std::vector<SampleRef> layers = {mappingFromFileName("x_C4_p.ncw"), mappingFromFileName("x_C4_ff.ncw"), mappingFromFileName("x_C4_mf.ncw")};
    assignLayerRanges(layers);
    CHECK(layers[0].hiVel < layers[2].loVel + 1 && layers[2].hiVel < layers[1].loVel + 1);
    CHECK(layers[0].loVel == 1 && layers[1].hiVel == 127);
}

TEST(Unit, ExplainsContainerOnlyLibraries) {
    const std::string dir = tempDir("nkionly");
    writeFile(dir + "/Instrument.nki", "x");
    std::vector<SampleRef> out;
    std::vector<std::string> warnings;
    std::string err;
    CHECK(!scanLibrary(dir, out, warnings, err));
    CHECK(err.find(".nkx") != std::string::npos);
}

TEST(Unit, ReportsSfzSamplesThatAreMissing) {
    const std::string dir = tempDir("sfzmissing");
    writeFile(dir + "/a.sfz", "<region> sample=samples/c4.wav key=60\n");
    std::vector<SampleRef> out;
    std::vector<std::string> warnings;
    std::string err;
    CHECK(scanLibrary(dir, out, warnings, err));
    CHECK(!warnings.empty() && warnings.front().find("do not exist") != std::string::npos);
}
