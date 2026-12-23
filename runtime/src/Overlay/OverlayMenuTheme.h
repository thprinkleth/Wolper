#pragma once

#include "ext/imgui/imgui.h"

// Design rules for everything drawn with these tokens are in
// docs/overlay-ui.md: neutral grey surfaces that get lighter as they come
// forward, settings grouped into rounded lists, one accent for selection and
// the primary action, and motion that follows the gesture and settles without
// overshooting.
namespace OverlayMenuTheme {
    namespace Palette {
        extern ImU32 Accent;
        extern ImU32 AccentBright;
        extern ImU32 AccentSoft;
        // Text and glyphs drawn on an accent fill, picked for contrast.
        extern ImU32 OnAccent;

        // Surfaces are untinted greys, from the back of the window to the
        // front: the near-black sidebar and page, the grouped lists and cards
        // on the page, the controls inside those lists, and pop-ups.
        inline constexpr ImU32 SidebarBg = IM_COL32(10, 10, 12, 255);
        inline constexpr ImU32 WindowBg = IM_COL32(17, 17, 19, 255);
        inline constexpr ImU32 ContentBg = WindowBg;
        inline constexpr ImU32 BoxBg = IM_COL32(30, 30, 33, 255);
        inline constexpr ImU32 BoxHover = IM_COL32(39, 39, 43, 255);
        inline constexpr ImU32 Fill = IM_COL32(48, 48, 53, 255);
        inline constexpr ImU32 FillHover = IM_COL32(58, 58, 64, 255);
        // A pressed control and the chosen segment of a segmented control.
        inline constexpr ImU32 Raised = IM_COL32(84, 84, 91, 255);
        inline constexpr ImU32 Popup = IM_COL32(38, 38, 42, 255);
        // The lower edge of a keycap, which makes it read as a key.
        inline constexpr ImU32 KeyEdge = IM_COL32(16, 16, 18, 255);
        inline constexpr ImU32 Border = IM_COL32(46, 46, 51, 255);
        inline constexpr ImU32 BorderStrong = IM_COL32(84, 84, 92, 255);
        // The light edge around lists, cards, pop-ups, and the window, which
        // lifts them off the dark surface behind.
        inline constexpr ImU32 Rim = IM_COL32(255, 255, 255, 16);
        // Hairlines between the rows of a list.
        inline constexpr ImU32 Divider = IM_COL32(45, 45, 50, 255);
        inline constexpr ImU32 IconIdle = IM_COL32(190, 190, 196, 255);

        // Text and TextMuted clear WCAG AA (4.5:1) on every surface above;
        // TextFaint is for placeholders, units, and disabled content.
        inline constexpr ImU32 Text = IM_COL32(244, 244, 246, 255);
        inline constexpr ImU32 TextMuted = IM_COL32(156, 156, 164, 255);
        inline constexpr ImU32 TextFaint = IM_COL32(124, 124, 132, 255);

        // Semantic tones shared by every status, notice, and destructive
        // control.
        inline constexpr ImU32 Success = IM_COL32(64, 200, 100, 255);
        inline constexpr ImU32 Warning = IM_COL32(255, 166, 38, 255);
        inline constexpr ImU32 Danger = IM_COL32(255, 84, 74, 255);
        inline constexpr ImU32 Info = IM_COL32(64, 156, 255, 255);

        // Flat colours for things that differ in kind, not in state: one of a
        // few modes, or the parts of a whole. The same thing has the same
        // colour wherever it shows.
        namespace Hue {
            inline constexpr ImU32 Coral = IM_COL32(238, 109, 92, 255);
            inline constexpr ImU32 Orange = IM_COL32(240, 145, 63, 255);
            inline constexpr ImU32 Yellow = IM_COL32(232, 189, 66, 255);
            inline constexpr ImU32 Green = IM_COL32(95, 192, 108, 255);
            inline constexpr ImU32 Teal = IM_COL32(56, 185, 168, 255);
            inline constexpr ImU32 Sky = IM_COL32(79, 170, 236, 255);
            inline constexpr ImU32 Violet = IM_COL32(159, 136, 238, 255);
            inline constexpr ImU32 Pink = IM_COL32(229, 115, 168, 255);
            inline constexpr ImU32 Grey = IM_COL32(138, 138, 147, 255);
        } // namespace Hue

