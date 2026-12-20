#pragma once

#include <string>
#include <string_view>

// Streamer mode keeps every player name, player ID and match ID off a stream. The overlay owner holds the
// switch and every Wolper module in the process reads it.
namespace StreamerMode {
    inline constexpr const char* LocalStandIn = "You";
    // Carries nothing that tells players apart, so a viewer cannot follow anyone from screen to screen.
    inline constexpr const char* OtherStandIn = "Player";

    bool Enabled();
    // Overlay owner only.
    void SetEnabled(bool enabled);
    // Overlay owner only: the signed-in player's name, which every module then shows as LocalStandIn.
    void SetLocalName(std::string_view name);
    bool IsLocalName(std::string_view name);

    // A player's name as Wolper shows it: unchanged while streamer mode is off, otherwise LocalStandIn for the
    // local player and OtherStandIn for anyone else.
    std::string PlayerName(std::string_view name, bool local = false);
} // namespace StreamerMode
