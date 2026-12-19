#pragma once

namespace AccountLevelHook {
    // The client derives the account level from total account XP through a
    // level table whose last row is 999, so higher levels display as 999 with
    // a broken progress bar. This continues the table's final per-level XP step
    // past its last row for the account table only, up to the largest level
    // whose threshold fits the game's signed 32-bit XP. The local player's
    // profile entry, which copies the server's capped level, is raised to the
    // level derived from XP. Only the overlay-runtime owner installs it.
    bool Install();
} // namespace AccountLevelHook
