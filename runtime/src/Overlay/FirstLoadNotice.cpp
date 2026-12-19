#include "FirstLoadNotice.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string>

#include "ext/imgui/imgui.h"
#include "src/Hooks/HookRuntime.h"
#include "src/Input/InputBinding.h"
#include "src/Overlay/MenuLogo.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiColor.h"
#include "src/Overlay/UiWidgets.h"
#include "src/Settings/Settings.h"
#include "src/State/OverlayState.h"

namespace {
    using namespace OverlayMenuTheme;
    using UiColor::ScaleAlpha;

    // The game's first frames are often its start-up videos, so the notice
    // waits a little before it counts.
    constexpr float kDelaySeconds = 3.0f;
    constexpr float kVisibleSeconds = 12.0f;
    constexpr float kFadeInSeconds = 0.4f;
    constexpr float kFadeOutSeconds = 0.6f;

    float g_foregroundSeconds = 0.0f;

    void Finish() {
        overlayState.firstLoadNoticeShown = true;
        SaveSettings();
    }
} // namespace

namespace FirstLoadNotice {
    bool Pending() {
        return !overlayState.firstLoadNoticeShown;
    }

    void Render(const bool menuOpen) {
        if (overlayState.firstLoadNoticeShown) return;
        if (menuOpen) {
            Finish();
            return;
        }
        if (!HookRuntime::window || GetForegroundWindow() != HookRuntime::window) return;
        g_foregroundSeconds += FrameDelta();
        const float shown = g_foregroundSeconds - kDelaySeconds;
        if (shown <= 0.0f) return;
        if (shown >= kVisibleSeconds) {
            Finish();
            return;
        }
        const float alpha = (std::min)(UiColor::Clamp01(shown / kFadeInSeconds), UiColor::Clamp01((kVisibleSeconds - shown) / kFadeOutSeconds));

        const float fontSize = ImGui::GetFontSize();
        ImFont* strong = StrongFont();
        const std::string key = InputBinding::Name(overlayKeybinds.menuToggle);
        const std::string hint = "Press " + key + " to open the menu.";
        constexpr const char* title = "Wolper is running";
        const float hintSize = std::round(fontSize * 0.9f);
        const float textWidth = (std::max)(strong->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, title).x, ImGui::GetFont()->CalcTextSizeA(hintSize, FLT_MAX, 0.0f, hint.c_str()).x);
        const float textHeight = fontSize + 2.0f + hintSize;

        int logoWidth = 0;
        int logoHeight = 0;
        const ImTextureID logo = MenuLogo::Get(&logoWidth, &logoHeight);
        const bool hasLogo = logo != ImTextureID_Invalid && logoWidth > 0 && logoHeight > 0;
        const float logoHeightDrawn = std::round(textHeight);
        const float logoWidthDrawn = hasLogo ? std::round(logoHeightDrawn * static_cast<float>(logoWidth) / static_cast<float>(logoHeight)) : 0.0f;
        const float gap = hasLogo ? std::round(fontSize * 0.7f) : 0.0f;

        const ImVec2 padding(std::round(fontSize * 1.1f), std::round(fontSize * 0.8f));
        const ImVec2 size(std::round(padding.x * 2.0f + logoWidthDrawn + gap + textWidth), std::round(padding.y * 2.0f + textHeight));
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        // Rises into place as it fades in.
        const float lift = ReduceMotion() ? 0.0f : (1.0f - UiColor::Clamp01(shown / kFadeInSeconds)) * 10.0f;
        ImGui::SetNextWindowPos(ImVec2(std::floor((display.x - size.x) * 0.5f), std::round(display.y * 0.06f) - lift));
        ImGui::SetNextWindowSize(size);
        UiWidgets::PushHudStyle(nullptr, 0.96f, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * alpha);
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
        if (ImGui::Begin("##WolperFirstLoadNotice", nullptr, flags)) {
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const ImVec2 origin = ImGui::GetWindowPos();
            const float faded = ImGui::GetStyle().Alpha;
            float x = origin.x + padding.x;
            const float top = origin.y + padding.y;
            if (hasLogo) {
                draw->AddImage(logo, ImVec2(x, top), ImVec2(x + logoWidthDrawn, top + logoHeightDrawn), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), ScaleAlpha(IM_COL32_WHITE, faded));
                x += logoWidthDrawn + gap;
            }
            draw->AddText(strong, fontSize, ImVec2(x, top), ScaleAlpha(Palette::Text, faded), title);
            draw->AddText(ImGui::GetFont(), hintSize, ImVec2(x, top + fontSize + 2.0f), ScaleAlpha(Palette::TextMuted, faded), hint.c_str());
        }
        ImGui::End();
        ImGui::PopStyleVar();
        UiWidgets::PopHudStyle();
    }
} // namespace FirstLoadNotice
