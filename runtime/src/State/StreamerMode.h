#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Streamer mode keeps player names, player IDs and match IDs off a stream. The overlay owner holds the
// settings and every Wolper module in the process reads them.
namespace StreamerMode {
    struct Options {
        bool hideLocal = true;
        bool hideOthers = true;
        // Only counts while hideOthers is on.
        bool hideFriends = true;
    };

    // Someone in a match, other than the local player.
    struct LineupPlayer {
        std::string name;
        bool ally = false;
        // The one the game itself shows them under, as in "Enemy 3", or 0.
        int number = 0;
    };

    // Whether Wolper's own panels hide names and IDs.
    bool Enabled();
    // Whether they hide them only from the viewers of a stream that Wolper itself sends. What is drawn for the
    // player alone, with Audience, may then show them.
    bool OnlyFromViewers();
    // Whether the player doesn't see them either.
    bool HidesFromPlayer();
    // Presentation thread only. While it exists, viewers see nothing of what is drawn, so every module's names and IDs
    // that are hidden only from them show there.
    class UnseenByViewers {
    public:
        UnseenByViewers();
        ~UnseenByViewers();
        UnseenByViewers(const UnseenByViewers&) = delete;
        UnseenByViewers& operator=(const UnseenByViewers&) = delete;

    private:
        // What it was before, since one can be inside another.
        std::uint64_t before_ = 0;
    };
    // Overlay owner only. inWolper is false when streamer mode is off or covers only the game.
    void Configure(bool inWolper, const Options& options, bool onlyFromViewers = false);
    // Overlay owner only: the signed-in player's name, which every module then shows as "You".
    void SetLocalName(std::string_view name);
    bool IsLocalName(std::string_view name);
    // Overlay owner only: the friends and party members whose names stay shown while hideFriends is off.
    void SetFriendNames(const std::vector<std::string>& names);
    // Overlay owner only: everyone in the current match or its lobby. They keep their numbers until the players
    // of another match need them, so the chat after a match still tells who is who.
    void SetLineup(const std::vector<LineupPlayer>& players);

    // Whether the options hide this name, in the game or in Wolper.
    bool HidesName(std::string_view name, bool local = false);
    // Whether Wolper shows this name as a stand-in.
    bool Hides(std::string_view name, bool local = false);

    // What a hidden name reads as: "You", "Ally 2" or "Enemy 4" in the lineup, "Player" for everyone else.
    std::string StandIn(std::string_view name, bool local = false);
    // A player's name as Wolper shows it: its stand-in when it hides the name, otherwise the name unchanged.
    std::string PlayerName(std::string_view name, bool local = false);
    // The same for a player whose side is known. For another match than the lineup's, match holds everyone in it
    // in the order to number them; those in the lineup keep their numbers.
    std::string PlayerName(std::string_view name, bool local, bool ally, const std::vector<LineupPlayer>& match = {});

    // What the player reads and what viewers read, for Audience::DrawName.
    struct Names {
        std::string player;
        std::string viewers;
    };
    Names NamesOf(std::string_view name, bool local = false);
    Names NamesOf(std::string_view name, bool local, bool ally);
} // namespace StreamerMode
