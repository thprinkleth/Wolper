#pragma once

#include "src/State/StreamerMode.h"

// Streamer mode in the game's own menus: wherever the game shows a player's name that the options hide, in a
// text field or a name tag, it shows streamer mode's stand-in instead.
namespace StreamerModeHook {
    // Game thread, once per frame, overlay owner only. Hooks the game's text fields while streamer mode hides
    // any name and unhooks them when it hides none.
    void Update(bool enabled, const StreamerMode::Options& options);
} // namespace StreamerModeHook
