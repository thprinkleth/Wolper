#include "AccountLevelHook.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>

#include "DetourTransaction.h"
#include "SDK.hpp"
#include "src/Platform/DebugLog.h"
#include "src/Platform/ModuleScanner.h"
#include "src/Platform/RelativeAddress.h"

namespace {
    using GetLevelTable_t = void* (*)(void* database, std::uint32_t tableType);
    using XpToLevel_t = std::int32_t (*)(void* table, std::int32_t xp);
    using XpForLevel_t = std::uint32_t (*)(void* table, std::uint32_t level);
    using GetSelfPlayer_t = UUIDataPlayer* (*)(void* playerDirectory);

    constexpr std::uint32_t kAccountTableType = 2;
    constexpr std::int64_t kMaxXp = std::numeric_limits<std::int32_t>::max();

    // The account-level update in UIDataCommon: it loads the account table,
    // converts total XP to a level, then reads the XP of that level and the next.
    constexpr const char* kAccountLevelUpdatePattern = "48 8D 0D ? ? ? ? BA 02 00 00 00 E8 ? ? ? ? 48 8B F0 48 85 C0 74 ? 8B D7 48 8B C8 0F 29 74 24 20 E8 ? ? ? ? 48 8B CE 8B D0 89 83 80 00 00 00 E8";
    constexpr std::size_t kGetLevelTableCall = 12;
    constexpr std::size_t kXpToLevelCall = 35;
    constexpr std::size_t kXpForLevelCall = 51;

    // Builds the local player's UIDataPlayer for the profile banner and mini
    // profile, copying the server's account level, which is capped at 999.
    constexpr const char* kGetSelfPlayerPattern = "48 8B C4 57 48 83 EC 70 48 C7 40 A8 FE FF FF FF 48 89 58 08 48 89 70 18 48 8B D9 48 8B 0D ? ? ? ? 48 8B 01 FF 50 10 84 C0 0F 84 ? ? ? ? 48 8B 05 ? ? ? ? 48 8B B8 98 04 00 00";
    constexpr std::size_t kLocalPlayerOwnerLoad = 48;
    // The local player's account data, and its uncapped total XP.
    constexpr std::size_t kAccountDataOffset = 0x498;
    constexpr std::size_t kAccountXpOffset = 0x108;

    void* g_levelDatabase = nullptr;
    GetLevelTable_t g_getLevelTable = nullptr;
    XpToLevel_t g_originalXpToLevel = nullptr;
    XpForLevel_t g_originalXpForLevel = nullptr;
    std::uint8_t** g_localPlayerOwner = nullptr;
    GetSelfPlayer_t g_originalGetSelfPlayer = nullptr;

    struct TableEnd {
        std::int64_t level = 0;
        std::int64_t xp = 0;
        std::int64_t step = 0;
    };

    bool IsAccountTable(void* table) {
        return table && table == g_getLevelTable(g_levelDatabase, kAccountTableType);
    }

    TableEnd ReadTableEnd(void* table, std::int64_t lastLevel) {
        if (lastLevel < 2) return {};
        TableEnd end;
        end.level = lastLevel;
        end.xp = g_originalXpForLevel(table, static_cast<std::uint32_t>(lastLevel));
        end.step = end.xp - g_originalXpForLevel(table, static_cast<std::uint32_t>(lastLevel - 1));
        return end.step > 0 ? end : TableEnd{};
    }

    std::int32_t HookedXpToLevel(void* table, std::int32_t xp) {
        const std::int32_t level = g_originalXpToLevel(table, xp);
        // Levels above 0 have a nonzero next row unless they are the last row.
        if (level < 1 || g_originalXpForLevel(table, level + 1) != 0 || !IsAccountTable(table)) return level;

        const TableEnd end = ReadTableEnd(table, level);
        if (end.step == 0) return level;
        return static_cast<std::int32_t>(end.level + (xp - end.xp) / end.step);
    }

    std::uint32_t HookedXpForLevel(void* table, std::uint32_t level) {
        const std::uint32_t xp = g_originalXpForLevel(table, level);
        // Rows past the table end read as 0 XP; level 1 is a real 0 row.
        if (xp != 0 || level < 2 || !IsAccountTable(table)) return xp;

        const TableEnd end = ReadTableEnd(table, g_originalXpToLevel(table, std::numeric_limits<std::int32_t>::max()));
        if (end.step == 0 || level <= end.level) return xp;
        return static_cast<std::uint32_t>(std::min(end.xp + (level - end.level) * end.step, kMaxXp));
    }

    std::int32_t LocalAccountLevel() {
        const std::uint8_t* owner = *g_localPlayerOwner;
        if (!owner) return 0;
        const auto* accountData = *reinterpret_cast<std::uint8_t* const*>(owner + kAccountDataOffset);
        void* table = g_getLevelTable(g_levelDatabase, kAccountTableType);
        if (!accountData || !table) return 0;
        return HookedXpToLevel(table, *reinterpret_cast<const std::int32_t*>(accountData + kAccountXpOffset));
    }

    UUIDataPlayer* HookedGetSelfPlayer(void* playerDirectory) {
        UUIDataPlayer* player = g_originalGetSelfPlayer(playerDirectory);
        if (player) player->nLevel = std::max(player->nLevel, LocalAccountLevel());
        return player;
    }
} // namespace

namespace AccountLevelHook {
    bool Install() {
        const PBYTE update = ModuleScanner::FindPattern(kAccountLevelUpdatePattern, L"Paladins.exe");
        const PBYTE getSelfPlayer = ModuleScanner::FindPattern(kGetSelfPlayerPattern, L"Paladins.exe");
        if (!update || !getSelfPlayer) {
            DebugLog::Print("account-level signatures not found: update=%p getSelfPlayer=%p", update, getSelfPlayer);
            return false;
        }

        g_levelDatabase = RelativeAddress::ResolveRipRelativeTarget<void*>(update);
        g_getLevelTable = RelativeAddress::ResolveCallTarget<GetLevelTable_t>(update + kGetLevelTableCall);
        g_originalXpToLevel = RelativeAddress::ResolveCallTarget<XpToLevel_t>(update + kXpToLevelCall);
        g_originalXpForLevel = RelativeAddress::ResolveCallTarget<XpForLevel_t>(update + kXpForLevelCall);
        g_localPlayerOwner = RelativeAddress::ResolveRipRelativeTarget<std::uint8_t**>(getSelfPlayer + kLocalPlayerOwnerLoad);
        g_originalGetSelfPlayer = reinterpret_cast<GetSelfPlayer_t>(getSelfPlayer);

        DetourTransaction transaction("AccountLevel");
        transaction.Attach(&g_originalXpToLevel, HookedXpToLevel, "XpToLevel");
        transaction.Attach(&g_originalXpForLevel, HookedXpForLevel, "XpForLevel");
        transaction.Attach(&g_originalGetSelfPlayer, HookedGetSelfPlayer, "GetSelfPlayer");
        const bool attached = transaction.Commit();
        DebugLog::Print("account-level detours attached=%d database=%p XpToLevel=%p XpForLevel=%p GetSelfPlayer=%p", attached ? 1 : 0, g_levelDatabase, reinterpret_cast<void*>(g_originalXpToLevel), reinterpret_cast<void*>(g_originalXpForLevel), reinterpret_cast<void*>(g_originalGetSelfPlayer));
        return attached;
    }
} // namespace AccountLevelHook
