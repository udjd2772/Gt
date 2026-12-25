#include "Profiles/InstrumentProfile.h"
#include "Core/Common.h"
#include <filesystem>
#include <fstream>
#include <sstream>

namespace sfim {

uint32_t crc32(const std::string& data) {
    uint32_t c = 0xffffffffu;
    for (const unsigned char byte : data) {
        c ^= byte;
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

bool InstrumentProfile::validate(std::string& error) const {
    const auto bad = [&](const std::string& m) { error = m; return false; };
    const auto in = [](float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; };
    if (formatVersion != kProfileFormatVersion) return bad("unsupported profile format version");
    if (notes.empty()) return bad("profile has no notes");
    if (notes.size() > 20000 || body.size() > 64) return bad("profile is too large");
    if (!in(space.reverbT60, 0.05f, 20) || !in(space.reverbDamping, 0, 1) || !in(space.reverbMix, 0, 1) || !in(space.width, 0, 2))
        return bad("space model out of range");
    const auto noiseOk = [&](float amp, float hz, float t60) { return in(amp, 0, 4) && in(hz, 1, 48000) && in(t60, 0.001f, 10); };
    const auto& mech = mechanical;
    if (!noiseOk(mech.keyOffAmp, mech.keyOffHz, mech.keyOffT60) || !noiseOk(mech.pedalAmp, mech.pedalHz, mech.pedalT60)
        || !noiseOk(mech.thumpAmp, mech.thumpHz, mech.thumpT60))
        return bad("mechanical noise data out of range");
    for (const auto& m : body)
        if (!in(m.hz, 10, 20000) || !in(m.q, 0.3f, 500) || !in(m.gain, 0, 4)) return bad("body mode out of range");
    for (const auto& n : notes) {
        const std::string at = " (note " + std::to_string(n.midi) + ")";
        if (n.midi < 0 || n.midi > 127 || !in(n.velocity, 0, 1)) return bad("key or velocity out of range" + at);
        if (!in(n.f0, 5, 16000) || !in(n.inharmonicity, 0, 0.05f)) return bad("pitch data out of range" + at);
        if (n.strings < 1 || n.strings > 3 || !in(n.detuneCents, 0, 50)) return bad("string data out of range" + at);
        if (n.partialCount < 1 || n.partialCount > kMaxPartials) return bad("partial count out of range" + at);
        if (!in(n.attackMs, 0, 5000) || !in(n.releaseT60, 0.005f, 30) || !in(n.noiseT60, 0.001f, 10)) return bad("envelope out of range" + at);
        for (int i = 0; i < n.partialCount; ++i) {
            const auto& p = n.partials[static_cast<size_t>(i)];
            if (!in(p.amp, 0, 4) || !in(p.cents, -200, 200) || !in(p.t60Fast, 0.005f, 120)
                || !in(p.t60Slow, 0.005f, 120) || !in(p.slowMix, 0, 1) || !in(p.phase, -7, 7))
                return bad("partial out of range" + at);
        }
        for (const float a : n.noiseAmp) if (!in(a, 0, 2)) return bad("noise data out of range" + at);
    }
    error.clear();
    return true;
}

void InstrumentProfile::sortNotes() {
    std::stable_sort(notes.begin(), notes.end(), [](const NoteModel& a, const NoteModel& b) {
        if (a.midi != b.midi) return a.midi < b.midi;
        if (a.velocity != b.velocity) return a.velocity < b.velocity;
        return a.roundRobin < b.roundRobin;
    });
}

namespace {
float logMix(float a, float b, float t) {
    return std::exp(std::log(std::max(a, 1.0e-9f)) * (1 - t) + std::log(std::max(b, 1.0e-9f)) * t);
}
float mix(float a, float b, float t) { return a + (b - a) * t; }

void blend(const NoteModel& a, const NoteModel& b, float t, NoteModel& o) {
    const NoteModel& near = t < 0.5f ? a : b;
    o.strings = near.strings;
    o.f0 = logMix(a.f0, b.f0, t);
    o.inharmonicity = logMix(a.inharmonicity, b.inharmonicity, t);
    o.detuneCents = mix(a.detuneCents, b.detuneCents, t);
    o.attackMs = mix(a.attackMs, b.attackMs, t);
    o.releaseT60 = logMix(a.releaseT60, b.releaseT60, t);
    o.noiseT60 = logMix(a.noiseT60, b.noiseT60, t);
    o.confidence = mix(a.confidence, b.confidence, t);
    for (size_t i = 0; i < kNoiseBands; ++i) o.noiseAmp[i] = mix(a.noiseAmp[i], b.noiseAmp[i], t);
    o.partialCount = std::max(a.partialCount, b.partialCount);
    for (int i = 0; i < o.partialCount; ++i) {
        const auto k = static_cast<size_t>(i);
        const PartialModel& pa = i < a.partialCount ? a.partials[k] : b.partials[k];
        const PartialModel& pb = i < b.partialCount ? b.partials[k] : a.partials[k];
        const float aa = i < a.partialCount ? pa.amp : 0.0f, ab = i < b.partialCount ? pb.amp : 0.0f;
        auto& p = o.partials[k];
        p.amp = mix(aa, ab, t);
        p.cents = mix(pa.cents, pb.cents, t);
        p.t60Fast = logMix(pa.t60Fast, pb.t60Fast, t);
        p.t60Slow = logMix(pa.t60Slow, pb.t60Slow, t);
        p.slowMix = mix(pa.slowMix, pb.slowMix, t);
        p.phase = (t < 0.5f ? pa : pb).phase;
    }
}
} // namespace

void InstrumentProfile::build(int midi, float velocity, unsigned rr, NoteModel& out) const {
    if (notes.empty()) { out.partialCount = 0; return; }
    const auto lower = [this](int m) {
        return std::lower_bound(notes.begin(), notes.end(), m,
                                [](const NoteModel& n, int key) { return n.midi < key; }) - notes.begin();
    };
    const auto size = static_cast<std::ptrdiff_t>(notes.size());
    std::ptrdiff_t hi = lower(midi);
    if (hi == size) hi = lower(notes.back().midi);
    int hiKey = notes[static_cast<size_t>(hi)].midi, loKey = hiKey;
    if (hiKey > midi && hi > 0) loKey = notes[static_cast<size_t>(hi - 1)].midi;

    // Velocity interpolation inside one measured key.
    NoteModel tmp[2];
    const auto atKey = [&](int key, NoteModel& result) {
        const std::ptrdiff_t first = lower(key);
        const NoteModel* below = nullptr;
        const NoteModel* above = nullptr;
        for (auto i = first; i < size && notes[static_cast<size_t>(i)].midi == key; ++i) {
            const auto& n = notes[static_cast<size_t>(i)];
            if (n.velocity <= velocity) { if (!below || n.velocity > below->velocity) below = &n; }
            else if (!above || n.velocity < above->velocity) above = &n;
        }
        const auto pick = [&](const NoteModel* layer) {
            unsigned count = 0;
            for (auto i = first; i < size && notes[static_cast<size_t>(i)].midi == key; ++i)
                count += notes[static_cast<size_t>(i)].velocity == layer->velocity ? 1u : 0u;
            unsigned want = count ? rr % count : 0u;
            for (auto i = first; i < size && notes[static_cast<size_t>(i)].midi == key; ++i)
                if (notes[static_cast<size_t>(i)].velocity == layer->velocity && want-- == 0u)
                    return &notes[static_cast<size_t>(i)];
            return layer;
        };
        if (below && above) {
            const NoteModel *a = pick(below), *b = pick(above);
            const float t = (velocity - a->velocity) / std::max(1.0e-4f, b->velocity - a->velocity);
            blend(*a, *b, t, result);
            result.velocity = velocity;
        } else {
            result = *pick(below ? below : above);
        }
        result.midi = key;
    };

    atKey(hiKey, tmp[1]);
    if (loKey == hiKey) out = tmp[1];
    else {
        atKey(loKey, tmp[0]);
        const float t = static_cast<float>(midi - loKey) / static_cast<float>(hiKey - loKey);
        blend(tmp[0], tmp[1], t, out);
        out.velocity = mix(tmp[0].velocity, tmp[1].velocity, t);
    }
    // Transpose from the interpolated key to the requested key.
    const float keyOfModel = (loKey == hiKey) ? static_cast<float>(hiKey) : static_cast<float>(midi);
    out.f0 *= std::pow(2.0f, (static_cast<float>(midi) - keyOfModel) / 12.0f);
    out.midi = midi;
}

std::string InstrumentProfile::serialize() const {
    Json j = Json::object();
    j.set("name", name).set("category", category).set("library", library).set("engineVersion", engineVersion)
     .set("formatVersion", formatVersion).set("hammered", hammered).set("sustaining", sustaining)
     .set("lowestUndamped", lowestUndamped).set("quality", double(qualityScore));
    const auto vec = [](std::initializer_list<float> v) { Json a = Json::array(); for (float x : v) a.push(double(x)); return a; };
    const auto& m = mechanical;
    j.set("mechanical", vec({m.keyOffAmp, m.keyOffHz, m.keyOffT60, m.pedalAmp, m.pedalHz, m.pedalT60, m.thumpAmp, m.thumpHz, m.thumpT60}));
    j.set("space", vec({space.reverbT60, space.reverbDamping, space.reverbMix, space.width}));
    Json modes = Json::array();
    for (const auto& b : body) modes.push(vec({b.hz, b.q, b.gain}));
    j.set("body", modes);
    Json list = Json::array();
    for (const auto& n : notes) {
        Json o = Json::object();
        o.set("key", n.midi).set("vel", double(n.velocity)).set("rr", n.roundRobin)
         .set("tone", vec({n.f0, n.inharmonicity, float(n.strings), n.detuneCents, n.attackMs, n.releaseT60, n.noiseT60, n.confidence}));
        Json noise = Json::array();
        for (float a : n.noiseAmp) noise.push(double(a));
        o.set("noise", noise);
        Json ps = Json::array();
        for (int i = 0; i < n.partialCount; ++i) {
            const auto& p = n.partials[static_cast<size_t>(i)];
            ps.push(vec({p.amp, p.cents, p.t60Fast, p.t60Slow, p.slowMix, p.phase}));
        }
        o.set("partials", ps);
        list.push(o);
    }
    j.set("notes", list);
    const std::string payload = j.dump();
    return "SFIMPROFILE " + std::to_string(crc32(payload)) + "\n" + payload;
}

bool InstrumentProfile::deserialize(const std::string& text, InstrumentProfile& out, std::string& error) {
    const auto nl = text.find('\n');
    if (text.rfind("SFIMPROFILE ", 0) != 0 || nl == std::string::npos) { error = "not an instrument profile"; return false; }
    const std::string payload = text.substr(nl + 1);
    if (text.substr(12, nl - 12) != std::to_string(crc32(payload))) { error = "integrity check failed (file is corrupt or edited)"; return false; }
    Json j;
    if (!Json::parse(payload, j, error)) return false;
    const auto at = [](const Json& a, size_t i) {
        return i < a.elements().size() ? static_cast<float>(a.elements()[i].num()) : 0.0f;
    };
    InstrumentProfile p;
    p.name = j["name"].str("Untitled"); p.category = j["category"].str(); p.library = j["library"].str();
    p.engineVersion = j["engineVersion"].str(); p.formatVersion = static_cast<int>(j["formatVersion"].num());
    p.hammered = j["hammered"].flag(true); p.sustaining = j["sustaining"].flag(false);
    p.lowestUndamped = static_cast<int>(std::clamp(j["lowestUndamped"].num(90), 0.0, 128.0));
    p.qualityScore = static_cast<float>(j["quality"].num(1));
    const Json& m = j["mechanical"];
    p.mechanical = {at(m,0), at(m,1), at(m,2), at(m,3), at(m,4), at(m,5), at(m,6), at(m,7), at(m,8)};
    const Json& s = j["space"];
    p.space = {at(s,0), at(s,1), at(s,2), at(s,3)};
    for (const auto& b : j["body"].elements()) p.body.push_back({at(b,0), at(b,1), at(b,2)});
    for (const auto& o : j["notes"].elements()) {
        NoteModel n;
        n.midi = static_cast<int>(std::clamp(o["key"].num(-1), -1.0, 128.0));
        n.velocity = static_cast<float>(o["vel"].num());
        n.roundRobin = static_cast<int>(std::clamp(o["rr"].num(), 0.0, 64.0));
        const Json& t = o["tone"];
        n.f0 = at(t,0); n.inharmonicity = at(t,1); n.strings = static_cast<int>(std::clamp(at(t,2), 0.0f, 8.0f));
        n.detuneCents = at(t,3); n.attackMs = at(t,4); n.releaseT60 = at(t,5); n.noiseT60 = at(t,6); n.confidence = at(t,7);
        for (size_t i = 0; i < kNoiseBands; ++i) n.noiseAmp[i] = at(o["noise"], i);
        const auto& ps = o["partials"].elements();
        if (ps.size() > static_cast<size_t>(kMaxPartials)) { error = "too many partials"; return false; }
        n.partialCount = static_cast<int>(ps.size());
        for (size_t i = 0; i < ps.size(); ++i)
            n.partials[i] = {at(ps[i],0), at(ps[i],1), at(ps[i],2), at(ps[i],3), at(ps[i],4), at(ps[i],5)};
        p.notes.push_back(n);
    }
    p.sortNotes();
    if (!p.validate(error)) return false;
    out = std::move(p);
    return true;
}

static std::filesystem::path u8(const std::string& s) {
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
}

bool InstrumentProfile::saveFile(const std::string& path, std::string& error) const {
    if (!validate(error)) return false;
    const auto target = u8(path);
    auto temp = target; temp += ".tmp";
    {
        std::ofstream f(temp, std::ios::binary);
        const std::string s = serialize();
        f.write(s.data(), static_cast<std::streamsize>(s.size()));
        if (!f) { error = "cannot write " + path; return false; }
    }
    std::error_code ec;
    std::filesystem::rename(temp, target, ec);
    if (ec) { error = "cannot replace " + path + ": " + ec.message(); return false; }
    return true;
}

bool InstrumentProfile::loadFile(const std::string& path, InstrumentProfile& out, std::string& error) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(u8(path), ec);
    if (ec || size > 256u * 1024u * 1024u) { error = "missing or oversized file: " + path; return false; }
    std::ifstream f(u8(path), std::ios::binary);
    std::ostringstream ss; ss << f.rdbuf();
    if (!f) { error = "cannot read " + path; return false; }
    return deserialize(ss.str(), out, error);
}

} // namespace sfim
