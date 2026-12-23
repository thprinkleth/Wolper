#pragma once

#include "ext/imgui/imgui.h"

// A blurred copy of what the overlay has drawn so far, for a sheet that floats
// over the menu. The copy is taken while the frame is drawn, from the game's
// back buffer, so it holds everything submitted before it. Presentation thread.
namespace OverlayBackdrop {
    // Draws the blurred rectangle into `draw` at `alpha`. False when the
    // renderer cannot blur; the caller then dims instead.
    bool DrawBlurred(ImDrawList* draw, const ImVec2& minimum, const ImVec2& maximum, float rounding, float alpha);
    // Frees the copy once no sheet needs it.
    void Release();
} // namespace OverlayBackdrop
