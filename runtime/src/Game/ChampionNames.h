#pragma once

#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>

namespace ChampionNames {
    struct PawnChampion {
        std::string_view pawnClass;
        std::string_view champion;
    };

    inline constexpr PawnChampion kPawnChampions[] = {
        {"TgPawn_Androxus", "Androxus"},
        {"TgPawn_Astro", "Jenos"},
        {"TgPawn_Atlas", "Atlas"},
        {"TgPawn_Azaan", "Azaan"},
        {"TgPawn_Barik", "Barik"},
        {"TgPawn_BarrierTank", "Inara"},
        {"TgPawn_Blades", "Maeve"},
        {"TgPawn_BombKing", "Bomb King"},
        {"TgPawn_BombQueen", "Betty la Bomba"},
        {"TgPawn_Buck", "Buck"},
        {"TgPawn_Bunny", "Rei"},
        {"TgPawn_Caspian", "Caspian"},
        {"TgPawn_Cassie", "Cassie"},
        {"TgPawn_Churchill", "Vivian"},
        {"TgPawn_Commander", "Octavia"},
        {"TgPawn_Corrupter", "Vora"},
        {"TgPawn_Corvus", "Corvus"},
        {"TgPawn_Darklord", "Zhin"},
        {"TgPawn_Demon", "Talus"},
        {"TgPawn_Dredge", "Dredge"},
        {"TgPawn_Drogoz", "Drogoz"},
        {"TgPawn_Druid", "Io"},
        {"TgPawn_Evie", "Evie"},
        {"TgPawn_Fairy", "Willo"},
        {"TgPawn_Fernando", "Fernando"},
        {"TgPawn_Flak", "Ash"},
        {"TgPawn_Furia", "Furia"},
        {"TgPawn_Gauntlet", "Torvald"},
        {"TgPawn_Grohk", "Grohk"},
        {"TgPawn_Grover", "Grover"},
        {"TgPawn_Imani", "Imani"},
        {"TgPawn_Kasumi", "Kasumi"},
        {"TgPawn_Kinessa", "Kinessa"},
        {"TgPawn_Koga", "Koga"},
        {"TgPawn_Lazarus", "Terminus"},
        {"TgPawn_Lex", "Lex"},
        {"TgPawn_Longbow", "Sha Lin"},
        {"TgPawn_Makoa", "Makoa"},
        {"TgPawn_MalDamba", "Mal'Damba"},
        {"TgPawn_Nyx", "Nyx"},
        {"TgPawn_Omen", "Omen"},
        {"TgPawn_Oracle", "Seris"},
        {"TgPawn_Owl", "Strix"},
        {"TgPawn_Pip", "Pip"},
        {"TgPawn_Princess", "Lian"},
        {"TgPawn_Raum", "Raum"},
        {"TgPawn_Rider", "Moji"},
        {"TgPawn_Ruckus", "Ruckus"},
        {"TgPawn_Saati", "Saati"},
        {"TgPawn_Seven", "VII"},
        {"TgPawn_Shadow", "Vatu"},
        {"TgPawn_Skye", "Skye"},
        {"TgPawn_Stoker", "Viktor"},
        {"TgPawn_Tiberius", "Tiberius"},
        {"TgPawn_Tyra", "Tyra"},
        {"TgPawn_Vampire", "Lillith"},
        {"TgPawn_Vanguard", "Khan"},
        {"TgPawn_Viktor", "Viktor"},
        {"TgPawn_Yagorath", "Yagorath"},
        {"TgPawn_Ying", "Ying"},
    };

    inline std::string_view FromPawnClassName(const std::string_view className) {
        std::string_view best;
        std::size_t bestLength = 0;
        for (const PawnChampion& entry : kPawnChampions) {
            if (className == entry.pawnClass) return entry.champion;
            if (entry.pawnClass.size() > bestLength && className.find(entry.pawnClass) != std::string_view::npos) {
                best = entry.champion;
                bestLength = entry.pawnClass.size();
            }
        }
        return best;
    }

    // The champion's portrait texture in the game's championicons, which is
    // the lower-case name except where the game keeps an internal one.
    inline std::string PortraitTexture(const std::string_view champion) {
        std::string name;
        for (const unsigned char character : champion) {
            if (std::isalnum(character)) name.push_back(static_cast<char>(std::tolower(character)));
        }
        if (name == "bettylabomba") return "betty";
        if (name == "vii") return "seven";
        return name;
    }
} // namespace ChampionNames
