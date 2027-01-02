#include "OverlayMenu.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <filesystem>
#include <optional>

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_internal.h"
#include "src/Input/InputBinding.h"
#include "src/Overlay/Audience.h"
#include "src/Overlay/FirstLoadNotice.h"
#include "src/Overlay/MenuLogo.h"
#include "src/Overlay/MenuSearch.h"
#include "src/Overlay/OverlayMenuSections.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiColor.h"
#include "src/Overlay/UiFeedback.h"
#include "src/Overlay/UiScale.h"
#include "src/Overlay/UiWidgets.h"
#include "src/Runtime/BuildConfig.h"
#include "src/Runtime/ProductExtension.h"
#include "src/Game/GameContext.h"
#include "src/State/OverlayState.h"
#include "src/State/StreamerMode.h"

namespace {
    using namespace OverlayMenuTheme;
    using namespace OverlayMenuSections;
    using UiColor::ScaleAlpha;

    // The toolbar runs along the top of the window: the brand, the page's
    // name once its title scrolls away, and the zoom and close buttons.
    constexpr float kToolbarHeight = 52.0f;
    constexpr float kToolbarButtonSize = 28.0f;
    constexpr float kPageMargin = 34.0f;
    // On wide windows the page keeps a readable width and centres.
    constexpr float kMaximumPageWidth = 1120.0f;
    // A page that lays out in columns shows in a window of the screen's shape.
    constexpr float kWidePageMargin = 20.0f;
    constexpr float kMaximumWidePageWidth = 1880.0f;
    constexpr ImVec2 kWidePageMenuSize(1600.0f, 900.0f);
    // Wide enough for two-column product pages and the full dock.
    constexpr ImVec2 kMinimumMenuSize(900.0f, 620.0f);
    // The corner grip's square, measured from the window's corner.
    constexpr float kResizeGripSize = 22.0f;

    // No page until the menu first opens, which then shows the dock's first.
    constexpr int kNoSection = -1;
    int g_activeMenuSection = kNoSection;

    // Opacity of the whole menu. It rises while the menu opens and falls after
    // it closes, and reopening halfway continues from the current value.
    float g_menuPresence = 0.0f;

    // A new page fades in while rising a short way, up from the dock it was
    // chosen in.
    struct PageTransition {
        int section = -1;
        float progress = 1.0f;
    };

    PageTransition g_pageTransition;
    // How far the page is scrolled, for the toolbar title.
    float g_pageScroll = 0.0f;
    // The page drew its own toolbar title, so the toolbar leaves out the name.
    bool g_pageDrawsToolbarTitle = false;

    // The zoom button glides the menu between the size it had and most of the
    // screen. While gliding, the window's rectangle (x, y, width, height)
    // follows springs.
    struct MenuZoom {
        bool hasRestore = false;
        ImVec2 restorePosition;
        ImVec2 restoreSize;
        bool gliding = false;
        float rect[4] = {};
        float velocity[4] = {};
        float target[4] = {};
    };

    MenuZoom g_zoom;

    // While a wide page shows, the size the menu goes back to when it is left
    // and the size the player gave the wide menu.
    struct WideMenu {
        bool active = false;
        ImVec2 restorePosition;
        ImVec2 restoreSize;
        bool zoomHasRestore = false;
        ImVec2 zoomRestorePosition;
        ImVec2 zoomRestoreSize;
        ImVec2 size = kWidePageMenuSize;
    };

    WideMenu g_wideMenu;

    ImVec2 DefaultMenuSize(const ImVec2& display) {
        return ImVec2((std::min)(1180.0f, display.x - 32.0f), (std::min)(940.0f, display.y - 32.0f));
    }

    // The screen's height with the default size's margin, and the width the
    // page can use.
    ImVec2 ZoomedMenuSize(const ImVec2& display) {
        const float pageWidth = g_wideMenu.active ? kMaximumWidePageWidth + kWidePageMargin * 2.0f : kMaximumPageWidth + kPageMargin * 2.0f;
        return ImVec2(std::floor((std::min)(display.x - 32.0f, pageWidth)), std::floor(display.y - 32.0f));
    }

