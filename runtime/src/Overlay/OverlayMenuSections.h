#pragma once

#include "ext/imgui/imgui.h"
#include "src/Overlay/OverlayMenuTheme.h"

namespace OverlayMenuSections {
    inline constexpr float kDockHeight = OverlayMenuTheme::Metrics::DockHeight;

    // The dock floats over the bottom of the page: every product page in the
    // player's order, then Keybinds and Appearance, as coloured icons on a
    // shelf. Icons near the pointer grow, the one under it shows its name,
    // and a dot marks the chosen page. Product icons can be dragged into a
    // new order. Draws centred at the bottom of the area and returns the
    // page to show.
    int RenderDock(int section, ImVec2 areaMinimum, ImVec2 areaMaximum);
    // The dock's first page in the player's order.
    int FirstSection();
    // Name of a page as the dock shows it.
    const char* SectionName(int section);

    void DrawRailGlyph(ImDrawList* drawList, ImVec2 center, float size, int glyph, ImU32 color);

    struct Page {
        int id = 0;
        const char* name = nullptr;
    };

    // Every page of the dock in the player's order. Fills `pages` up to
    // `capacity` and returns how many there are.
    int Pages(Page* pages, int capacity);
    // A page's icon as the dock shows it, with its top left corner at `minimum`.
    void DrawPageIcon(ImDrawList* drawList, int section, ImVec2 minimum, float size, float alpha);

    void BeginSectionFrame();
    void RenderSection(int section);
    // Draws a page only for the search to read its rows, leaving alone what
    // drawing it for the player decides.
    void RenderSectionForSearch(int section);
    // Draws a page for a search result that shows one of its controls. A
    // key that control waits for counts as the menu waiting for one. Returns
    // whether the menu does.
    bool RenderSectionForResult(int section);
    // Whether the page asked for the wide menu when it last rendered.
    bool WantsWidePage(int section);
    bool IsRebinding();
} // namespace OverlayMenuSections
