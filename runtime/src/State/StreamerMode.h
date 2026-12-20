#pragma once

#include <string>
#include <string_view>
#include <vector>

// Streamer mode keeps player names, player IDs and match IDs off a stream. The overlay owner holds the
// settings and every Wolper module in the process reads them.
namespace StreamerMode {
    inline constexpr const char* LocalStandIn = "You";
    // Carries nothing that tells players apart, so a viewer cannot follow anyone from screen to screen.
    inline constexpr const char* OtherStandIn = "Player";

    struct Options {
        bool hideLocal = true;
        bool hideOthers = true;
        // Only counts while hideOthers is on.
        bool hideFriends = true;
    };

    // Whether Wolper's own panels hide names and IDs.
    bool Enabled();
    // Overlay owner only. inWolper is false when streamer mode is off or covers only the game.
    void Configure(bool inWolper, const Options& options);
    // Overlay owner only: the signed-in player's name, which every module then shows as LocalStandIn.
    void SetLocalName(std::string_view name);
    bool IsLocalName(std::string_view name);
    // Overlay owner only: the friends and party members whose names stay shown while hideFriends is off.
    void SetFriendNames(const std::vector<std::string>& names);

    // Whether the options hide this name, in the game or in Wolper.
    bool HidesName(std::string_view name, bool local = false);
    // Whether Wolper shows this name as a stand-in.
    bool Hides(std::string_view name, bool local = false);

    // A player's name as Wolper shows it: LocalStandIn or OtherStandIn when it hides the name, otherwise the
    // name unchanged.
    std::string PlayerName(std::string_view name, bool local = false);
} // namespace StreamerMode