    bool IsZoomed(const ImVec2& size, const ImVec2& display) {
        const ImVec2 zoomed = ZoomedMenuSize(display);
        return size.x >= zoomed.x - 2.0f && size.y >= zoomed.y - 2.0f;
    }

    void GlideTo(const ImVec2& position, const ImVec2& size, ImVec2 targetPosition, ImVec2 targetSize) {
        // A place it had before the interface size changed may lie off the screen now.
        UiScale::FitToScreen(targetPosition, targetSize);
        const float from[4] = {position.x, position.y, size.x, size.y};
        const float to[4] = {targetPosition.x, targetPosition.y, targetSize.x, targetSize.y};
        for (int axis = 0; axis < 4; ++axis) {
            g_zoom.rect[axis] = from[axis];
            g_zoom.velocity[axis] = 0.0f;
            g_zoom.target[axis] = to[axis];
        }
        g_zoom.gliding = true;
    }

    void ToggleZoom(const ImVec2& position, const ImVec2& size) {
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        ImVec2 targetSize;
        ImVec2 targetPosition;
        if (IsZoomed(size, display)) {
            targetSize = g_zoom.hasRestore ? g_zoom.restoreSize : DefaultMenuSize(display);
            targetPosition = g_zoom.hasRestore ? g_zoom.restorePosition : ImVec2(std::floor((display.x - targetSize.x) * 0.5f), std::floor((display.y - targetSize.y) * 0.5f));
            g_zoom.hasRestore = false;
        } else {
            g_zoom.restorePosition = position;
            g_zoom.restoreSize = size;
            g_zoom.hasRestore = true;
            targetSize = ZoomedMenuSize(display);
            targetPosition = ImVec2(std::floor((display.x - targetSize.x) * 0.5f), std::floor((display.y - targetSize.y) * 0.5f));
        }
        GlideTo(position, size, targetPosition, targetSize);
    }

    // The menu glides wide around its centre when a wide page opens, and back
    // to where it was when that page is left.
    void FollowPageWidth(const int section, const ImVec2& position, const ImVec2& size) {
        WideMenu& wide = g_wideMenu;
        const bool wanted = WantsWidePage(section);
        if (wanted == wide.active) {
            if (wanted && !g_zoom.gliding) wide.size = size;
            return;
        }
        if (wanted) {
            const ImVec2 display = ImGui::GetIO().DisplaySize;
            const ImVec2 target((std::min)(wide.size.x, display.x - 32.0f), (std::min)(wide.size.y, display.y - 32.0f));
            const ImVec2 center(position.x + size.x * 0.5f, position.y + size.y * 0.5f);
            const ImVec2 targetPosition(std::floor(std::clamp(center.x - target.x * 0.5f, 16.0f, display.x - target.x - 16.0f)), std::floor(std::clamp(center.y - target.y * 0.5f, 16.0f, display.y - target.y - 16.0f)));
            wide.active = true;
            wide.restorePosition = position;
            wide.restoreSize = size;
            wide.zoomHasRestore = g_zoom.hasRestore;
            wide.zoomRestorePosition = g_zoom.restorePosition;
            wide.zoomRestoreSize = g_zoom.restoreSize;
            g_zoom.hasRestore = false;
            GlideTo(position, size, targetPosition, target);
            return;
        }
        wide.active = false;
        g_zoom.hasRestore = wide.zoomHasRestore;
        g_zoom.restorePosition = wide.zoomRestorePosition;
        g_zoom.restoreSize = wide.zoomRestoreSize;
        GlideTo(position, size, wide.restorePosition, wide.restoreSize);
    }

