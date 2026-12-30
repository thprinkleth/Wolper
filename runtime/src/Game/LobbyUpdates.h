#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

// Lobby details read from the server's lobby updates, which the game only
// partly keeps: every member's level, matchmaking rating and party, enemies
// included.
namespace LobbyUpdates {
    // A player's entry in the lobby's updates. The server sends it for enemies
    // too, though the lobby shows them only as "Enemy N".
    struct Member {
        bool known = false;
        int level = 0;
        // PLAYER_RANKING and PLAYER_VARIANCE: a matchmaking rating and its
        // uncertainty, by their names and values.
        float rating = 0.0f;
        float ratingVariance = 0.0f;
        // Players who queued together share a group.
        int groupId = 0;

        bool HasRating() const {
            return known && rating > 0.0f;
        }
    };

    // A champion locked in, with what will be worn in the match.
    struct Pick {
        int champion = 0;
        int skin = 0;
        int weaponSkin = 0;
        int mountSkin = 0;

        bool operator==(const Pick&) const = default;
    };

    struct Draft {
        // MAP_GAME_ID, which MapNames::Package knows the package of.
        int map = 0;
        // By player. The server names nobody's pick to the other team before the draft itself shows it.
        std::map<int, Pick> locked;
    };

    // Hooks the match client's lobby messages once. Call from the game thread.
    void EnsureInstalled();

    // The player's entry in the current lobby, kept into its match.
    std::optional<Member> Details(int playerId);

    // Everyone in the current lobby; the game can list them seconds later.
    std::vector<int> PlayerIds();

    // The current lobby's match id, 0 before the first lobby with members.
    std::uint64_t LobbyId();

    // The current lobby's champion select, or nullopt while it waits for everyone to accept. Kept once it is over.
    std::optional<Draft> CurrentDraft();
} // namespace LobbyUpdates
