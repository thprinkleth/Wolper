#include "LobbyUpdates.h"

#include <bit>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <utility>
#include <vector>

#include "src/Game/MatchMessages.h"
#include "src/Platform/DebugLog.h"

namespace {
    constexpr std::uint32_t kLobbyUpdate = 0x392DCDA5;

    // Field ids, named as in the game's field table.
    enum Field : std::int32_t {
        kPlayerId = 0x00B,
        kDataSetMembers = 0x138,
        kGroupId = 0x223,
        kLevel = 0x290,
        kMapGameId = 0x2AA,
        kMatchId = 0x2BC,
        kPlayerRanking = 0x341,
        kPlayerVariance = 0x343,
        kProfileId = 0x357,
        kMatchLobbyState = 0x53E,
        kPlayerLobbyState = 0x540,
        kSkinId = 0x5E7,
        kWeaponSkinItemId = 0x7D5,
        kMountItemId = 0xA90,
    };

    // The first MATCH_LOBBY_STATE with champion select open, past the invitation.
    constexpr int kChampionSelect = 3;
    // The PLAYER_LOBBY_STATE of who has locked in their champion.
    constexpr int kLockedIn = 5;

    // A member entry's field values by id. Updates can leave fields out, so
    // each keeps its last value.
    using MemberFields = std::unordered_map<std::int32_t, std::uint64_t>;

    std::int32_t Number(const MemberFields& fields, std::int32_t id) {
        const auto field = fields.find(id);
        return field != fields.end() ? static_cast<std::int32_t>(field->second & 0xFFFFFFFFu) : 0;
    }

    struct Lobby {
        std::uint64_t matchId = 0;
        int map = 0;
        int state = 0;
        std::unordered_map<int, MemberFields> members;
    };

    std::mutex g_mutex;
    Lobby g_lobby;

    struct MemberUpdate {
        int playerId = 0;
        MemberFields fields;
    };

    struct LobbyUpdate {
        std::uint64_t matchId = 0;
        std::optional<int> map, state;
        std::vector<MemberUpdate> members;
    };

    LobbyUpdate ReadLobbyUpdate(const std::uint8_t* message) {
        LobbyUpdate update;
        MatchMessages::Reader reader;
        reader.ForEachField(reader.FirstField(message), [&](const MatchMessages::FieldNode& field) {
            if (field.id == kMatchId) {
                update.matchId = field.value;
            } else if (field.id == kMapGameId) {
                update.map = MatchMessages::IntValue(field);
            } else if (field.id == kMatchLobbyState) {
                update.state = MatchMessages::IntValue(field);
            } else if (field.id == kDataSetMembers) {
                reader.ForEachElement(field, [&](const MatchMessages::FieldNode* first) {
                    MemberUpdate member;
                    reader.ForEachField(first, [&](const MatchMessages::FieldNode& value) {
                        if (value.id == kPlayerId) member.playerId = MatchMessages::IntValue(value);
                        member.fields[value.id] = value.value;
                    });
                    if (member.playerId > 0) update.members.push_back(std::move(member));
                });
            }
        });
        return update;
    }

    void Apply(const LobbyUpdate& update) {
        std::lock_guard lock(g_mutex);
        if (update.matchId != g_lobby.matchId) {
            // Status-only updates list no members; those with members carry the
            // whole lobby.
            if (update.members.empty()) return;
            g_lobby = {update.matchId};
        }
        g_lobby.map = update.map.value_or(g_lobby.map);
        g_lobby.state = update.state.value_or(g_lobby.state);
        for (const MemberUpdate& member : update.members) {
            MemberFields& fields = g_lobby.members[member.playerId];
            for (const auto& [id, value] : member.fields)
                fields[id] = value;
        }
    }

    void OnMessage(std::uint32_t type, const std::uint8_t* message) {
        if (type == kLobbyUpdate) Apply(ReadLobbyUpdate(message));
    }
} // namespace

namespace LobbyUpdates {
    void EnsureInstalled() {
        static std::once_flag once;
        std::call_once(once, [] {
            if (!MatchMessages::Listen(OnMessage)) DebugLog::Print("lobby updates: match client messages unavailable");
        });
    }

    std::optional<Member> Details(int playerId) {
        std::lock_guard lock(g_mutex);
        const auto member = g_lobby.members.find(playerId);
        if (member == g_lobby.members.end()) return std::nullopt;

        const MemberFields& fields = member->second;
        Member details;
        details.known = true;
        details.level = Number(fields, kLevel);
        details.rating = std::bit_cast<float>(Number(fields, kPlayerRanking));
        details.ratingVariance = std::bit_cast<float>(Number(fields, kPlayerVariance));
        details.groupId = Number(fields, kGroupId);
        return details;
    }

    std::vector<int> PlayerIds() {
        std::lock_guard lock(g_mutex);
        std::vector<int> playerIds;
        playerIds.reserve(g_lobby.members.size());
        for (const auto& [playerId, fields] : g_lobby.members)
            playerIds.push_back(playerId);
        return playerIds;
    }

    std::uint64_t LobbyId() {
        std::lock_guard lock(g_mutex);
        return g_lobby.matchId;
    }

    std::optional<Draft> CurrentDraft() {
        std::lock_guard lock(g_mutex);
        if (g_lobby.state < kChampionSelect) return std::nullopt;

        Draft draft;
        draft.map = g_lobby.map;
        for (const auto& [playerId, fields] : g_lobby.members) {
            const int champion = Number(fields, kProfileId);
            if (champion <= 0 || Number(fields, kPlayerLobbyState) < kLockedIn) continue;
            draft.locked[playerId] = {champion, Number(fields, kSkinId), Number(fields, kWeaponSkinItemId), Number(fields, kMountItemId)};
        }
        return draft;
    }
} // namespace LobbyUpdates
