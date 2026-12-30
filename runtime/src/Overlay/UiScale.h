#pragma once

struct ImVec2;

namespace UiScale {
    inline constexpr float kMinimum = 0.60f;
    inline constexpr float kMaximum = 2.00f;
    inline constexpr float kDefault = 1.00f;

    float Clamp(float scale);

    float Current();

    // Moves a window's rectangle onto the screen. Where it is too long, it shrinks to leave a margin on both sides.
    void FitToScreen(ImVec2& position, ImVec2& size);

    // Call before ImGui::NewFrame. A change of size zooms the window in use
    // about the pointer, so the control under the pointer stays under it.
    void ApplyToFrame();

    // Where the pointer moved this frame, in screen pixels; false when it did
    // not move. ImGui rounds its pointer to whole interface units, which move
    // when the size changes, so a still pointer would seem to move.
    bool PointerMove(ImVec2& pixels);
} // namespace UiScale
