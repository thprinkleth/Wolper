#include "OverlayMenuTheme.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <emscripten/emscripten.h>
#endif

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "src/Overlay/UiColor.h"
#include "src/Platform/Ticks.h"

namespace OverlayMenuTheme {
    namespace Palette {
        ImU32 Accent = IM_COL32(58, 196, 212, 255);
        ImU32 AccentBright = IM_COL32(117, 214, 225, 255);
        ImU32 AccentSoft = IM_COL32(58, 196, 212, 46);
        ImU32 OnAccent = IM_COL32(18, 18, 20, 255);
    } // namespace Palette

    namespace {
        constexpr int kMaxRevealDepth = 8;
        // Dark text for light accents; close to the sidebar so it reads as
        // part of the same family.
        constexpr ImU32 kDarkOnAccent = IM_COL32(18, 18, 20, 255);

        int g_revealDepth = 0;

        float Linearize(const int channel) {
            const float value = static_cast<float>(channel) / 255.0f;
            return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
        }

        float Luminance(const int r, const int g, const int b) {
            return 0.2126f * Linearize(r) + 0.7152f * Linearize(g) + 0.0722f * Linearize(b);
        }

        float Contrast(const float first, const float second) {
            return first > second ? (first + 0.05f) / (second + 0.05f) : (second + 0.05f) / (first + 0.05f);
        }
    } // namespace

    void ApplyAccent(int index) {
        if (index < 0 || index >= IM_ARRAYSIZE(kAccentPresets)) index = 0;
        const AccentPreset& preset = kAccentPresets[index];
        const int brightR = preset.r + (255 - preset.r) * 30 / 100;
        const int brightG = preset.g + (255 - preset.g) * 30 / 100;
        const int brightB = preset.b + (255 - preset.b) * 30 / 100;
        Palette::Accent = IM_COL32(preset.r, preset.g, preset.b, 255);
        Palette::AccentBright = IM_COL32(brightR, brightG, brightB, 255);
        Palette::AccentSoft = IM_COL32(preset.r, preset.g, preset.b, 46);

        const float accentLuminance = Luminance(preset.r, preset.g, preset.b);
        const float darkContrast = Contrast(accentLuminance, Luminance(18, 18, 20));
        const float lightContrast = Contrast(accentLuminance, 1.0f);
        Palette::OnAccent = darkContrast >= lightContrast ? kDarkOnAccent : IM_COL32(255, 255, 255, 255);

        ImGuiStyle& style = ImGui::GetStyle();
        const ImVec4 accent = ImGui::ColorConvertU32ToFloat4(Palette::Accent);
        const ImVec4 bright = ImGui::ColorConvertU32ToFloat4(Palette::AccentBright);
        style.Colors[ImGuiCol_CheckMark] = bright;
        style.Colors[ImGuiCol_SliderGrab] = accent;
        style.Colors[ImGuiCol_SliderGrabActive] = bright;
        style.Colors[ImGuiCol_Header] = ImVec4(accent.x, accent.y, accent.z, 0.22f);
        style.Colors[ImGuiCol_HeaderHovered] = ImVec4(accent.x, accent.y, accent.z, 0.30f);
        style.Colors[ImGuiCol_HeaderActive] = ImVec4(accent.x, accent.y, accent.z, 0.40f);
        style.Colors[ImGuiCol_SeparatorHovered] = accent;
        style.Colors[ImGuiCol_SeparatorActive] = bright;
        style.Colors[ImGuiCol_ScrollbarGrabActive] = accent;
        style.Colors[ImGuiCol_TabSelectedOverline] = accent;
        style.Colors[ImGuiCol_TextSelectedBg] = ImVec4(accent.x, accent.y, accent.z, 0.35f);
        style.Colors[ImGuiCol_TextLink] = bright;
        style.Colors[ImGuiCol_NavCursor] = accent;
        style.Colors[ImGuiCol_DragDropTarget] = accent;
        style.Colors[ImGuiCol_PlotHistogram] = accent;
        style.Colors[ImGuiCol_PlotHistogramHovered] = bright;
    }