        // The colour of a party's players, the parties of a match numbered
        // from 1 with your team's first, the same on every list of players.
        constexpr ImU32 Party(int number) {
            constexpr ImU32 colors[] = {
                IM_COL32(108, 203, 255, 255), IM_COL32(236, 146, 84, 255), IM_COL32(190, 132, 255, 255), IM_COL32(82, 222, 178, 255), IM_COL32(255, 126, 191, 255), IM_COL32(130, 151, 255, 255),
            };
            return colors[static_cast<unsigned>(number - 1) % (sizeof(colors) / sizeof(*colors))];
        }
    } // namespace Palette

    namespace Metrics {
        // Larger surfaces get larger radii, so the window, its lists, and the
        // controls inside them nest concentrically.
        inline constexpr float WindowRounding = 12.0f;
        inline constexpr float CardRounding = 10.0f;
        inline constexpr float ControlRounding = 7.0f;
        inline constexpr float CardPadding = 16.0f;
        // Dependent options sit this far in from the option they depend on.
        inline constexpr float RevealIndent = 22.0f;
        // The menu keeps this much room under every page so its end can
        // scroll clear of the dock floating over the bottom of the window.
        // Cards that fill the height and scroll a list inside them stop
        // this far above the bottom.
        inline constexpr float PageBottomSpacing = 96.0f;
        // Height the dock takes at the bottom of the window, with its margin.
        inline constexpr float DockHeight = 76.0f;
    } // namespace Metrics

    // Faces in the host atlas. CommonImGuiInit loads the semibold body face
    // first, then bold.
    inline constexpr int kStrongFontIndex = 1;

    struct AccentPreset {
        const char* name;
        int r;
        int g;
        int b;
    };

    // Saved settings store the index, so keep the count at six. The first
    // entry is the Wolper cyan from the logo, toned down for large fills.
    inline constexpr AccentPreset kAccentPresets[] = {
        {"Wolper", 58, 196, 212}, {"Iris", 150, 136, 222}, {"Signal", 228, 82, 76}, {"Brass", 208, 164, 88}, {"Moss", 128, 176, 108}, {"Bone", 214, 208, 194},
    };

    void ApplyAccent(int index);
    // The menu's rounding, spacing and colours on ImGui's style, with this accent.
    void ApplyMenuStyle(int accent);

    // Bold face for titles, the main buttons, and anything that needs
    // emphasis inside body text. Falls back to the current font when the
    // host atlas has only one face.
    ImFont* StrongFont();

    float FrameDelta();
    // True while Windows' "Show animations" setting is off. Slides, glides,
    // and stretches then cut to their end; fades and colour changes stay.
    bool ReduceMotion();
    // Exponential ease toward the target. It never overshoots.
    float SmoothAnimation(ImGuiID id, float target, float speed);
    // SmoothAnimation for anything that moves, such as a sliding highlight.
    // It cuts straight to the target under ReduceMotion.
    float SlideAnimation(ImGuiID id, float target, float speed);
    // Rises from 0 to 1 once an element is drawn again after a frame without
    // it, so floating panels fade in instead of popping.
    float AppearAnimation(ImGuiID id, float speed = 18.0f);
    // Spring toward the target; `response` is roughly the time in seconds to
    // reach it. A damping ratio of 1 never overshoots; below 1 it bounces,
    // which suits only motion a gesture set off, such as a press. The caller
    // keeps `velocity`, so a target that changes mid-flight continues from
    // the current motion without a seam.
    void Spring(float& value, float& velocity, float target, float response, float dampingRatio = 1.0f);
    // Press feedback: a critically damped squash while held that settles
    // back to 1 without ringing.
    float InteractionScale(ImGuiID id, bool active);
    // Dependent options shown while `open` is set, indented under the option
    // they depend on. The group appears at full height and only fades in, so
    // nothing below it slides.
    bool BeginReveal(const char* strId, bool open);
    void EndReveal();
} // namespace OverlayMenuTheme
