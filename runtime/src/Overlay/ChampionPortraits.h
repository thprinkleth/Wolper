#pragma once

#include <string>

#include "ext/imgui/imgui.h"

namespace SDK {
    class ATgPawn;
}

namespace ChampionPortraits {
    std::string ChampionName(const SDK::ATgPawn* pawn);

    // The champion's HUD portrait, read from the game's packages on a worker
    // thread. Returns ImTextureID_Invalid while it loads or when it is
    // unavailable.
    ImTextureID Get(const std::string& championName);
    void Shutdown();
} // namespace ChampionPortraits
