#pragma once

#include <cstdint>
#include <string>

namespace LoadoutCatalogue {
    enum class Kind : std::uint8_t {
        Item,
        Talent,
        Card,
        Passive,
    };

    enum class ItemCategory : std::uint8_t {
        None,
        Defense,
        Utility,
        Healing,
        Offense,
    };

    inline constexpr int ItemLevels = 3;
    inline constexpr int CardLevels = 5;

    // One row of LoadoutCatalogueData.inc, which
    // tools/LoadoutCatalogue/update_loadout_catalogue.py generates from the
    // Paladins Wiki and the game's item database.
    struct Entry {
        int id;
        Kind kind;
        ItemCategory category;
        const char* name;
        const char* champion;                 // talents, cards and passives only
        const char* artPackage;               // CookedPCConsole package without .upk
        const char* artTexture;               // Texture2D in artPackage
        const char* descriptions[ItemLevels]; // one per item level; talents and cards repeat theirs
    };

    // Returns nullptr for devices the catalogue does not know.
    const Entry* Find(int deviceId);

    // The description at an item level (1-3) or card level (1-5); talents
    // ignore the level. Card values for an unknown level (0) list every level.
    std::string Description(const Entry& entry, int level);
} // namespace LoadoutCatalogue
