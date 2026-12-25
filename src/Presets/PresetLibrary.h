#pragma once
#include "Profiles/InstrumentProfile.h"
#include <set>

namespace sfim {

struct PresetEntry {
    std::string name, category, path;
    bool favorite = false, builtIn = false;
};

/** Instrument list: built-in designed instruments plus *.sfim files in a folder. */
class PresetLibrary {
public:
    void setDirectory(const std::string& utf8Directory);
    const std::string& directory() const { return dir; }
    void refresh();
    int revision() const { return changes; } ///< bumps on every list change
    const std::vector<PresetEntry>& all() const { return entries; }
    /** Case-insensitive name search, optional category and favourites filter. */
    std::vector<int> search(const std::string& text, const std::string& category, bool favoritesOnly) const;
    std::vector<std::string> categories() const;

    bool load(int index, InstrumentProfile&, std::string& error) const;
    bool add(const InstrumentProfile&, std::string& error);
    bool duplicate(int index, std::string& error);
    bool rename(int index, const std::string& newName, std::string& error);
    bool remove(int index, std::string& error);
    bool toggleFavorite(int index, std::string& error);

private:
    std::string uniquePath(const std::string& name) const;
    bool valid(int index, std::string& error) const;
    bool saveFavorites(std::string& error) const;
    int changes = 0;
    std::string dir;
    std::vector<PresetEntry> entries;
    std::set<std::string> favorites;
};

} // namespace sfim
