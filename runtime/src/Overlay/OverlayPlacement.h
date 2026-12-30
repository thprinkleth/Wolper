#pragma once

#include <atomic>

#include "ext/imgui/imgui.h"

// Lets the player drag an overlay panel to a spot of their own.
namespace OverlayPlacement {
    // A panel's center as a share of the screen, so the spot holds when the
    // resolution changes.
    struct Spot {
        float x = 0.5f;
        float y = 0.5f;
    };

    // Screen point for the center of a panel of `size` at `spot`, moved so
    // the whole panel stays on screen.
    ImVec2 Center(Spot spot, ImVec2 size);
    Spot SpotAt(ImVec2 center);

    enum class MoveEnd {
        None,
        Done,
        Cancelled,
    };

    // One panel being dragged while the menu is closed. A move starts from
    // the menu and ends with Done or Escape, Cancel, or the menu opening
    // again. The caller keeps Escape from the game while a move is active.
    class Mover {
    public:
        // The caller closes the menu.
        void Begin();
        bool IsActive() const;
        // Call each frame after drawing the panel. Moves `spot` while the
        // panel is dragged, and draws its outline and the Done and Cancel bar.
        // With `original`, the bar can also put the panel back there.
        MoveEnd Update(ImVec2 panelMin, ImVec2 panelMax, Spot& spot, const Spot* original = nullptr);
        // Ends the move without the bar, for a panel that has nothing left
        // to show.
        void End();
        // True once after each move, for the thread that saves settings.
        bool ConsumeEnded();

    private:
        MoveEnd DrawBar(ImVec2 panelMin, ImVec2 panelMax, Spot& spot, const Spot* original);

        std::atomic_bool active_{false};
        std::atomic_bool ended_{false};
        bool menuClosed_ = false;
        bool dragging_ = false;
        ImVec2 grabOffset_;
        ImVec2 barSize_;
    };
} // namespace OverlayPlacement
