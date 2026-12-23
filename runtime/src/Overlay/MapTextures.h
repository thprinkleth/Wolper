#pragma once

#include <string>

#include "ext/imgui/imgui.h"

// Pictures of the game's maps, from its own loading screens. They are read on
// a worker thread; use them on the presentation thread only.
namespace MapTextures {
    enum class Size {
        // For many small pictures beside each other.
        Small,
        // For one that stands alone.
        Large,
    };

    struct Picture {
        ImTextureID texture = ImTextureID_Invalid;
        // Width over height.
        float aspect = 1.0f;

        explicit operator bool() const {
            return texture != ImTextureID_Invalid;
        }
    };

    // The picture for a level's name as a saved match keeps it. Empty while it
    // loads and for a map the game has none of.
    Picture Get(const std::string& level, Size size);

    // The part of a picture that fills `area` without stretching, around its
    // middle.
    void Cover(const Picture& picture, const ImVec2& area, ImVec2& uv0, ImVec2& uv1);
} // namespace MapTextures
