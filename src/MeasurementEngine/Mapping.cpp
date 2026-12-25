#include "MeasurementEngine/Mapping.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace sfim {
namespace {
fs::path u8p(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) { const auto u = p.u8string(); return {u.begin(), u.end()}; }
std::string lower(std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }
int toInt(const std::string& s, int fallback) {
    if (s.empty() || s.size() > 6) return fallback;
    size_t i = s[0] == '-' ? 1 : 0;
    if (i == s.size()) return fallback;
    for (size_t k = i; k < s.size(); ++k) if (!std::isdigit(static_cast<unsigned char>(s[k]))) return fallback;
    return std::stoi(s);
}
bool isAudio(const fs::path& p) {
    const auto e = lower(str(p.extension()));
    return e == ".ncw" || e == ".wav" || e == ".rf64" || e == ".aif" || e == ".aiff" || e == ".aifc" || e == ".flac" || e == ".ogg";
}
/** Reads an SFZ file, expanding #define and #include (paths are relative to the main file). */
class SfzPreprocessor {
public:
    SfzPreprocessor(fs::path root, std::vector<std::string>& w) : base(std::move(root)), warnings(w) {}
    std::string text;

    bool read(const fs::path& file, int depth, std::string& error) {
        std::ifstream f(file, std::ios::binary);
        if (!f) { error = "cannot open " + str(file); return false; }
        std::string line;
        bool firstLine = true;
        while (std::getline(f, line)) {
            if (firstLine && line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3); // UTF-8 BOM
            firstLine = false;
            consumed += line.size() + 1;
            if (consumed > kLimit) { error = "SFZ too large"; return false; }
            stripComments(line);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::istringstream words(line);
            std::string directive;
            words >> directive;
            if (directive == "#define") {
                std::string name, value;
                words >> name >> value;
                if (name.size() > 1 && name[0] == '$' && defines.size() < 1000) defines[name] = substitute(value);
                continue;
            }
            line = substitute(line);
            const auto at = line.find("#include");
            if (at == std::string::npos) {
                if (text.size() + line.size() > kLimit) { error = "SFZ too large"; return false; }
                text += line + '\n';
                continue;
            }
            text += line.substr(0, at) + '\n';
            const auto open = line.find('"', at), close = open == std::string::npos ? open : line.find('"', open + 1);
            if (close == std::string::npos) { warnings.push_back("malformed #include: " + line); continue; }
            std::string rel = line.substr(open + 1, close - open - 1);
            std::replace(rel.begin(), rel.end(), '\\', '/');
            if (depth >= 16 || ++included > 1000) { error = "SFZ includes nested too deeply"; return false; }
            std::string inner;
            if (!read(base / u8p(rel), depth + 1, inner)) {
                if (inner.find("cannot open") != 0) { error = inner; return false; }
                warnings.push_back("missing #include: " + rel);
            }
        }
        return true;
    }

private:
    static constexpr size_t kLimit = 16u * 1024u * 1024u;

    void stripComments(std::string& line) {
        std::string kept;
        for (size_t i = 0; i < line.size();) {
            if (inBlock) {
                const auto end = line.find("*/", i);
                if (end == std::string::npos) break;
                inBlock = false;
                i = end + 2;
            } else if (line.compare(i, 2, "//") == 0) break;
            // "/*" opens a comment only at the start of a token: sample paths may contain it.
            else if (line.compare(i, 2, "/*") == 0 && (i == 0 || std::isspace(static_cast<unsigned char>(line[i - 1])))) { inBlock = true; i += 2; }
            else kept += line[i++];
        }
        line = std::move(kept);
    }

    std::string substitute(const std::string& in) const {
        if (defines.empty() || in.find('$') == std::string::npos) return in;
        std::string out;
        for (size_t i = 0; i < in.size();) {
            const std::pair<const std::string, std::string>* best = nullptr;
            if (in[i] == '$')
                for (const auto& d : defines)
                    if (in.compare(i, d.first.size(), d.first) == 0 && (!best || d.first.size() > best->first.size())) best = &d;
            if (best) { out += best->second; i += best->first.size(); }
            else out += in[i++];
            if (out.size() > 65536) break; // no single line legitimately expands this far
        }
        return out;
    }

    fs::path base;
    std::vector<std::string>& warnings;
    std::map<std::string, std::string> defines;
    size_t consumed = 0;
    int included = 0;
    bool inBlock = false;
};
} // namespace

