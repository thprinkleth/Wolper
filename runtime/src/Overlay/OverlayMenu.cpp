#include "OverlayMenu.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <filesystem>

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_internal.h"
#include "src/Input/InputBinding.h"
#include "src/Overlay/FirstLoadNotice.h"
#include "src/Overlay/MenuLogo.h"
#include "src/Overlay/MenuSearch.h"
#include "src/Overlay/OverlayMenuSections.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiColor.h"
#include "src/Overlay/UiFeedback.h"
#include "src/Overlay/UiWidgets.h"
#include "src/Runtime/BuildConfig.h"
#include "src/Runtime/ProductExtension.h"
#include "src/Game/GameContext.h"
#include "src/State/OverlayState.h"

namespace {
    using namespace OverlayMenuTheme;
    using namespace OverlayMenuSections;
    using UiColor::ScaleAlpha;

    // The toolbar runs along the top of the window: the brand, the page's
    // header, which UiWidgets::PageHeader draws, and the search, zoom and
    // close buttons.
    constexpr float kToolbarHeight = Metrics::ToolbarHeight;
    constexpr float kToolbarButtonSize = 28.0f;
    constexpr float kToolbarButtonGap = 8.0f;
    constexpr float kToolbarEdge = 16.0f;
    static_assert(kToolbarEdge + kToolbarButtonSize * 3.0f + kToolbarButtonGap * 2.0f <= Metrics::ToolbarButtonsWidth);
    // Every page shows in the same window, in the shape of a screen. On a
    // wider one the page centres.
    constexpr ImVec2 kDefaultMenuSize(1600.0f, 900.0f);
    constexpr float kMaximumPageWidth = 1880.0f;
    // Wide enough for two columns and the full dock.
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
    // How far the page is scrolled, for the line under the toolbar.
    float g_pageScroll = 0.0f;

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

    ImVec2 DefaultMenuSize(const ImVec2& display) {
        return ImVec2((std::min)(kDefaultMenuSize.x, display.x - 32.0f), (std::min)(kDefaultMenuSize.y, display.y - 32.0f));
    }

    // The screen's height with the default size's margin, and the width the
    // page can use.
    ImVec2 ZoomedMenuSize(const ImVec2& display) {
        return ImVec2(std::floor((std::min)(display.x - 32.0f, kMaximumPageWidth + Metrics::PageMargin * 2.0f)), std::floor(display.y - 32.0f));
    }

    bool IsZoomed(const ImVec2& size, const ImVec2& display) {
        const ImVec2 zoomed = ZoomedMenuSize(display);
        return size.x >= zoomed.x - 2.0f && size.y >= zoomed.y - 2.0f;
    }

