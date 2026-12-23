#pragma once

#include "ext/imgui/imgui.h"

// Players' avatars from the game's own files: the item tables (read by UpkTool::Tables)
// name the avatar's art, which is read from GameUI_SF.upk on a worker thread.
// A product that shows them lists PlayerAvatars.cpp in its sources and links WolperUpkTool.
namespace PlayerAvatars {
    struct Avatar {
        ImTextureID texture = ImTextureID_Invalid;
        // Done without art: unreadable game files, an avatar the game ships no picture for, or a read that failed.
        bool unavailable = false;
    };

    // Presentation thread only. 0 is the game's default avatar.
    Avatar Get(unsigned avatarItemId);
} // namespace PlayerAvatars