int parseNoteName(const std::string& t) {
    if (t.size() < 2 || t.size() > 4) return -1;
    static constexpr int base[7] = {9, 11, 0, 2, 4, 5, 7}; // a..g
    const char letter = static_cast<char>(std::tolower(static_cast<unsigned char>(t[0])));
    if (letter < 'a' || letter > 'g') return -1;
    size_t i = 1;
    int semitone = base[letter - 'a'];
    if (t[i] == '#') { ++semitone; ++i; }
    else if (t[i] == 'b' && t.size() > i + 1) { --semitone; ++i; }
    else if ((t[i] == 's' || t[i] == 'S') && t.size() > i + 1 && std::string("cdfga").find(letter) != std::string::npos) { ++semitone; ++i; } // "Cs3"
    const int octave = toInt(t.substr(i), -100);
    if (octave < -1 || octave > 9) return -1;
    const int midi = (octave + 1) * 12 + semitone;
    return midi >= 0 && midi <= 127 ? midi : -1;
}

SampleRef mappingFromFileName(const std::string& path) {
    SampleRef r;
    r.path = path;
    const std::string stem = str(u8p(path).stem());
    std::vector<std::string> tokens(1);
    for (const char c : stem) {
        if (c == '_' || c == ' ' || c == '.' || c == '(' || c == ')') tokens.emplace_back();
        else tokens.back() += c;
    }
    static const char* const dynamics[] = {"ppp", "pp", "p", "mp", "mf", "f", "ff", "fff"};
    bool nextIsRoundRobin = false;
    const auto digits = [](const std::string& t) { return toInt(t, -1); };
    const auto velocity = [&r](int v) { r.loVel = r.hiVel = v <= 16 ? -v : std::min(v, 127); }; // small = layer index
    const auto consider = [&](const std::string& token) {
        const std::string l = lower(token);
        if (l.empty()) return;
        if (nextIsRoundRobin) {
            nextIsRoundRobin = false;
            if (digits(l) > 0) { r.roundRobin = digits(l) - 1; return; }
        }
        for (const char* prefix : {"velocity", "vel"})
            if (l.rfind(prefix, 0) == 0 && digits(l.substr(std::string(prefix).size())) >= 0) {
                velocity(digits(l.substr(std::string(prefix).size())));
                return;
            }
        if (l == "rel" || l == "release" || l == "keyoff") r.release = true;
        else if (l.rfind("pedal", 0) == 0) r.pedal = true;
        else if (l == "close" || l == "ambient" || l == "room" || l == "player") r.mic = l;
        else if (l == "rr" || l == "round") nextIsRoundRobin = true;
        else if (l.rfind("rr", 0) == 0) r.roundRobin = std::max(0, digits(l.substr(2)) - 1);
        else if (l.rfind("round", 0) == 0 && digits(l.substr(5)) > 0) r.roundRobin = digits(l.substr(5)) - 1;
        else if (l.rfind("vl", 0) == 0 && digits(l.substr(2)) >= 0) r.loVel = r.hiVel = -digits(l.substr(2)); // layer index
        else if (l[0] == 'v' && digits(l.substr(1)) >= 0) velocity(digits(l.substr(1)));
        else if (l.rfind("midi", 0) == 0 && digits(l.substr(4)) >= 0) r.midi = digits(l.substr(4));
        else if (parseNoteName(token) >= 0 && r.midi < 0) { r.midi = parseNoteName(token); r.keyFromName = true; }
        else if (r.keyFromName && l.size() >= 2 && digits(l) >= 16 && digits(l) <= 127 && r.loVel == 1 && r.hiVel == 127)
            velocity(digits(l)); // "C3_100"
        else
            for (int i = 0; i < 8; ++i)
                if (l == dynamics[i]) r.loVel = r.hiVel = -(i + 1); // ranked per key later
    };
    for (const auto& t : tokens) {
        // "A0-v3" style: split on '-' unless it is a negative octave ("C-1").
        if (parseNoteName(t) >= 0) { consider(t); continue; }
        std::stringstream ss(t);
        std::string part;
        while (std::getline(ss, part, '-')) consider(part);
    }
    if (r.midi > 127) r.midi = -1;
    return r;
}

void assignLayerRanges(std::vector<SampleRef>& samples) {
    std::map<int, std::set<int>> layers;
    for (const auto& s : samples)
        if (s.loVel < 0 || (s.loVel == s.hiVel)) layers[s.midi].insert(s.loVel < 0 ? -s.loVel : s.loVel);
    for (auto& s : samples) {
        if (!(s.loVel < 0 || s.loVel == s.hiVel)) continue;
        const bool isIndex = s.loVel < 0;
        const int value = isIndex ? -s.loVel : s.loVel;
        const auto& set = layers[s.midi];
        const int rank = static_cast<int>(std::distance(set.begin(), set.find(value)));
        const int count = static_cast<int>(set.size());
        if (isIndex) { s.loVel = 1 + rank * 127 / count; s.hiVel = std::min(127, (rank + 1) * 127 / count); }
        else { s.loVel = std::max(1, value - 63 / std::max(1, count)); s.hiVel = std::min(127, value + 63 / std::max(1, count)); }
    }
}

