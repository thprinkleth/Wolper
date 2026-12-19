#pragma once

#include "ext/imgui/imgui.h"

// The look panels over the game share with the scoreboard: a dark slab with
// darker bands for its header and footer, rows tinted by team, tracked capital
// labels, and numbers coloured by what they count. Every piece draws into the
// current window's draw list at absolute screen positions.
namespace HudCard {
    inline constexpr ImU32 Ally = IM_COL32(69, 158, 255, 255);
    inline constexpr ImU32 Enemy = IM_COL32(255, 87, 102, 255);
    inline constexpr ImU32 Kills = IM_COL32(120, 220, 140, 255);
    inline constexpr ImU32 Deaths = IM_COL32(255, 120, 130, 255);
    inline constexpr ImU32 Assists = IM_COL32(120, 190, 255, 255);
    inline constexpr ImU32 Damage = IM_COL32(255, 156, 112, 255);
    inline constexpr ImU32 Shielding = IM_COL32(122, 202, 236, 255);
    inline constexpr ImU32 Healing = IM_COL32(126, 222, 148, 255);
    inline constexpr ImU32 Win = IM_COL32(118, 220, 140, 255);
    inline constexpr ImU32 Loss = IM_COL32(255, 120, 130, 255);

    // The slab's surfaces as red, green, blue shares, which the scoreboard's
    // own colours start from.
    inline constexpr float PanelRgb[3] = {0.098f, 0.114f, 0.169f};
    inline constexpr float BandRgb[3] = {0.071f, 0.082f, 0.125f};
    inline constexpr float RowRgb[3] = {0.118f, 0.137f, 0.204f};

    struct Palette {
        ImU32 panel = 0;
        ImU32 band = 0;
        ImU32 rowEven = 0;
        ImU32 rowOdd = 0;
        ImU32 hairline = 0;
        ImU32 border = 0;
        ImU32 slot = 0;
        ImU32 text = 0;
        ImU32 textMuted = 0;
        ImU32 textFaint = 0;
    };

    // The surfaces at `opacity`; text stays solid.
    Palette DefaultPalette(float opacity);

    float TextWidth(ImFont* font, float size, const char* text);
    void PutText(ImFont* font, float size, const ImVec2& position, ImU32 color, const char* text);
    void CenteredText(ImFont* font, float size, float left, float width, float centerY, ImU32 color, const char* text);
    // Letters set apart by `tracking` times the size, for capital labels.
    float TrackedWidth(ImFont* font, float size, float tracking, const char* text);
    void TrackedText(ImDrawList* draw, ImFont* font, float size, float tracking, ImVec2 position, ImU32 color, const char* text);
    // Tracked text turned to read upwards, centred on a point.
    void VerticalLabel(ImDrawList* draw, ImFont* font, float size, const ImVec2& center, ImU32 color, const char* text, float tracking);
    // A rounded label; returns its right edge.
    float Chip(float x, float centerY, const char* label, ImU32 textColor, ImU32 fill, float scale);
    float ChipWidth(const char* label, float scale);
    // One row's fill, tinted towards a team colour where `accent` is not zero,
    // with a hairline along its top.
    void RowBackground(const Palette& palette, const ImVec2& minimum, const ImVec2& maximum, int rowIndex, ImU32 accent, float tint = 0.22f, bool topHairline = true);
    // The strip down a team's left edge with its name reading upwards.
    void TeamRail(const ImVec2& minimum, const ImVec2& maximum, ImU32 accent, const char* label, float scale, float rounding = 0.0f, ImDrawFlags corners = ImDrawFlags_RoundCornersNone);
} // namespace HudCard