    void GlideTo(const ImVec2& position, const ImVec2& size, const ImVec2& targetPosition, const ImVec2& targetSize) {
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
            targetSize = g_zoom.hasRestore ? ImMin(g_zoom.restoreSize, ZoomedMenuSize(display)) : DefaultMenuSize(display);
            targetPosition = g_zoom.hasRestore ? ImClamp(g_zoom.restorePosition, ImVec2(0.0f, 0.0f), display - targetSize) : ImVec2(std::floor((display.x - targetSize.x) * 0.5f), std::floor((display.y - targetSize.y) * 0.5f));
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

    // The size the player gave the menu and the one the screen has room for.
    struct ScreenFit {
        ImVec2 wanted;
        ImVec2 fitted;
    };

    ScreenFit g_screenFit;

    // A larger interface or a smaller screen can leave less room than the menu
    // takes. It then shrinks to fit, and grows back to the size the player gave
    // it once there is room again. The place saved in imgui.ini can lie off the
    // screen as well, so the menu opens wholly on it. Call before its Begin.
    void KeepMenuOnScreen(const ImVec2& display, const bool opening) {
        if (display.x <= 32.0f || display.y <= 32.0f) return;
        // While something is held, such as the interface size or the menu's own
        // edge, the menu stays as it is under the pointer.
        if (!opening && (g_zoom.gliding || ImGui::GetActiveID() != 0)) return;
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
        const ImVec2 room(std::floor(display.x - 32.0f), std::floor(display.y - 32.0f));
        if (size != g_screenFit.fitted) {
            g_screenFit.wanted = size;
            // The place saved is the fitted one, so a side that takes all the
            // room may have been cut.
            if (size.x >= room.x) g_screenFit.wanted.x = (std::max)(size.x, kDefaultMenuSize.x);
            if (size.y >= room.y) g_screenFit.wanted.y = (std::max)(size.y, kDefaultMenuSize.y);
        }
        const ImVec2 fitted = ImMin(g_screenFit.wanted, room);
        g_screenFit.fitted = fitted;
        // Centred where it takes all the room there is.
        const auto place = [](const float at, const float before, const float wanted, const float now, const float room) {
            const float moved = now < wanted ? (room - now) * 0.5f : at + (before - now) * 0.5f;
            return std::floor(std::clamp(moved, 0.0f, room - now));
        };
        const ImVec2 placed(place(position.x, size.x, g_screenFit.wanted.x, fitted.x, display.x), place(position.y, size.y, g_screenFit.wanted.y, fitted.y, display.y));
        if (opening) {
            g_zoom.gliding = false;
            ImGui::SetNextWindowPos(placed);
            ImGui::SetNextWindowSize(fitted);
        } else if (fitted != size) {
            GlideTo(position, size, placed, fitted);
        }
    }

    // The Wolper mark and name at the left of the toolbar, and the line that
    // sets them apart from the page's header after them.
    void DrawBrand(ImDrawList* drawList, const ImVec2& windowPos, const float alpha) {
        float textX = windowPos.x + Metrics::PageMargin;
        int logoWidth = 0;
        int logoHeight = 0;
        if (const ImTextureID logo = MenuLogo::Get(&logoWidth, &logoHeight); logo != ImTextureID_Invalid && logoWidth > 0 && logoHeight > 0) {
            constexpr float drawHeight = 30.0f;
            const float drawWidth = drawHeight * (static_cast<float>(logoWidth) / logoHeight);
            const ImVec2 logoMin(textX, windowPos.y + std::floor((kToolbarHeight - drawHeight) * 0.5f));
            drawList->AddImage(logo, logoMin, ImVec2(logoMin.x + drawWidth, logoMin.y + drawHeight), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), ScaleAlpha(IM_COL32_WHITE, alpha));
            textX = logoMin.x + drawWidth + 10.0f;
        }
        const float fontSize = ImGui::GetFontSize();
        const float nameSize = std::round(fontSize * 1.1f);
        const float creditSize = std::round(fontSize * 0.8f);
        constexpr const char* kName = "Wolper";
        constexpr const char* kCredit = "made by Shiro";
        const float top = windowPos.y + std::floor((kToolbarHeight - nameSize - creditSize) * 0.5f) - 1.0f;
        drawList->AddText(StrongFont(), nameSize, ImVec2(textX, top), ScaleAlpha(Palette::Text, alpha), kName);
        drawList->AddText(ImGui::GetFont(), creditSize, ImVec2(textX, top + nameSize), ScaleAlpha(Palette::TextMuted, alpha), kCredit);

        const float width = (std::max)(StrongFont()->CalcTextSizeA(nameSize, FLT_MAX, 0.0f, kName).x, ImGui::GetFont()->CalcTextSizeA(creditSize, FLT_MAX, 0.0f, kCredit).x);
        const float gap = std::round(fontSize * 1.1f);
        const float line = std::floor(textX + width + gap) + 0.5f;
        drawList->AddLine(ImVec2(line, windowPos.y + 14.0f), ImVec2(line, windowPos.y + kToolbarHeight - 14.0f), ScaleAlpha(Palette::Border, alpha), 1.0f);
        UiWidgets::SetToolbarLeft(line + 0.5f + gap - windowPos.x);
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

    // Once content scrolls under the toolbar, a hairline marks where it goes.
    void DrawToolbarEdge(ImDrawList* drawList, const ImVec2& minimum, const float width, const float alpha) {
        const float reveal = UiColor::Clamp01(g_pageScroll / 12.0f);
        if (reveal <= 0.0f) return;
        const float y = minimum.y + kToolbarHeight - 0.5f;
        drawList->AddLine(ImVec2(minimum.x, y), ImVec2(minimum.x + width, y), ScaleAlpha(Palette::Divider, alpha * reveal), 1.0f);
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
        PageTransition& transition = g_pageTransition;
        const bool pageChanged = transition.section != section;
        if (pageChanged) {
            transition.section = section;
            transition.progress = 0.0f;
        }
        transition.progress = UiColor::Clamp01(transition.progress + FrameDelta() * 6.0f);
        const float ease = 1.0f - std::pow(1.0f - transition.progress, 3.0f);
        const float offset = ReduceMotion() ? 0.0f : std::round((1.0f - ease) * 14.0f);

        // The page rises as a whole, so nothing in it is laid out anew.
        ImGui::SetCursorScreenPos(ImVec2(position.x, position.y + offset));
        const float margin = (std::max)(Metrics::PageMargin, std::floor((size.x - kMaximumPageWidth) * 0.5f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(margin, 12.0f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
        // A page starts at the top when it is opened from the dock.
        UiWidgets::PrepareSmoothScroll("##content");
        if (pageChanged) ImGui::SetNextWindowScroll(ImVec2(-1.0f, 0.0f));
        ImGui::BeginChild("##content", size, ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
        // Pop-ups opened from the page would otherwise inherit the margin.
        ImGui::PopStyleVar();
        UiWidgets::FinishSmoothScroll();

        BeginSectionFrame();
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha * ease);
        RenderSection(section);
        // Lit rows reach into the margin, which must not let the page scroll sideways.
        ImGuiWindow* page = ImGui::GetCurrentWindow();
        page->DC.CursorMaxPos.x = (std::min)(page->DC.CursorMaxPos.x, page->WorkRect.Max.x);
        ImGui::Dummy(ImVec2(0.0f, Metrics::PageBottomSpacing));
        ImGui::PopStyleVar();

        UiWidgets::ScrollAffordance(kDockHeight);
        g_pageScroll = ImGui::GetScrollY();
        ImGui::EndChild();
        ImGui::PopStyleColor();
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
        const bool rebinding = overlayState.menuRebinding.load(std::memory_order_acquire);
        if (!rebinding && overlayKeybinds.menuToggle != static_cast<int>(InputBinding::GamepadButton::B) && ImGui::GetActiveID() == 0 && ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false)) {
            open = false;
        }

        // The minimum never exceeds the screen at high interface scales.
        const ImVec2 displaySize = ImGui::GetIO().DisplaySize;
        const ImVec2 minimumSize((std::min)(kMinimumMenuSize.x, displaySize.x - 32.0f), (std::min)(kMinimumMenuSize.y, displaySize.y - 32.0f));
        ImGui::SetNextWindowSize(DefaultMenuSize(displaySize), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSizeConstraints(minimumSize, ImVec2(10000.0f, 10000.0f));
        ImGui::SetNextWindowPos(ImGui::GetIO().DisplaySize * 0.5f, ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
        KeepMenuOnScreen(displaySize, opening);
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
            // The menu floats over the game on a soft shadow.
            UiWidgets::DrawShadow(ImGui::GetBackgroundDrawList(), windowPos, ImVec2(windowPos.x + windowSize.x, windowPos.y + windowSize.y), Metrics::WindowRounding, 0.6f * g_menuPresence);

            DrawBrand(drawList, windowPos, alpha);
            const ImVec2 pagePosition(windowPos.x, windowPos.y + kToolbarHeight);
            const ImVec2 pageSize(windowSize.x, windowSize.y - kToolbarHeight);
            MenuSearch::BeginFrame();
            MenuSearch::SetPage(section);
            RenderPage(section, pagePosition, pageSize, alpha);
            // Submitted after the page, so it floats above it.
            section = RenderDock(section, ImVec2(windowPos.x, windowPos.y + kToolbarHeight), ImVec2(windowPos.x + windowSize.x, windowPos.y + windowSize.y));
            DrawResizeGrip(menuWindow, alpha);
            DrawToolbarEdge(drawList, windowPos, windowSize.x, alpha);

            const float buttonY = windowPos.y + std::floor((kToolbarHeight - kToolbarButtonSize) * 0.5f);
            const ImVec2 closePosition(windowPos.x + windowSize.x - kToolbarButtonSize - kToolbarEdge, buttonY);
            const bool zoomed = IsZoomed(windowSize, displaySize);
            const ImVec2 zoomPosition(closePosition.x - kToolbarButtonSize - kToolbarButtonGap, buttonY);
            bool zoom = ToolbarButton(drawList, "##zoom", zoomPosition, nullptr, zoomed ? ToolbarGlyph::Restore : ToolbarGlyph::Maximize, alpha);
            if (ToolbarButton(drawList, "##close", closePosition, "Close the menu", ToolbarGlyph::Close, alpha)) open = false;
            // The search sits beside them and opens under the toolbar's middle.
            if (const int found = MenuSearch::Render(drawList, ImVec2(zoomPosition.x - kToolbarButtonSize - kToolbarButtonGap, buttonY), kToolbarButtonSize, ImVec2(std::floor(windowPos.x + windowSize.x * 0.5f), windowPos.y + kToolbarHeight - 6.0f), alpha, kNoSection); found != kNoSection) section = found;
            MenuSearch::ReadPages(pagePosition, pageSize);
            // As on macOS, double-clicking the empty toolbar zooms too. The
            // page's header lies over it in a window of its own.
            const bool overToolbar = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && !ImGui::IsAnyItemHovered() && ImGui::GetIO().MousePos.y < windowPos.y + kToolbarHeight;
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
    if (ProductExtension::ConsumeMenuReopening()) overlayState.menuOpen.store(true, std::memory_order_release);
    if (FirstLoadNotice::Pending()) FirstLoadNotice::Render(menuOpen);

    if (overlayState.menuOpen.load(std::memory_order_acquire) || g_menuPresence > 0.0f) {
        RenderMenu();
    }
}
