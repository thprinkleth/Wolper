#include "UiScale.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_internal.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/State/OverlayState.h"

namespace {
    // The size the last frame was drawn at.
    float g_appliedScale = 0.0f;
    // Pointer events arrive in screen pixels and are converted once. ImGui
    // can hold an event back for a later frame, already converted.
    ImU32 g_nextUnconvertedEvent = 0;

    // The window zoomed about the pointer. Its position is kept before ImGui
    // rounds it, so the rounding does not add up while the size changes.
    struct Zoom {
        ImGuiID window = 0;
        ImVec2 position;
        ImVec2 velocity;
        // The size it has, and the one it goes back to once the screen has room for it again.
        ImVec2 size;
        ImVec2 sizeVelocity;
        ImVec2 wantedSize;
        bool settling = false;
        bool justZoomed = false;
    };

    Zoom g_zoom;

    // A window's smallest size can depend on the screen's size in interface
    // units, so the first frame after a zoom may have grown it.
    void TakeSmallestSize(const ImGuiWindow& window) {
        if (std::exchange(g_zoom.justZoomed, false)) g_zoom.size = window.SizeFull;
    }

    void ZoomAboutPointer(ImGuiContext& context, const float from, const float to) {
        ImGuiIO& io = context.IO;
        // Before NewFrame the input trail and the framebuffer scale still
        // describe the last frame.
        ImVec2 pointer;
        if (!UiScale::PointerMove(pointer)) {
            if (!ImGui::IsMousePosValid(&io.MousePos)) return;
            pointer = io.MousePos * from;
        }
        // ImGui keeps the pointer in interface units; without this, a pointer
        // that does not move would land elsewhere in the new size.
        io.MousePos = io.MousePosPrev = ImFloor(pointer / to);

        ImGuiWindow* window = context.ActiveIdWindow ? context.ActiveIdWindow : context.HoveredWindow;
        if (!window) return;
        window = window->RootWindow;
        if (g_zoom.window != window->ID) g_zoom = {window->ID};
        TakeSmallestSize(*window);
        if (ImTrunc(g_zoom.position) != window->Pos) g_zoom.position = window->Pos;
        if (ImTrunc(g_zoom.size) != window->SizeFull) g_zoom.size = g_zoom.wantedSize = window->SizeFull;
        g_zoom.position += pointer * (1.0f / to - 1.0f / from);
        g_zoom.velocity = g_zoom.sizeVelocity = ImVec2(0.0f, 0.0f);
        g_zoom.settling = g_zoom.justZoomed = true;
        window->Pos = g_zoom.position;
    }

    // Moves `value` a step towards `target`. Returns whether it has arrived.
    bool SpringTowards(ImVec2& value, ImVec2& velocity, const ImVec2& target) {
        bool arrived = OverlayMenuTheme::ReduceMotion();
        if (!arrived) {
            OverlayMenuTheme::Spring(value.x, velocity.x, target.x, 0.32f);
            OverlayMenuTheme::Spring(value.y, velocity.y, target.y, 0.32f);
            arrived = ImLengthSqr(target - value) < 0.25f && ImLengthSqr(velocity) < 16.0f;
        }
        if (arrived) value = target;
        return arrived;
    }

    // Once the size stops changing and nothing in the zoomed window is held,
    // a window that sticks out past the screen slides back onto it and
    // shrinks as far as it has to, so its edges stay in reach.
    void SettleOnScreen(ImGuiContext& context) {
        if (!g_zoom.settling) return;
        ImGuiWindow* window = ImGui::FindWindowByID(g_zoom.window);
        if (window) TakeSmallestSize(*window);
        // Moved or resized by the user, or gone.
        if (!window || ImTrunc(g_zoom.position) != window->Pos || ImTrunc(g_zoom.size) != window->SizeFull) {
            g_zoom.settling = false;
            return;
        }
        if (context.ActiveIdWindow && context.ActiveIdWindow->RootWindow == window) return;

        ImVec2 position = g_zoom.position;
        ImVec2 size = g_zoom.wantedSize;
        UiScale::FitToScreen(position, size);
        const bool placed = SpringTowards(g_zoom.position, g_zoom.velocity, position);
        const bool sized = SpringTowards(g_zoom.size, g_zoom.sizeVelocity, size);
        g_zoom.settling = !placed || !sized;
        window->Pos = g_zoom.position;
        ImGui::SetWindowSize(window, g_zoom.size);
    }
} // namespace

namespace UiScale {
    float Clamp(const float scale) {
        if (scale >= kMaximum) return kMaximum;
        if (scale >= kMinimum) return scale;
        if (scale > 0.0f) return kMinimum;
        return kDefault;
    }

    float Current() {
        return Clamp(overlayState.uiScale);
    }

    void FitToScreen(ImVec2& position, ImVec2& size) {
        constexpr float Margin = 16.0f;
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        for (std::size_t axis = 0; axis < 2; ++axis) {
            const float room = display[axis] - Margin * 2.0f;
            if (size[axis] > room) {
                size[axis] = (std::max)(1.0f, room);
                position[axis] = Margin;
            } else {
                position[axis] = std::clamp(position[axis], 0.0f, display[axis] - size[axis]);
            }
        }
    }

    void ApplyToFrame() {
        ImGuiContext* context = ImGui::GetCurrentContext();
        if (!context) return;

        ImGuiIO& io = context->IO;
        const float scale = Current();
        const bool resized = g_appliedScale > 0.0f && scale != g_appliedScale;
        if (resized) ZoomAboutPointer(*context, g_appliedScale, scale);
        g_appliedScale = scale;

        io.DisplayFramebufferScale = ImVec2(scale, scale);
        if (scale != kDefault && io.DisplaySize.x > 0.0f && io.DisplaySize.y > 0.0f) {
            io.DisplaySize = ImVec2(io.DisplaySize.x / scale, io.DisplaySize.y / scale);
            for (ImGuiInputEvent& event : context->InputEventsQueue) {
                if (event.EventId < g_nextUnconvertedEvent || event.Type != ImGuiInputEventType_MousePos) continue;
                const ImVec2 position(event.MousePos.PosX, event.MousePos.PosY);
                if (!ImGui::IsMousePosValid(&position)) continue;
                event.MousePos.PosX /= scale;
                event.MousePos.PosY /= scale;
            }
            if (!context->InputEventsQueue.empty()) g_nextUnconvertedEvent = context->InputEventsQueue.back().EventId + 1;
        }
        if (!resized) SettleOnScreen(*context);
    }

    bool PointerMove(ImVec2& pixels) {
        ImGuiContext* context = ImGui::GetCurrentContext();
        if (!context) return false;

        const ImGuiInputEvent* latest = nullptr;
        for (const ImGuiInputEvent& event : context->InputEventsTrail) {
            if (event.Type == ImGuiInputEventType_MousePos) latest = &event;
        }
        if (!latest) return false;
        const ImVec2 position(latest->MousePos.PosX, latest->MousePos.PosY);
        if (!ImGui::IsMousePosValid(&position)) return false;
        // The platform reports whole pixels.
        const float scale = context->IO.DisplayFramebufferScale.x;
        pixels = ImVec2(std::round(position.x * scale), std::round(position.y * scale));
        return true;
    }
} // namespace UiScale
