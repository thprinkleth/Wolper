#include "HudCard.h"

#include <cfloat>
#include <cmath>

#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiColor.h"

namespace {
    constexpr float kChipFontSize = 11.0f;
    constexpr float kChipHeight = 17.0f;
    constexpr float kChipPadding = 6.0f;
    constexpr float kRailFontSize = 11.5f;
    constexpr float kRailTracking = 0.26f;

    ImU32 Rgb(const float (&rgb)[3], const float alpha) {
        return ImGui::ColorConvertFloat4ToU32(ImVec4(rgb[0], rgb[1], rgb[2], alpha));
    }
} // namespace

namespace HudCard {
    Palette DefaultPalette(const float opacity) {
        const float alpha = UiColor::Clamp01(opacity);
        Palette palette;
        palette.panel = Rgb(PanelRgb, alpha);
        palette.band = UiColor::WithAlpha(UiColor::Lerp(Rgb(BandRgb, 1.0f), IM_COL32(8, 10, 16, 255), 0.25f), static_cast<unsigned>(alpha * 255.0f));
        const ImU32 row = Rgb(RowRgb, 1.0f);
        palette.rowEven = UiColor::WithAlpha(row, static_cast<unsigned>(alpha * 0.92f * 255.0f));
        palette.rowOdd = UiColor::WithAlpha(UiColor::Lerp(row, Rgb(PanelRgb, 1.0f), 0.55f), static_cast<unsigned>(alpha * 0.92f * 255.0f));
        palette.hairline = IM_COL32(255, 255, 255, static_cast<unsigned>(16.0f * (0.4f + 0.6f * alpha)));
        palette.border = IM_COL32(255, 255, 255, static_cast<unsigned>(26.0f * (0.4f + 0.6f * alpha)));
        palette.slot = IM_COL32(10, 13, 22, static_cast<unsigned>(165.0f * (0.5f + 0.5f * alpha)));
        palette.text = IM_COL32(238, 241, 248, 255);
        palette.textMuted = IM_COL32(142, 150, 171, 255);
        palette.textFaint = IM_COL32(100, 108, 128, 255);
        return palette;
    }

    float TextWidth(ImFont* font, const float size, const char* text) {
        return font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x;
    }

    void PutText(ImFont* font, const float size, const ImVec2& position, const ImU32 color, const char* text) {
        ImGui::GetWindowDrawList()->AddText(font, size, ImVec2(std::round(position.x), std::round(position.y)), color, text);
    }

    void CenteredText(ImFont* font, const float size, const float left, const float width, const float centerY, const ImU32 color, const char* text) {
        PutText(font, size, ImVec2(left + (width - TextWidth(font, size, text)) * 0.5f, centerY - size * 0.5f), color, text);
    }

    float TrackedWidth(ImFont* font, const float size, const float tracking, const char* text) {
        float width = 0.0f;
        for (const char* character = text; *character; ++character) {
            width += font->CalcTextSizeA(size, FLT_MAX, 0.0f, character, character + 1).x + size * tracking;
        }
        return text[0] ? width - size * tracking : 0.0f;
    }

    void TrackedText(ImDrawList* draw, ImFont* font, const float size, const float tracking, ImVec2 position, const ImU32 color, const char* text) {
        for (const char* character = text; *character; ++character) {
            draw->AddText(font, size, position, color, character, character + 1);
            position.x += font->CalcTextSizeA(size, FLT_MAX, 0.0f, character, character + 1).x + size * tracking;
        }
    }

    void VerticalLabel(ImDrawList* draw, ImFont* font, const float size, const ImVec2& center, const ImU32 color, const char* text, const float tracking) {
        const int firstVertex = draw->VtxBuffer.Size;
        draw->PushClipRectFullScreen();
        TrackedText(draw, font, size, tracking, ImVec2(center.x - TrackedWidth(font, size, tracking, text) * 0.5f, center.y - size * 0.5f), color, text);
        draw->PopClipRect();
        for (int index = firstVertex; index < draw->VtxBuffer.Size; ++index) {
            ImVec2& position = draw->VtxBuffer[index].pos;
            position = ImVec2(center.x + (position.y - center.y), center.y - (position.x - center.x));
        }
    }

    float ChipWidth(const char* label, const float scale) {
        return TextWidth(OverlayMenuTheme::StrongFont(), kChipFontSize * scale, label) + kChipPadding * scale * 2.0f;
    }

    float Chip(const float x, const float centerY, const char* label, const ImU32 textColor, const ImU32 fill, const float scale) {
        ImFont* font = OverlayMenuTheme::StrongFont();
        const float size = kChipFontSize * scale;
        const float height = kChipHeight * scale;
        const ImVec2 minimum(x, centerY - height * 0.5f);
        const ImVec2 maximum(x + ChipWidth(label, scale), centerY + height * 0.5f);
        ImGui::GetWindowDrawList()->AddRectFilled(minimum, maximum, fill, 5.0f * scale);
        PutText(font, size, ImVec2(minimum.x + kChipPadding * scale, centerY - size * 0.5f), textColor, label);
        return maximum.x;
    }

    void RowBackground(const Palette& palette, const ImVec2& minimum, const ImVec2& maximum, const int rowIndex, const ImU32 accent, const float tint, const bool topHairline) {
        ImU32 fill = (rowIndex & 1) ? palette.rowOdd : palette.rowEven;
        if (accent) fill = UiColor::Lerp(fill, accent, tint);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(minimum, maximum, fill);
        if (topHairline) draw->AddLine(minimum, ImVec2(maximum.x, minimum.y), palette.hairline, 1.0f);
    }

    void TeamRail(const ImVec2& minimum, const ImVec2& maximum, const ImU32 accent, const char* label, const float scale, const float rounding, const ImDrawFlags corners) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(minimum, maximum, UiColor::WithAlpha(accent, 34u), rounding, corners);
        draw->AddLine(ImVec2(maximum.x - 1.0f, minimum.y), ImVec2(maximum.x - 1.0f, maximum.y), UiColor::WithAlpha(accent, 95u), 1.0f);
        ImFont* strong = OverlayMenuTheme::StrongFont();
        const float size = kRailFontSize * scale;
        // A rail too short for its name stays a plain strip.
        if (TrackedWidth(strong, size, kRailTracking, label) > maximum.y - minimum.y - 8.0f * scale) return;
        VerticalLabel(draw, strong, size, ImVec2((minimum.x + maximum.x) * 0.5f, (minimum.y + maximum.y) * 0.5f), accent, label, kRailTracking);
    }
} // namespace HudCard
