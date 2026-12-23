#include "OverlayPlacement.h"

#include <algorithm>

#include "src/Game/GameContext.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiWidgets.h"
#include "src/Runtime/ProductExtension.h"
#include "src/State/OverlayState.h"

namespace OverlayPlacement {
    namespace {
        namespace Metrics = OverlayMenuTheme::Metrics;

        // Space between a panel and the screen edge, and between a panel and
        // its bar.
        constexpr float kMargin = 9.0f;
        constexpr float kBarGap = 10.0f;

        // A panel larger than the screen keeps its top or left edge visible.
        float ClampAxis(const float center, const float halfSize, const float minimum, const float maximum) {
            return (std::max)(minimum + halfSize, (std::min)(center, maximum - halfSize));
        }
    } // namespace

    ImVec2 Center(const Spot spot, const ImVec2 size) {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const ImVec2 origin = viewport->WorkPos;
        const ImVec2 extent = viewport->WorkSize;
        return ImVec2(ClampAxis(origin.x + spot.x * extent.x, size.x * 0.5f, origin.x + kMargin, origin.x + extent.x - kMargin), ClampAxis(origin.y + spot.y * extent.y, size.y * 0.5f, origin.y + kMargin, origin.y + extent.y - kMargin));
    }

    Spot SpotAt(const ImVec2 center) {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const float x = (center.x - viewport->WorkPos.x) / (std::max)(viewport->WorkSize.x, 1.0f);
        const float y = (center.y - viewport->WorkPos.y) / (std::max)(viewport->WorkSize.y, 1.0f);
        return {std::clamp(x, 0.0f, 1.0f), std::clamp(y, 0.0f, 1.0f)};
    }

    void Mover::Begin() {
        menuClosed_ = false;
        dragging_ = false;
        active_.store(true, std::memory_order_release);
    }

    bool Mover::IsActive() const {
        return active_.load(std::memory_order_acquire);
    }

    MoveEnd Mover::Update(const ImVec2 panelMin, const ImVec2 panelMax, Spot& spot, const Spot* original) {
        if (!IsActive()) return MoveEnd::None;
        // A companion module learns that the menu closed a frame late, so only
        // an opening after the close ends the move.
        if (overlayState.menuOpen.load(std::memory_order_acquire)) {
            if (!menuClosed_) return MoveEnd::None;
            End();
            return MoveEnd::Done;
        }
        menuClosed_ = true;

        ImGuiIO& io = ImGui::GetIO();
        if (GameContext::isInGame.load(std::memory_order_acquire)) io.MouseDrawCursor = true;

        // The panel takes no input, so a press over it that no window claims
        // starts a drag. The panel keeps the point it was grabbed at.
        const ImVec2 center((panelMin.x + panelMax.x) * 0.5f, (panelMin.y + panelMax.y) * 0.5f);
        const bool hovered = ImGui::IsMouseHoveringRect(panelMin, panelMax, false) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow);
        if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            dragging_ = true;
            grabOffset_ = ImVec2(io.MousePos.x - center.x, io.MousePos.y - center.y);
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) dragging_ = false;
        if (dragging_) spot = SpotAt(ImVec2(io.MousePos.x - grabOffset_.x, io.MousePos.y - grabOffset_.y));
        if (hovered || dragging_) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);

        constexpr float outset = 4.0f;
        const ImVec2 outlineMin(panelMin.x - outset, panelMin.y - outset);
        const ImVec2 outlineMax(panelMax.x + outset, panelMax.y + outset);
        ImGui::GetForegroundDrawList()->AddRect(outlineMin, outlineMax, ImGui::GetColorU32(ImGuiCol_SliderGrab), Metrics::WindowRounding + outset, 0, hovered || dragging_ ? 2.0f : 1.0f);

        const MoveEnd end = DrawBar(panelMin, panelMax, spot, original);
        if (end != MoveEnd::None) {
            End();
            ProductExtension::ReopenMenu();
        }
        return end;
    }

    void Mover::End() {
        dragging_ = false;
        active_.store(false, std::memory_order_release);
        ended_.store(true, std::memory_order_release);
    }

    bool Mover::ConsumeEnded() {
        return ended_.exchange(false, std::memory_order_acq_rel);
    }

    MoveEnd Mover::DrawBar(const ImVec2 panelMin, const ImVec2 panelMax, Spot& spot, const Spot* original) {
        // Below the panel, above it where the screen ends first, and over its
        // lower edge when neither fits. The previous frame's size places it.
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        const float top = viewport->WorkPos.y + kMargin;
        const float bottom = viewport->WorkPos.y + viewport->WorkSize.y - kMargin;
        float y = panelMax.y + kBarGap;
        if (y + barSize_.y > bottom) y = panelMin.y - kBarGap - barSize_.y;
        if (y < top) y = bottom - barSize_.y;
        const float x = ClampAxis((panelMin.x + panelMax.x) * 0.5f, barSize_.x * 0.5f, viewport->WorkPos.x + kMargin, viewport->WorkPos.x + viewport->WorkSize.x - kMargin);
        ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Always, ImVec2(0.5f, 0.0f));

        UiWidgets::PushHudStyle("WolperPanelMoveBar", 1.0f, ImVec2(12.0f, 8.0f));

        MoveEnd end = MoveEnd::None;
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize;
        if (ImGui::Begin("##WolperPanelMoveBar", nullptr, flags)) {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Drag to move");
            ImGui::SameLine(0.0f, 16.0f);
            // Resetting keeps the move going, so Cancel still undoes it.
            if (original) {
                if (UiWidgets::Button("Reset to original")) spot = *original;
                ImGui::SameLine();
            }
            if (UiWidgets::Button("Cancel")) end = MoveEnd::Cancelled;
            ImGui::SameLine();
            if (UiWidgets::Button("Done", ImVec2(0.0f, 0.0f), UiWidgets::ButtonKind::Primary)) end = MoveEnd::Done;
            barSize_ = ImGui::GetWindowSize();
        }
        ImGui::End();
        UiWidgets::PopHudStyle();
        return end;
    }
} // namespace OverlayPlacement
