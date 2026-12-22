#pragma once

#include <cstdint>
#include <cstdio>

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_internal.h"

// The player's keyboard and mouse as a drawing, on which every key that has an
// action between Begin and End is lit. It shows which keys are still free, and
// which are used twice.
namespace KeyMap {
    void Begin();
    // Draws it over the width that is left, as tall as the page has room for.
    void End();

    // The keys are kept in the storage of the window they are in, since a
    // page's rows can come from several modules.
    struct Key {
        int code = 0;
        // The pointer is on the action's row.
        bool pointed = false;
        // Where the row can say that another action has the same key.
        ImVec2 mark;
        char action[64] = {};
    };

    struct Keys {
        std::uint32_t structSize = sizeof(Keys);
        int count = 0;
        Key keys[96];
    };

    inline ImGuiID StorageKey() {
        return ImHashStr("##keyMap");
    }

    // Does nothing outside Begin and End.
    inline void Add(const int code, const char* action, const bool pointed, const ImVec2 mark) {
        auto* keys = static_cast<Keys*>(ImGui::GetStateStorage()->GetVoidPtr(StorageKey()));
        if (!keys || keys->structSize != sizeof(Keys) || keys->count >= IM_ARRAYSIZE(keys->keys)) return;
        Key& key = keys->keys[keys->count++];
        key = {code, pointed, mark};
        std::snprintf(key.action, sizeof(key.action), "%s", action);
    }
} // namespace KeyMap
