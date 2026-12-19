#include "src/Game/LoadoutCatalogue.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iterator>
#include <string_view>

namespace LoadoutCatalogue {
    namespace {
        // Octavia's selectable passives, from assembly.dat and Lang_INT.dat.
        // Asset references resolve to UI_Octavia.Passive_Octavia_01 through _04.
        constexpr Entry kPassives[] = {
            {26883, Kind::Passive, ItemCategory::None, "Commander's Shield", "Octavia", "OCTAVIA_UI_ASSETS_SF", "passive_octavia_02", {"Your team receives a 575 health shield upon respawning."}},
            {27051, Kind::Passive, ItemCategory::None, "Commander's Credit", "Octavia", "OCTAVIA_UI_ASSETS_SF", "passive_octavia_04", {"For every 6 champions eliminated by your team, each member gains 100 credits."}},
            {27052, Kind::Passive, ItemCategory::None, "Commander's Ultimate", "Octavia", "OCTAVIA_UI_ASSETS_SF", "passive_octavia_03", {"Your team gains a 15% increased ultimate rate charge for the entire match."}},
            {27053, Kind::Passive, ItemCategory::None, "Commander's Cooldown", "Octavia", "OCTAVIA_UI_ASSETS_SF", "passive_octavia_01", {"Decrease ability cooldowns by 10% for your team for the entire match."}},
        };

        constexpr Entry kEntries[] = {
#define WOLPER_LOADOUT_ITEM(id, category, name, package, texture, level1, level2, level3) {id, Kind::Item, ItemCategory::category, name, "", package, texture, {level1, level2, level3}},
#define WOLPER_LOADOUT_TALENT(id, champion, name, package, texture, description) {id, Kind::Talent, ItemCategory::None, name, champion, package, texture, {description, description, description}},
#define WOLPER_LOADOUT_CARD(id, champion, name, package, texture, description) {id, Kind::Card, ItemCategory::None, name, champion, package, texture, {description, description, description}},
#include "src/Game/LoadoutCatalogueData.inc"

#undef WOLPER_LOADOUT_CARD
#undef WOLPER_LOADOUT_TALENT
#undef WOLPER_LOADOUT_ITEM
        };

        constexpr bool IsSortedById() {
            for (std::size_t index = 1; index < std::size(kEntries); ++index) {
                if (kEntries[index - 1].id >= kEntries[index].id) return false;
            }
            return true;
        }

        static_assert(IsSortedById(), "LoadoutCatalogueData.inc must hold ascending, unique device ids");

        // Card text writes each scaling value as {value at level 1|change per level}.
        // Returns the length of such a value at the start of text, or zero.
        std::size_t ParseScaledValue(const std::string_view text, double& base, double& step) {
            if (!text.starts_with('{')) return 0;
            const std::size_t separator = text.find('|');
            const std::size_t end = text.find('}');
            if (separator == std::string_view::npos || end == std::string_view::npos || separator > end) return 0;
            const auto parse = [](const std::string_view number, double& value) {
                const auto [last, error] = std::from_chars(number.data(), number.data() + number.size(), value);
                return error == std::errc() && last == number.data() + number.size();
            };
            if (!parse(text.substr(1, separator - 1), base) || !parse(text.substr(separator + 1, end - separator - 1), step)) return 0;
            return end + 1;
        }

        void AppendNumber(std::string& text, const double value) {
            char buffer[32];
            const auto [last, error] = std::to_chars(buffer, buffer + sizeof(buffer), std::round(value * 100.0) / 100.0, std::chars_format::fixed, 2);
            if (error != std::errc()) return;
            std::string_view number(buffer, static_cast<std::size_t>(last - buffer));
            while (number.ends_with('0'))
                number.remove_suffix(1);
            if (number.ends_with('.')) number.remove_suffix(1);
            text += number;
        }

        std::string ExpandCardValues(std::string_view text, const int level) {
            std::string result;
            while (!text.empty()) {
                double base = 0.0;
                double step = 0.0;
                const std::size_t length = ParseScaledValue(text, base, step);
                if (length == 0) {
                    result += text.front();
                    text.remove_prefix(1);
                    continue;
                }
                if (level > 0) {
                    AppendNumber(result, base + step * (level - 1));
                } else {
                    for (int each = 1; each <= CardLevels; ++each) {
                        if (each > 1) result += '/';
                        AppendNumber(result, base + step * (each - 1));
                    }
                }
                text.remove_prefix(length);
            }
            return result;
        }
    } // namespace

    const Entry* Find(const int deviceId) {
        if (deviceId <= 0) return nullptr;
        for (const Entry& passive : kPassives) {
            if (passive.id == deviceId) return &passive;
        }
        const auto found = std::lower_bound(std::begin(kEntries), std::end(kEntries), deviceId, [](const Entry& entry, const int id) { return entry.id < id; });
        return found != std::end(kEntries) && found->id == deviceId ? found : nullptr;
    }

    std::string Description(const Entry& entry, const int level) {
        switch (entry.kind) {
            case Kind::Item:
                return entry.descriptions[std::clamp(level, 1, ItemLevels) - 1];
            case Kind::Talent:
            case Kind::Passive:
                break;
            case Kind::Card:
                return ExpandCardValues(entry.descriptions[0], std::clamp(level, 0, CardLevels));
        }
        return entry.descriptions[0];
    }
} // namespace LoadoutCatalogue
