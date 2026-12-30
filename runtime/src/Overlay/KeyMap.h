#pragma once

#include <cstdint>

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_internal.h"
#include "src/Overlay/UiWidgets.h"

// The drawing of the player's keyboard and mouse on the Keybinds page, where every key that does something has the
// colour of the list it is in. The rows of every module reach it through a link kept in the menu window's storage, so
// only plain data crosses that way.
namespace KeyMap {
    // One key of a row.
    struct Use {
        int binding;
        int list;
        int row;
        UiWidgets::HotkeyKind kind;
        char action[48];
        char place[32];
        char help[112];
    };

    struct Link {
        static constexpr int kUses = 160;
        static constexpr int kRows = 128;

        std::uint32_t structSize = sizeof(Link);
        // The list being drawn.
        int list = 0;
        int count = 0;
        int rows = 0;
        Use uses[kUses] = {};
        // The uses whose key another action has too, as of the last frame.
        bool clashing[kUses] = {};
        // The row under the pointer, or -1.
        int pointedRow = -1;
        // The rows of the key the keyboard points at.
        bool marked[kRows] = {};
        // A row to bring into view, or -1.
        int wantedRow = -1;
    };

    // Where the link is kept while the page draws its rows.
    inline ImGuiID LinkKey() {
        return ImHashStr("##WolperKeyMap");
    }

    // The rest is the overlay owner's.

    struct List {
        const char* name;
        ImU32 color;
        // Draws the list's icon with its top left corner at `minimum`.
        void (*drawIcon)(ImDrawList* draw, int list, ImVec2 minimum, float size);
    };

    // The rows drawn between BeginRows and EndRows are on the keyboard, those out of sight included.
    void BeginRows();
    void SetList(int list);
    void EndRows();

    // The lists to choose from over the keyboard with their keys, as wide as there is room. `selected` is -1 for all.
    // A `tall` drawing has the number pad and the mouse under the keyboard, another one beside it.
    void Draw(const List* lists, int count, int* selected, bool tall);
    // How wide a tall drawing can be to fit into a height.
    float TallWidth(float height);
} // namespace KeyMap
