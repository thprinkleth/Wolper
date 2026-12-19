#pragma once

// The matchmaker's offer of a match: the moment a queue pops and the game
// asks the player to accept.
namespace MatchInvite {
    // Closes the menu at each offer, so nothing covers the game's prompt.
    // Game thread.
    void EnsureInstalled();
} // namespace MatchInvite
