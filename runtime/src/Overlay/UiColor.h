#pragma once

#include "ext/imgui/imgui.h"

namespace UiColor {
    inline float Clamp01(const float value) {
        return value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
    }

    constexpr ImU32 WithAlpha(const ImU32 color, const unsigned alpha) {
        return (color & ~IM_COL32_A_MASK) | (alpha > 255u ? IM_COL32_A_MASK : alpha << IM_COL32_A_SHIFT);
    }

    inline ImU32 ScaleAlpha(const ImU32 color, const float factor) {
        if (factor >= 1.0f) return color;
        const unsigned alpha = (color & IM_COL32_A_MASK) >> IM_COL32_A_SHIFT;
        return WithAlpha(color, static_cast<unsigned>(static_cast<float>(alpha) * Clamp01(factor)));
    }

    inline ImU32 Lerp(const ImU32 first, const ImU32 second, const float amount) {
        const float blend = Clamp01(amount);
        const ImVec4 from = ImGui::ColorConvertU32ToFloat4(first);
        const ImVec4 to = ImGui::ColorConvertU32ToFloat4(second);
        return ImGui::ColorConvertFloat4ToU32(ImVec4(from.x + (to.x - from.x) * blend, from.y + (to.y - from.y) * blend, from.z + (to.z - from.z) * blend, from.w + (to.w - from.w) * blend));
    }
} // namespace UiColor
