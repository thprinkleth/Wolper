#include "Audience.h"

#include <cstdint>

#include "ext/imgui/imgui_internal.h"

namespace {
    using Audience::Who;

    // Every module has a callback of its own, so the value it carries tells a mark from other callbacks.
    constexpr std::uintptr_t kEveryone = 0x576F6C7065724175ull;
    constexpr std::uintptr_t kPlayer = kEveryone + 1;
    constexpr std::uintptr_t kViewers = kEveryone + 2;

    void Mark(const ImDrawList*, const ImDrawCmd*) {}

    void AddMark(ImDrawList* draw, const std::uintptr_t who) {
        draw->AddCallback(Mark, reinterpret_cast<void*>(who));
    }

    bool BelongsTo(const ImGuiWindow* window, const ImGuiWindow* ancestor) {
        while (window && window != ancestor)
            window = window->ParentWindowInBeginStack;
        return window != nullptr;
    }
} // namespace

namespace Audience {
    Only::Only(ImDrawList* draw, const Who who) : draw_(draw) {
        AddMark(draw_, who == Who::Player ? kPlayer : kViewers);
    }

    Only::~Only() {
        AddMark(draw_, kEveryone);
    }

    void NameText(const StreamerMode::Names& names) {
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImDrawList* const draw = ImGui::GetWindowDrawList();
        DrawName(draw, names, [&](const char* name) { draw->AddText(at, ImGui::GetColorU32(ImGuiCol_Text), name); });
        ImGui::Dummy(ImVec2(NameWidth(names, [](const char* name) { return ImGui::CalcTextSize(name).x; }), ImGui::GetTextLineHeight()));
    }

    Seen::Seen(ImDrawData& data, const Who who, const char* hiddenWindow) : data_(data), lists_(data.CmdLists) {
        if (const ImGuiWindow* const hidden = hiddenWindow ? ImGui::FindWindowByName(hiddenWindow) : nullptr; hidden && hidden->Active) {
            for (const ImGuiWindow* const window : GImGui->Windows)
                if (window->Active && BelongsTo(window, hidden)) data_.CmdLists.find_erase(window->DrawList);
            // The pointer that is drawn for the window.
            data_.CmdLists.find_erase(ImGui::GetForegroundDrawList());
            data_.CmdListsCount = data_.CmdLists.Size;
        }

        const std::uintptr_t others = who == Who::Player ? kViewers : kPlayer;
        for (ImDrawList* const list : data_.CmdLists) {
            bool seen = true;
            for (ImDrawCmd& command : list->CmdBuffer) {
                const auto mark = reinterpret_cast<std::uintptr_t>(command.UserCallbackData);
                if (command.UserCallback && mark >= kEveryone && mark <= kViewers) {
                    seen = mark != others;
                } else if (!seen && command.ElemCount) {
                    leftOut_.emplace_back(&command, command.ElemCount);
                    command.ElemCount = 0;
                }
            }
        }
    }

    Seen::~Seen() {
        for (const auto& [command, count] : leftOut_)
            command->ElemCount = count;
        data_.CmdLists = lists_;
        data_.CmdListsCount = data_.CmdLists.Size;
    }
} // namespace Audience
