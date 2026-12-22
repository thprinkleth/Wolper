#include "SetupSheet.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <unordered_map>

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_internal.h"
#include "src/Overlay/OverlayBackdrop.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiColor.h"
#include "src/Overlay/UiWidgets.h"

namespace {
    using namespace OverlayMenuTheme;
    using UiColor::ScaleAlpha;

    // Over the blur the menu still shows through a little; where the renderer
    // cannot blur, the dimming nearly covers it.
    constexpr ImU32 kDimOverBlur = IM_COL32(8, 8, 10, 120);
    constexpr ImU32 kDim = IM_COL32(8, 8, 10, 235);

    struct Sheet {
        float presence = 0.0f;
        // The content's height last frame, which centres the sheet.
        float height = 0.0f;
    };

    std::unordered_map<ImGuiID, Sheet> g_sheets;
    Sheet* g_current = nullptr;

    void DrawWrapped(ImFont* font, const float size, const ImU32 color, const char* text) {
        const float wrap = ImGui::GetContentRegionAvail().x;
        const ImVec2 position = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddText(font, size, ImVec2(std::floor(position.x), std::floor(position.y)), ImGui::GetColorU32(color), text, nullptr, wrap);
        ImGui::Dummy(ImVec2(wrap, font->CalcTextSizeA(size, FLT_MAX, wrap, text).y));
    }
} // namespace

namespace SetupSheet {
    bool Begin(const char* id, const bool open, const char* title, const float width) {
        if (UiWidgets::ReadingForSearch()) return false;
        ImGui::PushID(id);
        Sheet& sheet = g_sheets[ImGui::GetID("##sheet")];
        sheet.presence += ((open ? 1.0f : 0.0f) - sheet.presence) * UiColor::Clamp01(FrameDelta() * 12.0f);
        if (open && sheet.presence > 0.995f) sheet.presence = 1.0f;
        const bool shown = open || sheet.presence > 0.01f;

        // The page is a child of the menu window, which the sheet covers.
        const ImGuiWindow* menu = ImGui::GetCurrentWindow()->RootWindow;
        const ImVec2 minimum = menu->Pos;
        const ImVec2 maximum(menu->Pos.x + menu->Size.x, menu->Pos.y + menu->Size.y);
        if (shown && !ImGui::IsPopupOpen("##sheet")) ImGui::OpenPopup("##sheet");
        ImGui::SetNextWindowPos(minimum);
        ImGui::SetNextWindowSize(menu->Size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 0));
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse;
        const bool visible = ImGui::BeginPopupModal("##sheet", nullptr, flags);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        if (!visible) {
            ImGui::PopID();
            return false;
        }
        if (!shown) {
            sheet.presence = 0.0f;
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            ImGui::PopID();
            OverlayBackdrop::ReleaseBlur();
            return false;
        }

        g_current = &sheet;
        const float alpha = sheet.presence * ImGui::GetStyle().Alpha;
        const float rounding = Metrics::WindowRounding;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const bool blurred = OverlayBackdrop::DrawBlurred(draw, minimum, maximum, rounding, alpha);
        draw->AddRectFilled(minimum, maximum, ScaleAlpha(blurred ? kDimOverBlur : kDim, alpha), rounding);

        const float fontSize = ImGui::GetFontSize();
        const float sheetWidth = std::floor((std::min)(width, menu->Size.x - fontSize * 4.0f));
        // The sheet rises a little as it fades in.
        const float lift = ReduceMotion() ? 0.0f : (1.0f - sheet.presence) * 14.0f;
        const ImVec2 sheetMinimum(std::floor((minimum.x + maximum.x - sheetWidth) * 0.5f), std::floor((minimum.y + maximum.y - sheet.height) * 0.5f + lift));
        const ImVec2 sheetMaximum(sheetMinimum.x + sheetWidth, sheetMinimum.y + sheet.height);
        if (sheet.height > 0.0f) {
            UiWidgets::DrawShadow(draw, sheetMinimum, sheetMaximum, rounding, 0.55f * alpha);
            draw->AddRectFilled(sheetMinimum, sheetMaximum, ScaleAlpha(Palette::Popup, alpha), rounding);
            draw->AddRect(ImVec2(sheetMinimum.x + 0.5f, sheetMinimum.y + 0.5f), ImVec2(sheetMaximum.x - 0.5f, sheetMaximum.y - 0.5f), ScaleAlpha(Palette::Rim, alpha), rounding, 0, 1.0f);
        }

        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
        const float padding = std::round(fontSize * 1.5f);
        ImGui::SetCursorScreenPos(sheetMinimum);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padding, padding));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
        ImGui::BeginChild("##content", ImVec2(sheetWidth, 0.0f), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        DrawWrapped(StrongFont(), std::round(fontSize * 1.3f), Palette::Text, title);
        ImGui::Dummy(ImVec2(0.0f, std::round(fontSize * 0.7f)));
        return true;
    }

    void End() {
        const float height = ImGui::GetWindowSize().y;
        ImGui::EndChild();
        if (g_current) g_current->height = height;
        g_current = nullptr;
        ImGui::PopStyleVar();
        ImGui::EndPopup();
        ImGui::PopID();
    }
} // namespace SetupSheet