bool parseSfz(const std::string& sfzPath, std::vector<SampleRef>& out, std::vector<std::string>& warnings, std::string& error) {
    SfzPreprocessor pre(u8p(sfzPath).parent_path(), warnings);
    if (!pre.read(u8p(sfzPath), 0, error)) return false;
    const std::string& text = pre.text;
    using Opcodes = std::map<std::string, std::string>;
    Opcodes control, global, master, group, region;
    Opcodes* current = &global;
    bool inRegion = false;
    const fs::path base = u8p(sfzPath).parent_path();
    const auto flush = [&] {
        if (!inRegion) return;
        inRegion = false;
        Opcodes all = global;
        for (const auto* m : {&master, &group, &region}) for (const auto& [k, v] : *m) all[k] = v;
        if (!all.count("sample") || all["sample"].empty() || all["sample"][0] == '*') return;
        std::string rel = control["default_path"] + all["sample"];
        std::replace(rel.begin(), rel.end(), '\\', '/');
        SampleRef r = mappingFromFileName(rel);
        r.path = str((base / u8p(rel)).lexically_normal());
        const auto key = [&all](const char* name, int fallback) {
            const auto it = all.find(name);
            if (it == all.end()) return fallback;
            const int n = toInt(it->second, -1000);
            return n != -1000 ? n : (parseNoteName(it->second) >= 0 ? parseNoteName(it->second) : fallback);
        };
        const int single = key("key", -1);
        if (all.count("key") || all.count("pitch_keycenter") || all.count("lokey")) r.keyFromName = false;
        r.midi = key("pitch_keycenter", single >= 0 ? single : key("lokey", r.midi));
        if (r.midi >= 0) // offsets declared under <control> shift every key
            r.midi += toInt(control["note_offset"], 0) + 12 * toInt(control["octave_offset"], 0);
        r.loVel = std::clamp(key("lovel", 1), 1, 127);
        r.hiVel = std::clamp(key("hivel", 127), r.loVel, 127);
        r.roundRobin = std::max(0, key("seq_position", r.roundRobin + 1) - 1);
        if (all["trigger"] == "release" || all["trigger"] == "release_key") r.release = true;
        if (all.count("on_locc64") || all.count("start_locc64")) r.pedal = true;
        if (r.midi < 0 || r.midi > 127) r.midi = -1;
        out.push_back(std::move(r));
    };
    // Tokenise into headers and opcode=value pairs; values may contain spaces.
    size_t i = 0;
    while (i < text.size()) {
        if (std::isspace(static_cast<unsigned char>(text[i]))) { ++i; continue; }
        if (text[i] == '<') {
            const size_t end = text.find('>', i);
            if (end == std::string::npos) break;
            const std::string h = text.substr(i + 1, end - i - 1);
            flush();
            if (h == "region") { region.clear(); current = &region; inRegion = true; }
            else if (h == "group") { group.clear(); current = &group; }
            else if (h == "master") { master.clear(); group.clear(); current = &master; }
            else if (h == "global") { global.clear(); current = &global; }
            else if (h == "control") current = &control;
            else { current = &region; region.clear(); }
            i = end + 1;
            continue;
        }
        const size_t eq = text.find('=', i);
        if (eq == std::string::npos) break;
        const std::string name = text.substr(i, eq - i);
        size_t end = eq + 1;
        while (end < text.size() && text[end] != '\n' && text[end] != '<') {
            if (text[end] == ' ' || text[end] == '\t') {
                size_t j = end;
                while (j < text.size() && (text[j] == ' ' || text[j] == '\t')) ++j;
                size_t k = j;
                while (k < text.size() && (std::isalnum(static_cast<unsigned char>(text[k])) || text[k] == '_')) ++k;
                if (k > j && k < text.size() && text[k] == '=') break;
            }
            ++end;
        }
        std::string value = text.substr(eq + 1, end - eq - 1);
        while (!value.empty() && std::isspace(static_cast<unsigned char>(value.back()))) value.pop_back();
        (*current)[name] = value;
        i = end;
    }
    flush();
    if (out.empty()) { error = "no sample regions in " + sfzPath; return false; }
    return true;
}