    // Moves the window one step along its glide; call before its Begin.
    void ApplyZoomGlide() {
        if (!g_zoom.gliding) return;
        bool settled = true;
        for (int axis = 0; axis < 4; ++axis) {
            if (ReduceMotion()) {
                g_zoom.rect[axis] = g_zoom.target[axis];
                g_zoom.velocity[axis] = 0.0f;
            } else {
                Spring(g_zoom.rect[axis], g_zoom.velocity[axis], g_zoom.target[axis], 0.34f);
            }
            settled = settled && std::fabs(g_zoom.rect[axis] - g_zoom.target[axis]) < 0.5f && std::fabs(g_zoom.velocity[axis]) < 4.0f;
        }
        if (settled) {
            for (int axis = 0; axis < 4; ++axis) {
                g_zoom.rect[axis] = g_zoom.target[axis];
            }
            g_zoom.gliding = false;
        }
        ImGui::SetNextWindowPos(ImVec2(std::round(g_zoom.rect[0]), std::round(g_zoom.rect[1])));
        ImGui::SetNextWindowSize(ImVec2(std::round(g_zoom.rect[2]), std::round(g_zoom.rect[3])));
    }

    // The place saved in imgui.ini can lie off a smaller screen than the one
    // it was saved on, and ImGui keeps only a sliver of a window on screen, so
    // the menu opens wholly on screen. Call before its Begin.
    void KeepMenuOnScreen() {
        ImVec2 position;
        ImVec2 size;
        if (const ImGuiWindow* window = ImGui::FindWindowByName(BuildConfig::MenuWindowId)) {
            position = window->Pos;
            size = window->SizeFull;
        } else if (const ImGuiWindowSettings* settings = ImGui::FindWindowSettingsByID(ImHashStr(BuildConfig::MenuWindowId))) {
            position = ImVec2(settings->Pos.x, settings->Pos.y);
            size = ImVec2(settings->Size.x, settings->Size.y);
        } else {
            return;
        }
        if (size.x <= 0.0f || size.y <= 0.0f) return;
        UiScale::FitToScreen(position, size);
        ImGui::SetNextWindowPos(position);
        ImGui::SetNextWindowSize(size);
    }

