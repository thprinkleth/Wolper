#pragma once

// Streamer mode in the game's own menus: wherever the game shows the local player's name, a friend's or a
// party member's in a text field, it shows streamer mode's stand-in instead.
namespace StreamerModeHook {
    // Game thread, once per frame, overlay owner only. Hooks the game's text fields while streamer mode is on
    // and unhooks them when it goes off.
    void Update(bool enabled);
} // namespace StreamerModeHook
