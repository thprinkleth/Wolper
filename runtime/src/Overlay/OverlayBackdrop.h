#pragma once

#include "ext/imgui/imgui.h"

// Copies of the game's back buffer, taken while the overlay's frame is drawn.
// Presentation thread.
namespace OverlayBackdrop {
    // Draws the rectangle into `draw` at `alpha` as a blurred copy of what the
    // overlay has drawn so far, for a sheet that floats over the menu. False
    // when the renderer cannot blur; the caller then dims instead.
    bool DrawBlurred(ImDrawList* draw, const ImVec2& minimum, const ImVec2& maximum, float rounding, float alpha);
    // Draws the whole screen small into the rectangle, as the game drew it and
    // before the overlay goes over it, for a page that shows where something
    // sits on screen. False when the renderer cannot copy it. A module that
    // draws it calls ReleaseUnusedGame once a present, which frees the copy
    // after the page is gone.
    bool DrawGame(ImDrawList* draw, const ImVec2& minimum, const ImVec2& maximum, float rounding, float alpha);
    // Frees the blurred copy once no sheet needs it.
    void ReleaseBlur();
    void ReleaseUnusedGame();
} // namespace OverlayBackdrop