    // The Wolper mark and name at the left of the toolbar.
    void DrawBrand(ImDrawList* drawList, const ImVec2& windowPos, const float alpha) {
        float textX = windowPos.x + 22.0f;
        int logoWidth = 0;
        int logoHeight = 0;
        if (const ImTextureID logo = MenuLogo::Get(&logoWidth, &logoHeight); logo != ImTextureID_Invalid && logoWidth > 0 && logoHeight > 0) {
            constexpr float drawHeight = 30.0f;
            const float drawWidth = drawHeight * (static_cast<float>(logoWidth) / logoHeight);
            const ImVec2 logoMin(windowPos.x + 20.0f, windowPos.y + std::floor((kToolbarHeight - drawHeight) * 0.5f) + 4.0f);
            drawList->AddImage(logo, logoMin, ImVec2(logoMin.x + drawWidth, logoMin.y + drawHeight), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), ScaleAlpha(IM_COL32_WHITE, alpha));
            textX = logoMin.x + drawWidth + 10.0f;
        }
        const float fontSize = ImGui::GetFontSize();
        const float nameSize = std::round(fontSize * 1.1f);
        const float creditSize = std::round(fontSize * 0.8f);
        const float top = windowPos.y + std::floor((kToolbarHeight - nameSize - creditSize) * 0.5f) + 4.0f;
        drawList->AddText(StrongFont(), nameSize, ImVec2(textX, top), ScaleAlpha(Palette::Text, alpha), "Wolper");
        drawList->AddText(ImGui::GetFont(), creditSize, ImVec2(textX, top + nameSize), ScaleAlpha(Palette::TextMuted, alpha), "made by Shiro");
    }

    // The zoom glyphs are the ones Windows uses on its title bars, so the
    // button is recognised at a glance.
    enum class ToolbarGlyph {
        Close,
        Maximize,
        Restore,
    };

    // One square for Maximize; for Restore a square with a second one
    // showing behind it at the top right. Both are 10 px boxes on whole
    // pixels, so their 1 px lines stay crisp.
    void DrawWindowGlyph(ImDrawList* drawList, const ImVec2 center, const bool restore, const ImU32 color) {
        constexpr float box = 10.0f;
        constexpr float offset = 2.0f;
        const ImVec2 corner(std::floor(center.x - box * 0.5f), std::floor(center.y - box * 0.5f));
        if (!restore) {
            drawList->AddRect(ImVec2(corner.x + 0.5f, corner.y + 0.5f), ImVec2(corner.x + box - 0.5f, corner.y + box - 0.5f), color, 1.5f, 0, 1.0f);
            return;
        }
        const float side = box - offset;
        const float left = corner.x + 0.5f;
        const float top = corner.y + offset + 0.5f;
        const float right = corner.x + side - 0.5f;
        const float bottom = corner.y + offset + side - 0.5f;
        drawList->AddRect(ImVec2(left, top), ImVec2(right, bottom), color, 1.0f, 0, 1.0f);
        const ImVec2 behind[] = {
            ImVec2(left + offset, top), ImVec2(left + offset, top - offset), ImVec2(right + offset, top - offset), ImVec2(right + offset, bottom - offset), ImVec2(right, bottom - offset),
        };
        drawList->AddPolyline(behind, IM_ARRAYSIZE(behind), color, ImDrawFlags_None, 1.0f);
    }

    // A round toolbar button. Returns true when clicked.
    bool ToolbarButton(ImDrawList* drawList, const char* strId, const ImVec2& position, const char* tooltip, const ToolbarGlyph glyph, const float alpha) {
        ImGui::SetCursorScreenPos(position);
        const ImGuiID id = ImGui::GetID(strId);
        const bool pressed = ImGui::InvisibleButton(strId, ImVec2(kToolbarButtonSize, kToolbarButtonSize));
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) UiWidgets::Tooltip(tooltip);

        const ImVec2 center(position.x + kToolbarButtonSize * 0.5f, position.y + kToolbarButtonSize * 0.5f);
        const float radius = kToolbarButtonSize * 0.5f * InteractionScale(id, active);
        drawList->AddCircleFilled(center, radius, ScaleAlpha(active ? Palette::Raised : (hovered ? Palette::FillHover : Palette::Fill), alpha), 32);
        const ImU32 color = ScaleAlpha(hovered ? Palette::Text : Palette::IconIdle, alpha);
        if (glyph == ToolbarGlyph::Close) {
            const float arm = radius * 0.32f;
            drawList->AddLine(ImVec2(center.x - arm, center.y - arm), ImVec2(center.x + arm, center.y + arm), color, 1.7f);
            drawList->AddLine(ImVec2(center.x - arm, center.y + arm), ImVec2(center.x + arm, center.y - arm), color, 1.7f);
        } else {
            DrawWindowGlyph(drawList, center, glyph == ToolbarGlyph::Restore, color);
        }
        ImGui::RenderNavCursor(ImRect(position, ImVec2(position.x + kToolbarButtonSize, position.y + kToolbarButtonSize)), id);
        return pressed;
    }

    // A grip in the corner the menu resizes from, so the corner reads as
    // something to drag. It brightens under the pointer and takes the accent
    // while dragged. It draws in a child of its own so it lies over the page.
    void DrawResizeGrip(ImGuiWindow* menu, const float alpha) {
        const ImGuiID id = ImGui::GetWindowResizeCornerID(menu, 0);
        const bool active = ImGui::GetActiveID() == id;
        const bool hovered = ImGui::GetHoveredID() == id;
        const ImVec2 corner(menu->Pos.x + menu->Size.x, menu->Pos.y + menu->Size.y);
        ImGui::SetCursorScreenPos(ImVec2(corner.x - kResizeGripSize, corner.y - kResizeGripSize));
        ImGui::BeginChild("##resizeGrip", ImVec2(kResizeGripSize, kResizeGripSize), ImGuiChildFlags_None, ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImU32 color = active ? ImGui::GetColorU32(ImGuiCol_SliderGrab) : ScaleAlpha(hovered ? Palette::Text : Palette::TextMuted, alpha);
        // Three strokes across the corner, inside its rounding.
        constexpr float inset = 5.0f;
        for (int stroke = 0; stroke < 3; ++stroke) {
            const float reach = 4.0f + static_cast<float>(stroke) * 4.0f;
            drawList->AddLine(ImVec2(corner.x - inset - reach, corner.y - inset), ImVec2(corner.x - inset, corner.y - inset - reach), color, 1.5f);
        }
        ImGui::EndChild();
        if (hovered && !active && GImGui->HoveredIdTimer > 0.4f) UiWidgets::Tooltip("Drag to resize the menu");
    }

    // Once the page's large title scrolls away, its name settles into the
    // toolbar with a hairline under it, so the page stays named. A page with
    // views draws its own title there, a menu of its views.
    void DrawToolbarTitle(ImDrawList* drawList, const ImVec2& minimum, const float width, const int section, const float alpha) {
        const float reveal = UiWidgets::ToolbarTitleReveal(g_pageScroll);
        if (reveal <= 0.0f) return;
        drawList->AddLine(ImVec2(minimum.x, minimum.y + kToolbarHeight - 0.5f), ImVec2(minimum.x + width, minimum.y + kToolbarHeight - 0.5f), ScaleAlpha(Palette::Divider, alpha * reveal), 1.0f);
        if (g_pageDrawsToolbarTitle) return;
        const char* name = SectionName(section);
        ImFont* font = StrongFont();
        const float fontSize = ImGui::GetFontSize();
        const float textWidth = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, name).x;
        const float lift = ReduceMotion() ? 0.0f : (1.0f - reveal) * 6.0f;
        drawList->AddText(font, fontSize, ImVec2(std::floor(minimum.x + (width - textWidth) * 0.5f), std::floor(minimum.y + (kToolbarHeight - fontSize) * 0.5f + lift)), ScaleAlpha(Palette::Text, alpha * reveal), name);
    }

    // While the menu fades out after closing, an empty window over it keeps a
    // late click from reaching its controls.
    void CoverClosingMenu(const ImVec2& position, const ImVec2& size) {
        ImGui::SetNextWindowPos(position);
        ImGui::SetNextWindowSize(size);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoMove;
        if (ImGui::Begin("##WolperMenuCover", nullptr, flags)) ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        ImGui::End();
        ImGui::PopStyleVar();
    }

    // The menu fades as a whole: every vertex its windows drew this frame,
    // pop-ups and tooltips included, takes the menu's presence, so drawing
    // in fixed colours (charts, previews) fades with the rest.
    void FadeMenuDrawing(const ImGuiWindow* menuWindow, const float presence) {
        if (presence >= 1.0f) return;
        for (ImGuiWindow* window : GImGui->Windows) {
            if (!window->Active) continue;
            const ImGuiWindow* ancestor = window;
            while (ancestor && ancestor != menuWindow)
                ancestor = ancestor->ParentWindow;
            if (!ancestor) continue;
            for (ImDrawVert& vertex : window->DrawList->VtxBuffer)
                vertex.col = ScaleAlpha(vertex.col, presence);
        }
    }

    void RenderPage(const int section, const ImVec2& position, const ImVec2& size, const float alpha) {
        ImGui::SetCursorScreenPos(position);
        const float margin = g_wideMenu.active ? (std::max)(kWidePageMargin, std::floor((size.x - kMaximumWidePageWidth) * 0.5f)) : (std::max)(kPageMargin, std::floor((size.x - kMaximumPageWidth) * 0.5f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(margin, 2.0f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
        // A page starts at the top when it is opened from the dock.
        PageTransition& transition = g_pageTransition;
        const bool pageChanged = transition.section != section;
        UiWidgets::PrepareSmoothScroll("##content");
        if (pageChanged) ImGui::SetNextWindowScroll(ImVec2(-1.0f, 0.0f));
        ImGui::BeginChild("##content", size, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
        // Pop-ups opened from the page would otherwise inherit the margin.
        ImGui::PopStyleVar();
        UiWidgets::FinishSmoothScroll();

        if (pageChanged) {
            transition.section = section;
            transition.progress = 0.0f;
        }
        transition.progress = UiColor::Clamp01(transition.progress + FrameDelta() * 6.0f);
        const float ease = 1.0f - std::pow(1.0f - transition.progress, 3.0f);
        const float offset = ReduceMotion() ? 0.0f : (1.0f - ease) * 14.0f;

        BeginSectionFrame();
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha * ease);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + offset);
        RenderSection(section);
        ImGui::Dummy(ImVec2(0.0f, Metrics::PageBottomSpacing));
        ImGui::PopStyleVar();

        UiWidgets::ScrollAffordance(kDockHeight);
        g_pageScroll = ImGui::GetScrollY();
        g_pageDrawsToolbarTitle = UiWidgets::TakeToolbarTitle();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    // Escape, or B on a gamepad. A text field owns Escape while it is typed in, and so does a page that has
    // something of its own to leave.
    bool BackPressed() {
        if (overlayState.menuRebinding.load(std::memory_order_acquire) || ImGui::GetActiveID() != 0) return false;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, ImGuiInputFlags_None, ImGuiKeyOwner_NoOwner)) return true;
        return overlayKeybinds.menuToggle != static_cast<int>(InputBinding::GamepadButton::B) && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
    }

    void RenderMenu() {
        static int appliedAccent = -1;
        if (appliedAccent != overlayState.uiAccent) {
            ApplyAccent(overlayState.uiAccent);
            appliedAccent = overlayState.uiAccent;
        }

        int& section = g_activeMenuSection;
        bool open = overlayState.menuOpen.load(std::memory_order_acquire);
        const bool opening = open && g_menuPresence == 0.0f;
        g_menuPresence += ((open ? 1.0f : 0.0f) - g_menuPresence) * UiColor::Clamp01(FrameDelta() * 18.0f);
        if (g_menuPresence > 0.995f) g_menuPresence = 1.0f;
        if (!open) {
            if (g_menuPresence < 0.01f) {
                g_menuPresence = 0.0f;
                return;
            }
            // Keys go back to the game, not to a field on the fading menu.
            ImGui::ClearActiveID();
        }
        // Picked once the menu shows, when every module's pages are known.
        if (section == kNoSection) section = FirstSection();
        if (open && BackPressed() && !UiWidgets::ClosePopup()) open = false;

        // The minimum never exceeds the screen at high interface scales.
        const ImVec2 displaySize = ImGui::GetIO().DisplaySize;
        const ImVec2 minimumSize((std::min)(kMinimumMenuSize.x, displaySize.x - 32.0f), (std::min)(kMinimumMenuSize.y, displaySize.y - 32.0f));
        ImGui::SetNextWindowSize(DefaultMenuSize(displaySize), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints(minimumSize, ImVec2(10000.0f, 10000.0f));
        ImGui::SetNextWindowPos(ImGui::GetIO().DisplaySize * 0.5f, ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
        if (opening) KeepMenuOnScreen();
        ApplyZoomGlide();

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        const bool visible = ImGui::Begin(BuildConfig::MenuWindowId, nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse);
        ImGui::PopStyleVar();
        const ImVec2 windowPos = ImGui::GetWindowPos();
        const ImVec2 windowSize = ImGui::GetWindowSize();
        ImGuiWindow* menuWindow = ImGui::GetCurrentWindow();
        if (visible) {
            ImDrawList* drawList = ImGui::GetWindowDrawList();
            const float alpha = ImGui::GetStyle().Alpha;
            const ProductViewersApi* const viewers = ProductExtension::Viewers();
            const bool unseen = viewers && viewers->hidesMenu();
            std::optional<StreamerMode::UnseenByViewers> withNames;
            if (unseen) withNames.emplace();
            // The menu floats over the game on a soft shadow.
            {
                ImDrawList* const ground = ImGui::GetBackgroundDrawList();
                std::optional<Audience::Only> player;
                if (unseen) player.emplace(ground, Audience::Who::Player);
                UiWidgets::DrawShadow(ground, windowPos, ImVec2(windowPos.x + windowSize.x, windowPos.y + windowSize.y), Metrics::WindowRounding, 0.6f * g_menuPresence);
            }

            DrawBrand(drawList, windowPos, alpha);
            const ImVec2 pagePosition(windowPos.x, windowPos.y + kToolbarHeight);
            const ImVec2 pageSize(windowSize.x, windowSize.y - kToolbarHeight);
            MenuSearch::BeginFrame();
            MenuSearch::SetPage(section);
            RenderPage(section, pagePosition, pageSize, alpha);
            // Submitted after the page, so it floats above it.
            section = RenderDock(section, ImVec2(windowPos.x, windowPos.y + kToolbarHeight), ImVec2(windowPos.x + windowSize.x, windowPos.y + windowSize.y));
            FollowPageWidth(section, windowPos, windowSize);
            DrawResizeGrip(menuWindow, alpha);
            DrawToolbarTitle(drawList, windowPos, windowSize.x, section, alpha);

            const float buttonY = windowPos.y + std::floor((kToolbarHeight - kToolbarButtonSize) * 0.5f);
            const ImVec2 closePosition(windowPos.x + windowSize.x - kToolbarButtonSize - 16.0f, buttonY);
            const bool zoomed = IsZoomed(windowSize, displaySize);
            const ImVec2 zoomPosition(closePosition.x - kToolbarButtonSize - 8.0f, buttonY);
            bool zoom = ToolbarButton(drawList, "##zoom", zoomPosition, nullptr, zoomed ? ToolbarGlyph::Restore : ToolbarGlyph::Maximize, alpha);
            if (ToolbarButton(drawList, "##close", closePosition, "Close the menu", ToolbarGlyph::Close, alpha)) open = false;
            // The search sits beside them and opens under the toolbar's middle.
            if (const int found = MenuSearch::Render(drawList, ImVec2(zoomPosition.x - kToolbarButtonSize - 8.0f, buttonY), kToolbarButtonSize, ImVec2(std::floor(windowPos.x + windowSize.x * 0.5f), windowPos.y + kToolbarHeight - 6.0f), alpha, kNoSection); found != kNoSection) section = found;
            MenuSearch::ReadPages(pagePosition, pageSize);
            // As on macOS, double-clicking the empty toolbar zooms too.
            const bool overToolbar = ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered() && ImGui::GetIO().MousePos.y < windowPos.y + kToolbarHeight;
            zoom = zoom || (overToolbar && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left));
            if (zoom) ToggleZoom(windowPos, windowSize);

            overlayState.menuRebinding.store(IsRebinding(), std::memory_order_release);
        }
        ImGui::End();
        FadeMenuDrawing(menuWindow, g_menuPresence);
        if (!open) CoverClosingMenu(windowPos, windowSize);

        open = open && overlayState.menuOpen.load(std::memory_order_acquire);
        overlayState.menuOpen.store(open, std::memory_order_release);
    }
} // namespace

void CommonImGuiInit() {
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags = ImGuiConfigFlags_NoMouseCursorChange;
    const auto fontFileExists = [](const char* path) {
        std::error_code error;
        return std::filesystem::exists(path, error);
    };

    ImFontConfig fontConfig;
    fontConfig.OversampleH = 3;
    fontConfig.OversampleV = 1;
    fontConfig.PixelSnapH = false;

    // Body text uses Segoe UI Semibold; titles and emphasis use the bold
    // face, so hierarchy comes from weight as well as size.
    constexpr float kFontSize = 17.0f;
    constexpr const char* regularCandidates[] = {
        "C:\\Windows\\Fonts\\seguisb.ttf", // Segoe UI Semibold
        "C:\\Windows\\Fonts\\segoeui.ttf", // Segoe UI (fallback)
    };
    constexpr const char* strongCandidates[] = {
        "C:\\Windows\\Fonts\\segoeuib.ttf", // Segoe UI Bold
    };

    struct CjkFontCandidate {
        const char* path;
        unsigned int collectionIndex;
    };
    constexpr CjkFontCandidate cjkFontCandidates[] = {
        {"C:\\Windows\\Fonts\\msyh.ttc", 1},     // Microsoft YaHei UI
        {"C:\\Windows\\Fonts\\msjh.ttc", 1},     // Microsoft JhengHei UI
        {"C:\\Windows\\Fonts\\simsun.ttc", 0},   // SimSun
        {"C:\\Windows\\Fonts\\msgothic.ttc", 1}, // MS UI Gothic
        {"C:\\Windows\\Fonts\\YuGothM.ttc", 1},  // Yu Gothic UI
    };
    // The CJK collection is read once and merged into every face. The first
    // merge hands ownership to the atlas, which outlives the faces.
    void* cjkData = nullptr;
    size_t cjkSize = 0;
    unsigned int cjkCollectionIndex = 0;
    for (const CjkFontCandidate& candidate : cjkFontCandidates) {
        if (!fontFileExists(candidate.path)) continue;
        cjkData = ImFileLoadToMemory(candidate.path, "rb", &cjkSize);
        if (cjkData) {
            cjkCollectionIndex = candidate.collectionIndex;
            break;
        }
    }
    bool cjkOwned = false;
    const auto mergeCjk = [&] {
        if (!cjkData) return;
        ImFontConfig cjkFontConfig = fontConfig;
        cjkFontConfig.MergeMode = true;
        cjkFontConfig.OversampleH = 1;
        cjkFontConfig.FontNo = cjkCollectionIndex;
        cjkFontConfig.FontDataOwnedByAtlas = !cjkOwned;
        if (io.Fonts->AddFontFromMemoryTTF(cjkData, static_cast<int>(cjkSize), kFontSize, &cjkFontConfig, io.Fonts->GetGlyphRangesChineseFull())) {
            cjkOwned = true;
        } else if (cjkFontConfig.FontDataOwnedByAtlas) {
            // A failed add releases data it was given ownership of.
            cjkData = nullptr;
        }
    };
    const auto addFace = [&](const auto& candidates) {
        for (const char* path : candidates) {
            if (fontFileExists(path) && io.Fonts->AddFontFromFileTTF(path, kFontSize, &fontConfig, io.Fonts->GetGlyphRangesDefault())) {
                mergeCjk();
                return true;
            }
        }
        return false;
    };

    if (!addFace(regularCandidates)) {
        io.Fonts->AddFontDefault();
        mergeCjk();
    }
    if (io.Fonts->Fonts.Size == kStrongFontIndex) addFace(strongCandidates);
    if (cjkData && !cjkOwned) IM_FREE(cjkData);

    ApplyMenuStyle(overlayState.uiAccent);
}

bool ShouldRenderMainUI() {
    if (overlayState.menuOpen.load(std::memory_order_acquire) || g_menuPresence > 0.0f || FirstLoadNotice::Pending()) return true;
    return ProductExtension::ShouldRenderOverlays();
}

void RenderMainUI() {
    const bool menuOpen = overlayState.menuOpen.load(std::memory_order_acquire);
    const bool menuNeedsCursor = menuOpen && (GameContext::isInGame.load(std::memory_order_acquire) || ProductExtension::ShouldCaptureInput());

    ImGui::GetIO().MouseDrawCursor = menuNeedsCursor;

    ProductExtension::RenderOverlays(menuOpen ? g_activeMenuSection : -1);
    if (FirstLoadNotice::Pending()) FirstLoadNotice::Render(menuOpen);

    if (overlayState.menuOpen.load(std::memory_order_acquire) || g_menuPresence > 0.0f) {
        RenderMenu();
    }
}
