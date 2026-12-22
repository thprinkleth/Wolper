#pragma once

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <utility>

namespace MapNames {
    // The name players know a map by, from its package name
    // ("sg_jaguarfalls_rework_p" is "Jaguar Falls").
    inline std::string Display(std::string internal) {
        if (internal.empty()) return "Map unknown";
        std::transform(internal.begin(), internal.end(), internal.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const auto strip = [&](std::string_view prefix) {
            if (internal.starts_with(prefix)) internal.erase(0, prefix.size());
        };

        for (const std::string_view prefix : {"sga_", "sg_", "s_", "on_", "td_"})
            strip(prefix);
        // Versions stack, as in "stonekeep_v2_day_p".
        for (bool stripped = true; stripped;) {
            stripped = false;
            for (const std::string_view suffix : {"_p", "_rework", "_rw", "_new", "_day", "_v2"}) {
                if (!internal.ends_with(suffix)) continue;
                internal.resize(internal.size() - suffix.size());
                stripped = true;
            }
        }

        static constexpr std::pair<std::string_view, std::string_view> names[] = {
            {"ascensionpeak", "Ascension Peak"},
            {"brightmarsh", "Bright Marsh"},
            {"celestialfortress", "Celestial Fortress"},
            {"dragonarena", "Dragon Arena"},
            {"fishmarket", "Fish Market"},
            {"frogisle", "Frog Isle"},
            {"frozenguard", "Frozen Guard"},
            {"icemines", "Ice Mines"},
            {"jaguarfalls", "Jaguar Falls"},
            {"maraudersport", "Marauder's Port"},
            {"primalcourt", "Primal Court"},
            {"serpentbeach", "Serpent Beach"},
            {"shattereddesert", "Shattered Desert"},
            {"snowfalljunction", "Snowfall Junction"},
            {"splitstonequarry", "Splitstone Quarry"},
            {"stonekeep", "Stone Keep"},
            {"teastwatch", "Eastwatch"},
            {"timbermill", "Timber Mill"},
            {"tmossgarden", "Moss Garden"},
            {"tradedistrict", "Trade District"},
            {"tsierra", "Sierra"},
            {"twaterway", "Waterway"},
            {"wardersgate", "Warder's Gate"},
            {"wardersgatev2", "Warder's Gate"},
        };

        for (const auto& [key, name] : names)
            if (internal == key) return std::string(name);
        std::string result;
        bool wordStart = true;
        for (const char c : internal) {
            if (c == '_') {
                result += ' ';
                wordStart = true;
                continue;
            }
            result += wordStart ? static_cast<char>(std::toupper(static_cast<unsigned char>(c))) : c;
            wordStart = false;
        }
        return result.empty() ? "Map unknown" : result;
    }
} // namespace MapNames
