#pragma once

#include <cctype>
#include <cstddef>
#include <iterator>
#include <string>
#include <string_view>

// The picture the game shows of a map while a match on it loads.
namespace MapPictures {
    inline constexpr const char* Package = "LoadingScreen_SF";

    struct Source {
        std::string_view level;
        const char* texture;
    };

    // The game picks one by the map's ID (TgLobbyHUD's m_MapDetails), which a saved match doesn't keep, so this goes by
    // the level's name: the first entry the name contains wins, a rework before its original.
    inline constexpr Source Sources[] = {
        {"ascensionpeak", "loadingscreen.loading_ascensionpeak"},
        {"bazaar", "loadingscreen.loading_bazaar"},
        {"brightmarsh", "loadingscreen.loading_atrium"},
        {"celestialfortress", "loadingscreen.loading_castle"},
        {"dawnforge", "loadingscreen.loading_dawnforge"},
        {"dragonarena", "loadingscreen.loading_dragonsarena"},
        {"fishmarket", "loadingscreen.loading_spiral"},
        {"frogisle", "loadingscreen.loading_isle"},
        {"frozenguard", "loadingscreen.loading_nrigloo"},
        {"icemines", "loadingscreen.loading_nrmines"},
        {"jaguarfalls", "loadingscreen.loading_temple"},
        {"serpentbeach_rw", "loadingscreen.loading_beachv2"},
        {"serpentbeach", "loadingscreen.loading_beach"},
        {"shattereddesert", "loadingscreen.loading_shattereddesert"},
        {"splitstonequarry", "loadingscreen.loading_quarry"},
        {"stonekeep_v2_day", "loadingscreen.loading_stonekeep_day"},
        {"stonekeep", "loadingscreen.loading_stonekeep_night"},
        {"timbermill", "loadingscreen.loading_oldmill"},
        {"wardersgate", "loadingscreen.loading_wardersgatev1"},
        {"throne", "loadingscreen.loading_throne"},
        {"abyss", "loadingscreen.loading_abyss"},
        {"maraudersport", "loadingscreen.loading_maraudersport"},
        {"primalcourt", "loadingscreen.loading_tropicalarena"},
        {"foremansrise", "loadingscreen.loading_quarry_onslaught"},
        {"archives", "loadingscreen.loading_archives"},
        {"snowfalljunction", "loadingscreen.loading_icearena"},
        {"tradedistrict", "loadingscreen.loading_tradedistrict"},
    };

    inline constexpr int Count = static_cast<int>(std::size(Sources));

    // The entry for a level's name as a saved match keeps it ("sg_jaguarfalls_rework_p") or as players read it ("Jaguar
    // Falls"), or -1 for a map the game shows no picture of.
    inline int Find(const std::string_view level) {
        std::string letters;
        for (const char letter : level) {
            const auto code = static_cast<unsigned char>(letter);
            if (std::isalnum(code) || letter == '_') letters += static_cast<char>(std::tolower(code));
        }
        for (int index = 0; index < Count; ++index)
            if (letters.find(Sources[static_cast<std::size_t>(index)].level) != std::string::npos) return index;
        return -1;
    }
} // namespace MapPictures
