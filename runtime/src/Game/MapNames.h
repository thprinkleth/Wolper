#pragma once

#include <algorithm>
#include <array>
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

    // The package of a queue's map by the number the server gives it (MAP_GAME_ID), or empty for one it isn't known of.
    inline std::string_view Package(int mapGameId) {
        struct Map {
            std::string_view package;
            std::array<int, 4> ids;
        };
        // From the server's own list of maps, MAP_FILENAME.
        static constexpr Map maps[] = {
            {"bmo_p_v01", {1680}},
            {"ft_p_v01", {1610}},
            {"koth_pirate_v2_p", {1774}},
            {"koth_snowfalljunction_p", {1776}},
            {"ktm_kothv2_p", {1778}},
            {"ktm_tdv2_p", {1722}},
            {"mav2_koth_keep_archive", {1773}},
            {"on_foremansrise_p", {1714, 1715}},
            {"on_maraudersport_p", {1750, 1751}},
            {"on_mav2_magistratesarchives_p", {1724, 1725}},
            {"on_primalcourt_p", {1689, 1692}},
            {"on_snowfalljunction_p", {1873}},
            {"s_celestialfortress_p", {1820, 1839, 1849}},
            {"sg_ascensionpeak_p", {1739, 1740, 1741, 1874}},
            {"sg_bazaar_p", {1727, 1766, 1767, 1871}},
            {"sg_brightmarsh_p", {1697, 1698, 1699}},
            {"sg_fishmarket_p", {1643, 1653, 1661}},
            {"sg_frogisle_v2_p", {1585, 1592, 1645}},
            {"sg_icemines_p", {1575, 1666, 1671}},
            {"sg_jaguarfalls_rework_p", {1618, 1622, 1638, 1790}},
            {"sg_serpentbeach_p", {1588, 1624, 1640}},
            {"sg_serpentbeach_rw_p", {1841}},
            {"sg_shattereddesert_p", {1759, 1760, 1761}},
            {"sg_splitstonequarry_p", {1708, 1709, 1710}},
            {"sg_stonekeep_p", {1629, 1897, 1907}},
            {"sg_stonekeep_v2_day_p", {1811}},
            {"sg_stonekeep_v2_p", {1786, 1813, 1816}},
            {"sg_tbogdistrict_p", {1664}},
            {"sg_tcrossing_p", {1623}},
            {"sg_teastwatch_p", {1686}},
            {"sg_timbermill_p", {1899}},
            {"sg_tmossgarden_p", {1758}},
            {"sg_tsalt_p", {1631}},
            {"sg_tsandbridge_p", {1701}},
            {"sg_tsierra_p", {1729}},
            {"sg_tundercity_p", {1682}},
            {"sg_twaterway_p", {1659}},
            {"sg_wardersgate_p", {1898}},
            {"sg_wardersgatev2_p", {1818, 1823, 1824, 1900}},
            {"sga_sg_frozenguard_p", {1596, 1665, 1670}},
            {"sga_timbermill_new_p", {1606, 1621, 1663}},
            {"td_abyss_p", {1720, 1745}},
            {"td_dragonarena_p", {1752, 1753}},
            {"td_foremansrise_p", {1735}},
            {"td_magistratesarchives_p", {1736}},
            {"td_snowfalljunction_p", {1728, 1746}},
            {"td_throne_p", {1619}},
            {"td_tradedistrict_p", {1847}},
            {"tpm_p_v01", {1867}},
        };

        if (mapGameId <= 0) return {};
        for (const Map& map : maps)
            if (std::find(map.ids.begin(), map.ids.end(), mapGameId) != map.ids.end()) return map.package;
        return {};
    }
} // namespace MapNames
