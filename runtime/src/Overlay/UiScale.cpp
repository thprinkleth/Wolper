#include "UiScale.h"

#include <cmath>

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
        bool settling = false;
    };

    Zoom g_zoom;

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
        if (g_zoom.window != window->ID || ImTrunc(g_zoom.position) != window->Pos) g_zoom = {window->ID, window->Pos};
        g_zoom.position += pointer * (1.0f / to - 1.0f / from);
        g_zoom.velocity = ImVec2(0.0f, 0.0f);
        g_zoom.settling = true;
        window->Pos = g_zoom.position;
    }

    // Once the size stops changing and nothing in the zoomed window is held,
    // a window that sticks out past the screen slides back: wholly onto it
    // when it fits, otherwise to its top-left corner, so the toolbar stays
    // in reach.
    void SettleOnScreen(ImGuiContext& context) {
        if (!g_zoom.settling) return;
        ImGuiWindow* window = ImGui::FindWindowByID(g_zoom.window);
        // Moved by the user, or gone.
        if (!window || ImTrunc(g_zoom.position) != window->Pos) {
            g_zoom.settling = false;
            return;
        }
        if (context.ActiveIdWindow && context.ActiveIdWindow->RootWindow == window) return;

        const ImVec2 display = context.IO.DisplaySize;
        const ImVec2 target(ImClamp(g_zoom.position.x, 0.0f, ImMax(0.0f, display.x - window->Size.x)), ImClamp(g_zoom.position.y, 0.0f, ImMax(0.0f, display.y - window->Size.y)));
        bool settled = OverlayMenuTheme::ReduceMotion();
        if (!settled) {
            OverlayMenuTheme::Spring(g_zoom.position.x, g_zoom.velocity.x, target.x, 0.32f);
            OverlayMenuTheme::Spring(g_zoom.position.y, g_zoom.velocity.y, target.y, 0.32f);
            settled = ImLengthSqr(target - g_zoom.position) < 0.25f && ImLengthSqr(g_zoom.velocity) < 16.0f;
        }
        if (settled) {
            g_zoom.position = target;
            g_zoom.settling = false;
        }
        window->Pos = g_zoom.position;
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
