#include "Presets/PresetLibrary.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace sfim {
namespace {
fs::path u8p(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) { const auto u = p.u8string(); return {u.begin(), u.end()}; }
std::string lower(std::string s) { for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c))); return s; }
using Factory = InstrumentProfile (*)();
constexpr Factory kBuiltIns[] = {makeDefaultPiano, makeElectricPiano, makeDrawbarOrgan, makeNylonGuitar};
} // namespace

void PresetLibrary::setDirectory(const std::string& d) {
    dir = d;
    std::error_code ec;
    fs::create_directories(u8p(dir), ec);
    favorites.clear();
    std::ifstream f(u8p(dir) / "favorites.txt");
    std::string line;
    while (std::getline(f, line)) if (!line.empty()) favorites.insert(line);
    refresh();
}

void PresetLibrary::refresh() {
    ++changes;
    entries.clear();
    for (const auto make : kBuiltIns) {
        const auto p = make();
        entries.push_back({p.name, p.category, "", favorites.count(p.name) > 0, true});
    }
    std::error_code ec;
    std::vector<fs::path> files;
    for (fs::directory_iterator it(u8p(dir), ec), end; it != end && !ec; it.increment(ec))
        if (it->path().extension() == ".sfim") files.push_back(it->path());
    std::sort(files.begin(), files.end());
    for (const auto& f : files) {
        InstrumentProfile p;
        std::string error;
        if (InstrumentProfile::loadFile(str(f), p, error))
            entries.push_back({p.name, p.category, str(f), favorites.count(p.name) > 0, false});
    }
}

std::vector<int> PresetLibrary::search(const std::string& text, const std::string& category, bool favOnly) const {
    std::vector<int> r;
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        if (favOnly && !e.favorite) continue;
        if (!category.empty() && e.category != category) continue;
        if (lower(e.name).find(lower(text)) == std::string::npos) continue;
        r.push_back(int(i));
    }
    return r;
}

std::vector<std::string> PresetLibrary::categories() const {
    std::set<std::string> s;
    for (const auto& e : entries) s.insert(e.category);
    return {s.begin(), s.end()};
}

bool PresetLibrary::valid(int i, std::string& error) const {
    if (i >= 0 && i < int(entries.size())) return true;
    error = "no preset selected";
    return false;
}

bool PresetLibrary::load(int i, InstrumentProfile& out, std::string& error) const {
    if (!valid(i, error)) return false;
    if (entries[size_t(i)].builtIn) { out = kBuiltIns[i](); return true; }
    return InstrumentProfile::loadFile(entries[size_t(i)].path, out, error);
}

std::string PresetLibrary::uniquePath(const std::string& name) const {
    std::string safe;
    for (const unsigned char c : name)
        safe += (c >= 0x80 || std::isalnum(c) || c == '-' || c == '_' || c == ' ') ? char(c) : '_';
    if (safe.empty()) safe = "instrument";
    if (safe.size() > 80) safe.resize(80);
    // Do not cut a UTF-8 sequence in half.
    while (!safe.empty() && (static_cast<unsigned char>(safe.back()) & 0xC0) == 0xC0) safe.pop_back();
    fs::path p = u8p(dir) / u8p(safe + ".sfim");
    std::error_code ec;
    for (int i = 2; fs::exists(p, ec); ++i) p = u8p(dir) / u8p(safe + " " + std::to_string(i) + ".sfim");
    return str(p);
}

bool PresetLibrary::add(const InstrumentProfile& p, std::string& error) {
    if (!p.saveFile(uniquePath(p.name), error)) return false;
    refresh();
    return true;
}

bool PresetLibrary::duplicate(int i, std::string& error) {
    InstrumentProfile p;
    if (!load(i, p, error)) return false;
    p.name += " copy";
    return add(p, error);
}

bool PresetLibrary::rename(int i, const std::string& newName, std::string& error) {
    if (!valid(i, error)) return false;
    const auto e = entries[size_t(i)];
    if (e.builtIn) { error = "built-in instruments cannot be renamed (duplicate first)"; return false; }
    if (newName.empty()) { error = "name is empty"; return false; }
    InstrumentProfile p;
    if (!load(i, p, error)) return false;
    p.name = newName;
    const std::string target = uniquePath(newName);
    if (!p.saveFile(target, error)) return false;
    std::error_code ec;
    fs::remove(u8p(e.path), ec);
    if (favorites.erase(e.name)) { favorites.insert(newName); saveFavorites(error); }
    refresh();
    return true;
}

bool PresetLibrary::remove(int i, std::string& error) {
    if (!valid(i, error)) return false;
    if (entries[size_t(i)].builtIn) { error = "built-in instruments cannot be deleted"; return false; }
    std::error_code ec;
    if (!fs::remove(u8p(entries[size_t(i)].path), ec)) { error = "delete failed: " + ec.message(); return false; }
    refresh();
    return true;
}

bool PresetLibrary::toggleFavorite(int i, std::string& error) {
    if (!valid(i, error)) return false;
    const auto n = entries[size_t(i)].name;
    if (!favorites.erase(n)) favorites.insert(n);
    refresh();
    return saveFavorites(error);
}

bool PresetLibrary::saveFavorites(std::string& error) const {
    std::ofstream f(u8p(dir) / "favorites.txt", std::ios::trunc);
    for (const auto& n : favorites) f << n << '\n';
    if (!f) { error = "cannot save favourites"; return false; }
    return true;
}

} // namespace sfim
