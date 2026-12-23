#pragma once

#include <cstdint>

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_internal.h"

// The menu's search over the settings of every page. The overlay owner keeps
// what it finds. The rows and page headers of every module reach the owner
// through a link kept in the menu window's storage, since a page and the menu
// around it can run in different modules; only plain data and plain functions
// cross that way.
namespace MenuSearch {
    // A key the search passes to the row a result shows.
    enum ResultKey : int {
        KeyNone,
        KeyToggle,
        KeyBack,
        KeyForward,
    };

    // What the row a result shows says its control is.
    enum ResultControl : int {
        ControlOther,
        ControlSwitch,
        ControlChoices,
        ControlSlider,
    };

    struct Link {
        std::uint32_t structSize;
        // The dock page being drawn.
        int page;
        // Set while a page is drawn out of sight only to be read: its rows
        // report themselves, and a page with views shows the one asked for
        // and says how many it has.
        bool reading;
        int readView;
        int viewCount;
        // A row to bring into view: its page, the view it is on or -1, the
        // key of its section and label, and when it was asked for. No row
        // while the key is 0.
        int wantedPage;
        int wantedView;
        ImGuiID wantedRow;
        double wantedAt;
        void(__cdecl* addView)(Link* link, int view, const char* name);
        void(__cdecl* addRow)(Link* link, int view, const char* section, const char* label, const char* help);
        // While a page is read for a result to show one row's control, that
        // row's key, and from the row where on screen its control is. A row
        // in a window that is clipped away is not laid out and gives the
        // window's corner instead. No rows or views are reported then. No
        // row while the key is 0.
        ImGuiID shownRow;
        bool shownFound;
        bool shownLaidOut;
        ImVec2 shownPosition;
        ImVec2 shownSize;
        // A ResultKey for that row's control to take, and from the row the
        // ResultControl it has.
        int shownKey;
        int shownControl;
        // The key of the wanted row's section.
        ImGuiID wantedSection;
    };

    // Where the link is kept in the menu window's storage.
    inline ImGuiID LinkKey() {
        return ImHashStr("##WolperMenuSearch");
    }

    inline ImGuiID SectionKey(const char* section) {
        return ImHashStr(section ? section : "");
    }

    inline ImGuiID RowKey(const char* section, const char* label) {
        return ImHashStr(label ? label : "", 0, SectionKey(section));
    }

    // The rest is the overlay owner's.

    // Once a frame inside the menu window, before any page is drawn.
    void BeginFrame();
    // The page about to be drawn in the menu.
    void SetPage(int page);
    // The toolbar's round search button with its top left corner at
    // `position`, and the search itself while it is open. Returns the page a
    // chosen result is on, or `noPage`.
    int Render(ImDrawList* drawList, const ImVec2& position, float buttonSize, const ImVec2& anchor, float alpha, int noPage);
    // While the search is open, draws one page a frame out of sight to read
    // its rows. `position` and `size` are the page area's.
    void ReadPages(const ImVec2& position, const ImVec2& size);
} // namespace MenuSearch