bool scanLibrary(const std::string& directory, std::vector<SampleRef>& out, std::vector<std::string>& warnings, std::string& error) {
    out.clear();
    std::error_code ec;
    if (!fs::is_directory(u8p(directory), ec)) { error = "not a folder: " + directory; return false; }
    std::vector<fs::path> audio, sfz;
    bool vendorFiles = false;
    for (fs::recursive_directory_iterator it(u8p(directory), fs::directory_options::skip_permission_denied, ec), end;
         it != end && !ec; it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        if (isAudio(it->path())) audio.push_back(it->path());
        else if (lower(str(it->path().extension())) == ".sfz") sfz.push_back(it->path());
        else {
            const auto ext = lower(str(it->path().extension()));
            vendorFiles = vendorFiles || ext == ".nki" || ext == ".nkx" || ext == ".nkc";
        }
        if (audio.size() > 50000) { warnings.push_back("file limit reached (50000)"); break; }
    }
    std::sort(audio.begin(), audio.end());
    std::sort(sfz.begin(), sfz.end());
    if (!sfz.empty()) {
        // Libraries often ship include fragments beside the main file: use the one mapping the most samples.
        size_t chosen = 0;
        std::vector<std::string> notes;
        for (size_t i = 0; i < std::min<size_t>(sfz.size(), 64); ++i) {
            std::vector<SampleRef> regions;
            std::vector<std::string> w;
            std::string e;
            if (parseSfz(str(sfz[i]), regions, w, e) && regions.size() > out.size()) { out = std::move(regions); notes = std::move(w); chosen = i; }
            else if (out.empty()) error = e;
        }
        if (out.empty()) return false;
        error.clear();
        warnings.insert(warnings.end(), notes.begin(), notes.end());
        if (sfz.size() > 1) warnings.push_back("several SFZ files found; using " + str(sfz[chosen].filename()));
    } else {
        for (const auto& p : audio) out.push_back(mappingFromFileName(str(p)));
        assignLayerRanges(out);
    }
    size_t missing = 0;
    std::string firstMissing;
    for (const auto& s : out)
        if (!fs::is_regular_file(u8p(s.path), ec) && missing++ == 0) firstMissing = s.path;
    if (missing > 0) // most often an SFZ copied without its sample folder
        warnings.insert(warnings.begin(), std::to_string(missing) + " of " + std::to_string(out.size())
                        + " samples listed in the SFZ do not exist on disk, e.g. " + firstMissing);
    if (vendorFiles)
        warnings.push_back("Kontakt instrument/container files (.nki, .nkx, .nkc) are not read: map the loose NCW/WAV samples instead");
    if (out.empty()) {
        error = vendorFiles
            ? "only Kontakt instrument/container files found. Samples packed in .nkx or encrypted libraries cannot be read."
            : "no supported audio files (WAV, AIFF, NCW, FLAC, OGG, SFZ) found. Encrypted vendor formats cannot be read.";
        return false;
    }
    for (const auto& s : out)
        if (s.midi < 0 && !s.pedal) warnings.push_back("no key in name, will be detected from the audio: " + str(u8p(s.path).filename()));
    return true;
}

bool saveMappingCsv(const std::string& path, const std::vector<SampleRef>& v, std::string& error) {
    std::ofstream o(u8p(path), std::ios::binary);
    o << "midi,lovel,hivel,rr,release,pedal,mic,path\n";
    for (const auto& s : v)
        o << s.midi << ',' << s.loVel << ',' << s.hiVel << ',' << s.roundRobin << ',' << s.release << ','
          << s.pedal << ',' << s.mic << ',' << s.path << '\n'; // path is last: may contain commas
    if (!o) { error = "cannot write " + path; return false; }
    return true;
}

bool loadMappingCsv(const std::string& path, std::vector<SampleRef>& out, std::string& error) {
    std::ifstream f(u8p(path), std::ios::binary);
    std::string line;
    if (!std::getline(f, line)) { error = "cannot read " + path; return false; }
    std::vector<SampleRef> v;
    int row = 1;
    while (std::getline(f, line)) {
        ++row;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        std::stringstream ss(line);
        std::string c[7];
        SampleRef s;
        for (auto& x : c) std::getline(ss, x, ',');
        std::getline(ss, s.path);
        s.midi = toInt(c[0], -2); s.loVel = toInt(c[1], 0); s.hiVel = toInt(c[2], 0);
        s.keyFromName = false; // a saved mapping is taken literally
        s.roundRobin = toInt(c[3], 0); s.release = c[4] == "1"; s.pedal = c[5] == "1"; s.mic = c[6];
        if (s.midi < -1 || s.midi > 127 || s.loVel < 1 || s.hiVel > 127 || s.loVel > s.hiVel || s.path.empty()) {
            error = "invalid mapping at line " + std::to_string(row);
            return false;
        }
        v.push_back(s);
    }
    out = std::move(v);
    return true;
}

} // namespace sfim
