#pragma once

#include <atomic>
#include <vector>

#include "src/Runtime/BuildConfig.h"

struct OverlayKeybindState {
    int menuToggle = BuildConfig::DefaultMenuKey;
};

struct OverlayState {
    std::atomic_bool menuOpen{false};
    std::atomic_bool menuRebinding{false};

    int uiAccent = 0;
    bool uiSounds = true;
    float uiSoundVolume = 35.0f;
    float uiSoundPitch = 100.0f;
    float uiScale = 1.0f;
    // Panels over the game are rebuilt 120 times a second instead of
    // every frame while the menu is closed.
    bool uiFewerRedraws = false;
    bool streamerMode = false;
    bool streamerHideLocal = true;
    bool streamerHideOthers = true;
    bool streamerHideFriends = true;
    // Wolper's own panels keep showing names and IDs.
    bool streamerGameOnly = false;
    bool firstLoadNoticeShown = false;
    // Product tab ids in the order the player arranged the dock, including
    // products that are not loaded. Each id appears once; unlisted tabs
    // follow in id order.
    std::vector<int> dockOrder;
};

extern OverlayState overlayState;
extern OverlayKeybindState overlayKeybinds;

void ResetOverlaySessionState();