    void ApplyMenuStyle(int accent) {
        ImGui::StyleColorsDark();
        ImGuiStyle& style = ImGui::GetStyle();

        style.WindowRounding = Metrics::WindowRounding;
        style.ChildRounding = Metrics::CardRounding;
        style.FrameRounding = Metrics::ControlRounding;
        style.PopupRounding = Metrics::CardRounding;
        style.ScrollbarRounding = 6.0f;
        style.GrabRounding = 6.0f;
        style.TabRounding = Metrics::ControlRounding;

        style.WindowBorderSize = 1.0f;
        style.ChildBorderSize = 0.0f;
        style.PopupBorderSize = 1.0f;
        style.FrameBorderSize = 0.0f;
        style.TabBorderSize = 0.0f;

        style.WindowPadding = ImVec2(16.0f, 14.0f);
        style.FramePadding = ImVec2(10.0f, 6.0f);
        style.ItemSpacing = ImVec2(10.0f, 8.0f);
        style.ItemInnerSpacing = ImVec2(8.0f, 6.0f);
        style.ScrollbarSize = 10.0f;
        style.GrabMinSize = 12.0f;
        style.WindowTitleAlign = ImVec2(0.0f, 0.5f);
        style.SelectableTextAlign = ImVec2(0.0f, 0.5f);

        const auto color = [](const ImU32 value) { return ImGui::ColorConvertU32ToFloat4(value); };
        const auto rgba = [](int r, int g, int b, int a) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f); };

        // Stock ImGui widgets follow the same surfaces as the Wolper widgets.
        // ApplyAccent adds the accent to selection, focus, and value marks.
        ImVec4* c = style.Colors;
        c[ImGuiCol_Text] = color(Palette::Text);
        c[ImGuiCol_TextDisabled] = color(Palette::TextFaint);
        c[ImGuiCol_WindowBg] = color(Palette::WindowBg);
        c[ImGuiCol_ChildBg] = rgba(0, 0, 0, 0);
        // Pop-ups and tooltips float above everything, so they are the lightest
        // surface. Windows and pop-ups get the light rim as their border.
        c[ImGuiCol_PopupBg] = color(Palette::Popup);
        c[ImGuiCol_Border] = color(Palette::Rim);
        c[ImGuiCol_BorderShadow] = rgba(0, 0, 0, 0);
        c[ImGuiCol_FrameBg] = color(Palette::Fill);
        c[ImGuiCol_FrameBgHovered] = color(Palette::FillHover);
        c[ImGuiCol_FrameBgActive] = color(Palette::FillHover);
        c[ImGuiCol_TitleBg] = color(Palette::SidebarBg);
        c[ImGuiCol_TitleBgActive] = color(Palette::SidebarBg);
        c[ImGuiCol_TitleBgCollapsed] = color(Palette::SidebarBg);
        c[ImGuiCol_MenuBarBg] = color(Palette::SidebarBg);
        c[ImGuiCol_ScrollbarBg] = rgba(0, 0, 0, 0);
        c[ImGuiCol_ScrollbarGrab] = color(Palette::Raised);
        c[ImGuiCol_ScrollbarGrabHovered] = color(Palette::BorderStrong);
        c[ImGuiCol_Button] = color(Palette::Fill);
        c[ImGuiCol_ButtonHovered] = color(Palette::FillHover);
        c[ImGuiCol_ButtonActive] = color(Palette::Raised);
        c[ImGuiCol_Separator] = color(Palette::Divider);
        // The menu draws its own corner grip.
        c[ImGuiCol_ResizeGrip] = rgba(0, 0, 0, 0);
        c[ImGuiCol_ResizeGripHovered] = rgba(0, 0, 0, 0);
        c[ImGuiCol_ResizeGripActive] = rgba(0, 0, 0, 0);
        c[ImGuiCol_Tab] = color(Palette::BoxBg);
        c[ImGuiCol_TabHovered] = color(Palette::FillHover);
        c[ImGuiCol_TabSelected] = color(Palette::Raised);
        c[ImGuiCol_TabDimmed] = color(Palette::BoxBg);
        c[ImGuiCol_TabDimmedSelected] = color(Palette::Fill);
        c[ImGuiCol_TabDimmedSelectedOverline] = rgba(0, 0, 0, 0);
        c[ImGuiCol_TableHeaderBg] = color(Palette::BoxBg);
        c[ImGuiCol_TableBorderStrong] = color(Palette::Border);
        c[ImGuiCol_TableBorderLight] = color(Palette::Divider);
        c[ImGuiCol_TableRowBg] = rgba(0, 0, 0, 0);
        c[ImGuiCol_TableRowBgAlt] = rgba(255, 255, 255, 7);
        c[ImGuiCol_PlotLines] = color(Palette::IconIdle);
        c[ImGuiCol_PlotLinesHovered] = color(Palette::Text);
        c[ImGuiCol_ModalWindowDimBg] = rgba(0, 0, 0, 140);

        ApplyAccent(accent);
    }

    ImFont* StrongFont() {
        const ImFontAtlas* atlas = ImGui::GetIO().Fonts;
        if (atlas && atlas->Fonts.Size > kStrongFontIndex) return atlas->Fonts[kStrongFontIndex];
        return ImGui::GetFont();
    }

    float FrameDelta() {
        const float delta = ImGui::GetIO().DeltaTime;
        if (delta < 0.0f) return 0.0f;
        return delta > 1.0f / 30.0f ? 1.0f / 30.0f : delta;
    }

    bool ReduceMotion() {
        // The setting rarely changes, so it is read every few seconds rather
        // than every frame.
        static std::uint64_t checkedAt = 0;
        static bool reduce = false;
        const std::uint64_t now = Platform::TickMs();
        if (checkedAt == 0 || now - checkedAt >= 3000) {
#ifdef _WIN32
            BOOL animations = TRUE;
            reduce = SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0) && !animations;
#else
            reduce = EM_ASM_INT({ return matchMedia('(prefers-reduced-motion: reduce)').matches ? 1 : 0; }) != 0;
#endif
            checkedAt = now;
        }
        return reduce;
    }

    float SmoothAnimation(const ImGuiID id, const float target, const float speed) {
        static std::unordered_map<ImGuiID, float> states;
        const auto [state, inserted] = states.try_emplace(id, target);
        if (inserted) return target;

        state->second += (target - state->second) * UiColor::Clamp01(speed * FrameDelta());
        return state->second;
    }

    float SlideAnimation(const ImGuiID id, const float target, const float speed) {
        const float value = SmoothAnimation(id, target, speed);
        return ReduceMotion() ? target : value;
    }

    float AppearAnimation(const ImGuiID id, const float speed) {
        struct Presence {
            int frame = -2;
            float value = 0.0f;
        };
        static std::unordered_map<ImGuiID, Presence> states;
        Presence& state = states[id];
        const int frame = ImGui::GetFrameCount();
        if (state.frame == frame) return state.value;

        if (state.frame != frame - 1) state.value = 0.0f;
        state.value += (1.0f - state.value) * UiColor::Clamp01(speed * FrameDelta());
        if (state.value > 0.995f) state.value = 1.0f;
        state.frame = frame;
        return state.value;
    }

    void Spring(float& value, float& velocity, const float target, const float response, const float dampingRatio) {
        // Closed-form steps, stable at any frame time.
        const float omega = 6.28318530718f / (std::max)(response, 0.01f);
        const float delta = FrameDelta();
        const float offset = value - target;
        if (dampingRatio < 1.0f) {
            const float ratio = (std::max)(dampingRatio, 0.05f);
            const float damped = omega * std::sqrt(1.0f - ratio * ratio);
            const float sine = (velocity + ratio * omega * offset) / damped;
            const float decay = std::exp(-ratio * omega * delta);
            const float cosine = std::cos(damped * delta);
            const float wave = std::sin(damped * delta);
            value = target + decay * (offset * cosine + sine * wave);
            velocity = decay * ((sine * damped - ratio * omega * offset) * cosine - (offset * damped + ratio * omega * sine) * wave);
            return;
        }
        const float drive = velocity + omega * offset;
        const float decay = std::exp(-omega * delta);
        value = target + (offset + drive * delta) * decay;
        velocity = (velocity - omega * drive * delta) * decay;
    }

    float InteractionScale(const ImGuiID id, const bool active) {
        static std::unordered_map<ImGuiID, ImVec2> springs;
        auto [iterator, inserted] = springs.try_emplace(id, 1.0f, 0.0f);
        ImVec2& spring = iterator->second;
        if (inserted) return 1.0f;

        // Damping equals 2 * sqrt(stiffness), so the value never passes 1.
        constexpr float stiffness = 420.0f;
        constexpr float damping = 41.0f;
        const float target = active ? 0.96f : 1.0f;
        const float delta = FrameDelta();
        spring.y += ((target - spring.x) * stiffness - spring.y * damping) * delta;
        spring.x += spring.y * delta;
        if (spring.x > 1.0f) {
            spring.x = 1.0f;
            spring.y = 0.0f;
        }
        return spring.x;
    }

    bool BeginReveal(const char* strId, const bool open) {
        if (g_revealDepth >= kMaxRevealDepth) return false;

        ImGui::PushID(strId);
        // Tracked while closed too, so reopening starts the fade from zero.
        const float fade = SmoothAnimation(ImGui::GetID("##reveal"), open ? 1.0f : 0.0f, 14.0f);
        if (!open) {
            ImGui::PopID();
            return false;
        }

        ++g_revealDepth;
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * fade);
        ImGui::Indent(Metrics::RevealIndent);
        return true;
    }

    void EndReveal() {
        --g_revealDepth;
        ImGui::Unindent(Metrics::RevealIndent);
        ImGui::PopStyleVar();
        ImGui::PopID();
    }
} // namespace OverlayMenuTheme
