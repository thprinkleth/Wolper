#include "OverlayMenuSections.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <vector>

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_internal.h"
#include "src/Input/InputBinding.h"
#include "src/Overlay/KeyMap.h"
#include "src/Overlay/MenuSection.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiColor.h"
#include "src/Overlay/UiFeedback.h"
#include "src/Overlay/UiScale.h"
#include "src/Overlay/UiWidgets.h"
#include "src/Runtime/ProductExtension.h"
#include "src/State/OverlayState.h"

namespace OverlayMenuSections {
    using namespace OverlayMenuTheme;
    using UiColor::ScaleAlpha;

    namespace {
        constexpr int kDockCapacity = 24;
        // Keybinds and Appearance follow the product pages and keep their
        // places; only product pages can be dragged to a new one.
        constexpr int kSharedPages = 2;

        // Icon tile colours, chosen by page id so a page keeps its colour
        // whichever products are installed. Every colour carries a white
        // glyph.
        constexpr ImU32 kTileColors[] = {
            IM_COL32(126, 126, 134, 255), IM_COL32(232, 72, 64, 255), IM_COL32(88, 86, 214, 255),  IM_COL32(48, 160, 190, 255), IM_COL32(10, 122, 240, 255), IM_COL32(46, 170, 82, 255), IM_COL32(236, 132, 20, 255), IM_COL32(232, 56, 98, 255),
            IM_COL32(32, 150, 176, 255),  IM_COL32(94, 92, 220, 255), IM_COL32(170, 120, 70, 255), IM_COL32(164, 76, 206, 255), IM_COL32(60, 140, 120, 255), IM_COL32(0, 160, 150, 255), IM_COL32(200, 90, 150, 255), IM_COL32(196, 136, 36, 255),
        };
        constexpr ImU32 kKeybindsTile = IM_COL32(110, 110, 118, 255);
        constexpr ImU32 kAppearanceTile = IM_COL32(52, 120, 246, 255);

        // Resting icon size, the gaps between icons, and the shelf around
        // them. The divider sits between the product pages and the shared
        // ones.
        constexpr float kDockIcon = 44.0f;
        constexpr float kDockGap = 10.0f;
        constexpr float kDockPadding = 9.0f;
        constexpr float kDockDivider = 9.0f;
        constexpr float kDockMargin = 14.0f;
        static_assert(kDockIcon + kDockPadding * 2.0f + kDockMargin == kDockHeight);
        // The icon under the pointer grows to kMagnifyScale; neighbours grow
        // less with distance, up to kMagnifyReach resting icons away.
        constexpr float kMagnifyScale = 1.5f;
        constexpr float kMagnifyReach = 2.8f;
        // A press squashes an icon by this share on a soft spring that
        // rebounds with a small bounce when it is let go.
        constexpr float kPressSquash = 0.12f;
        constexpr float kPressResponse = 0.22f;
        constexpr float kPressDamping = 0.55f;
        // Icons that change places glide to their new one.
        constexpr float kReorderResponse = 0.2f;
        constexpr ImU32 kShelfFill = (Palette::Popup & ~IM_COL32_A_MASK) | (240u << IM_COL32_A_SHIFT);

        // Kept by page id, since icons change places while one is dragged.
        struct IconMotion {
            int id = -1;
            // The icon's place in the dock and its left edge as drawn last
            // frame.
            int index = -1;
            float left = 0.0f;
            // Offset from the icon's place. It springs to zero, so an icon
            // that changed places glides there from where it was.
            float shift = 0.0f;
            float shiftVelocity = 0.0f;
            float squash = 0.0f;
            float squashVelocity = 0.0f;
        };

        struct DockMotion {
            float magnify = 0.0f;
            float velocity = 0.0f;
            float pointerX = 0.0f;
            // The shelf as drawn last frame, for telling whether the
            // pointer is over it before this frame's layout exists.
            float shelfLeft = 0.0f;
            float shelfRight = 0.0f;
            // The product page being dragged, or -1, and where across the
            // icon's width it was picked up.
            int draggedId = -1;
            float grab = 0.5f;
            IconMotion icons[kDockCapacity];
            int iconCount = 0;
        };

        DockMotion g_dock;

        struct DockItem {
            int id = 0;
            int glyph = 0;
            const char* name = nullptr;
            ProductExtensionDrawRailGlyphFn drawGlyph = nullptr;
            ImU32 tile = 0;
        };

        // Product pages in the player's order, then the shared pages. Returns
        // the count and the number of product pages.
        int CollectItems(DockItem (&items)[kDockCapacity], int* productCount) {
            std::vector<ProductExtension::Tab> tabs = ProductExtension::Tabs();
            const std::vector<int>& order = overlayState.dockOrder;
            const auto place = [&](const ProductExtension::Tab& tab) { return std::find(order.begin(), order.end(), tab.id) - order.begin(); };
            std::stable_sort(tabs.begin(), tabs.end(), [&](const ProductExtension::Tab& left, const ProductExtension::Tab& right) { return place(left) < place(right); });

            int count = 0;
            for (const ProductExtension::Tab& tab : tabs) {
                if (count >= kDockCapacity - kSharedPages) break;
                items[count++] = {tab.id, tab.glyph, tab.label, tab.drawGlyph, kTileColors[static_cast<unsigned>(tab.id) % IM_ARRAYSIZE(kTileColors)]};
            }
            *productCount = count;
            items[count++] = {MenuSection::Keybinds, MenuSection::Keybinds, "Keybinds", nullptr, kKeybindsTile};
            items[count++] = {MenuSection::Appearance, MenuSection::Appearance, "Appearance", nullptr, kAppearanceTile};
            return count;
        }

        // Stores the order of the product pages in the dock. Products that
        // are not loaded keep their places among them.
        void StoreProductOrder(const DockItem (&items)[kDockCapacity], const int productCount) {
            std::vector<int>& order = overlayState.dockOrder;
            const auto shown = [&](const int id) { return std::any_of(items, items + productCount, [&](const DockItem& item) { return item.id == id; }); };
            for (int index = 0; index < productCount; ++index) {
                if (std::find(order.begin(), order.end(), items[index].id) == order.end()) order.push_back(items[index].id);
            }
            int next = 0;
            for (int& id : order) {
                if (shown(id)) id = items[next++].id;
            }
        }

        void DrawTile(ImDrawList* draw, const DockItem& item, const ImVec2 center, const float tileSize, const float alpha) {
            const ImVec2 tileMinimum(center.x - tileSize * 0.5f, center.y - tileSize * 0.5f);
            draw->AddRectFilled(tileMinimum, ImVec2(tileMinimum.x + tileSize, tileMinimum.y + tileSize), ScaleAlpha(item.tile, alpha), std::round(tileSize * 0.24f));
            const ImU32 glyph = ScaleAlpha(IM_COL32(255, 255, 255, 255), alpha);
            if (item.drawGlyph) {
                item.drawGlyph(draw, center, tileSize * 0.3f, glyph);
            } else {
                DrawRailGlyph(draw, center, tileSize * 0.3f, item.glyph, glyph);
            }
        }

        bool g_productExtensionRebinding = false;
    } // namespace

    void DrawRailGlyph(ImDrawList* drawList, ImVec2 center, float size, const int glyph, ImU32 color) {
        constexpr float thickness = 2.0f;
        switch (glyph) {
            case MenuSection::General: {
                const float left = center.x - size;
                const float right = center.x + size;
                const float rows[3] = {center.y - size * 0.6f, center.y, center.y + size * 0.6f};
                const float knobX[3] = {center.x + size * 0.35f, center.x - size * 0.4f, center.x + size * 0.1f};
                for (int index = 0; index < 3; ++index) {
                    drawList->AddLine(ImVec2(left, rows[index]), ImVec2(right, rows[index]), color, thickness);
                    drawList->AddCircleFilled(ImVec2(knobX[index], rows[index]), size * 0.24f, color, 16);
                }
                break;
            }
            case MenuSection::Keybinds: {
                const ImVec2 capMin(center.x - size, center.y - size * 0.72f);
                const ImVec2 capMax(center.x + size, center.y + size * 0.72f);
                drawList->AddRect(capMin, capMax, color, size * 0.3f, 0, thickness);
                drawList->AddLine(ImVec2(center.x - size * 0.45f, center.y + size * 0.28f), ImVec2(center.x + size * 0.45f, center.y + size * 0.28f), color, thickness);
                drawList->AddCircleFilled(ImVec2(center.x - size * 0.4f, center.y - size * 0.18f), size * 0.13f, color, 10);
                drawList->AddCircleFilled(ImVec2(center.x, center.y - size * 0.18f), size * 0.13f, color, 10);
                drawList->AddCircleFilled(ImVec2(center.x + size * 0.4f, center.y - size * 0.18f), size * 0.13f, color, 10);
                break;
            }
            case MenuSection::ExtensionGlyph: {
                const float half = size * 0.34f;
                const float gap = size * 0.16f;
                for (int y = -1; y <= 1; y += 2) {
                    for (int x = -1; x <= 1; x += 2) {
                        const ImVec2 offset(x * (half + gap) * 0.5f, y * (half + gap) * 0.5f);
                        drawList->AddRectFilled(ImVec2(center.x + offset.x - half * 0.5f, center.y + offset.y - half * 0.5f), ImVec2(center.x + offset.x + half * 0.5f, center.y + offset.y + half * 0.5f), color, size * 0.08f);
                    }
                }
                break;
            }
            case MenuSection::Appearance:
            default: {
                drawList->AddCircle(center, size * 0.82f, color, 40, thickness);
                drawList->PathArcTo(center, size * 0.82f - thickness * 0.5f, 3.14159265f * 0.5f, 3.14159265f * 1.5f, 24);
                drawList->PathFillConvex(color);
                break;
            }
        }
    }

    int FirstSection() {
        DockItem items[kDockCapacity];
        int productCount = 0;
        CollectItems(items, &productCount);
        return items[0].id;
    }

    int Pages(Page* pages, const int capacity) {
        DockItem items[kDockCapacity];
        int productCount = 0;
        const int count = CollectItems(items, &productCount);
        for (int index = 0; index < count && index < capacity; ++index) {
            pages[index] = {items[index].id, items[index].name};
        }
        return (std::min)(count, capacity);
    }

    void DrawPageIcon(ImDrawList* drawList, const int section, const ImVec2 minimum, const float size, const float alpha) {
        DockItem items[kDockCapacity];
        int productCount = 0;
        const int count = CollectItems(items, &productCount);
        const DockItem* item = std::find_if(items, items + count, [section](const DockItem& candidate) { return candidate.id == section; });
        if (item != items + count) DrawTile(drawList, *item, ImVec2(minimum.x + size * 0.5f, minimum.y + size * 0.5f), size, alpha);
    }

    int RenderDock(const int section, const ImVec2 areaMinimum, const ImVec2 areaMaximum) {
        DockItem items[kDockCapacity];
        int productCount = 0;
        const int count = CollectItems(items, &productCount);

        int selectedSection = section;
        bool known = false;
        for (int index = 0; index < count; ++index) {
            known = known || items[index].id == section;
        }
        if (!known) selectedSection = items[0].id;

        // The resting layout, left to right.
        const bool divided = productCount > 0 && productCount < count;
        float restingStart[kDockCapacity];
        float x = 0.0f;
        for (int index = 0; index < count; ++index) {
            if (divided && index == productCount) x += kDockDivider + kDockGap;
            restingStart[index] = x;
            x += kDockIcon + kDockGap;
        }
        const float restingWidth = x - kDockGap;
        const float restingLeft = std::floor((areaMinimum.x + areaMaximum.x - restingWidth) * 0.5f);
        const float shelfBottom = areaMaximum.y - kDockMargin;
        const float shelfTop = shelfBottom - kDockIcon - kDockPadding * 2.0f;
        const float iconBottom = shelfBottom - kDockPadding;
        const float growth = kDockIcon * (kMagnifyScale - 1.0f);

        // A dragged page takes the place nearest the middle of its icon,
        // among the product pages. The order is stored once it is dropped.
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        int dragged = -1;
        for (int index = 0; index < productCount; ++index) {
            if (items[index].id == g_dock.draggedId) dragged = index;
        }
        if (dragged < 0) {
            g_dock.draggedId = -1;
        } else {
            const float middle = mouse.x - restingLeft + (0.5f - g_dock.grab) * kDockIcon;
            const int place = std::clamp(static_cast<int>(std::round((middle - kDockIcon * 0.5f) / (kDockIcon + kDockGap))), 0, productCount - 1);
            if (place < dragged) {
                std::rotate(items + place, items + dragged, items + dragged + 1);
            } else {
                std::rotate(items + dragged, items + dragged + 1, items + place + 1);
            }
            dragged = place;
        }

        // The child covers the shelf and the room its icons grow into, so
        // the page beside the dock stays usable.
        const float allowance = growth * kMagnifyReach;
        const ImVec2 childMinimum(restingLeft - kDockPadding - allowance, shelfTop - growth - 4.0f);
        ImGui::SetCursorScreenPos(childMinimum);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::BeginChild("##dock", ImVec2(restingWidth + (kDockPadding + allowance) * 2.0f, shelfBottom - childMinimum.y), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();

        // Magnification follows the pointer while it is over the shelf or
        // the icons rising from it, and settles back when it leaves. It holds
        // while an icon is pressed, so a click only squashes the icon, and
        // while one is dragged, even off the shelf.
        const bool pointing = dragged >= 0 || (ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && mouse.x >= g_dock.shelfLeft && mouse.x <= g_dock.shelfRight && mouse.y >= shelfTop - growth * g_dock.magnify && mouse.y <= shelfBottom);
        if (pointing) g_dock.pointerX = mouse.x;
        if (ReduceMotion()) {
            g_dock.magnify = 0.0f;
            g_dock.velocity = 0.0f;
        } else {
            Spring(g_dock.magnify, g_dock.velocity, pointing ? 1.0f : 0.0f, 0.18f);
            g_dock.magnify = UiColor::Clamp01(g_dock.magnify);
        }

        float size[kDockCapacity];
        float start[kDockCapacity];
        x = 0.0f;
        for (int index = 0; index < count; ++index) {
            const float distance = std::fabs(g_dock.pointerX - (restingLeft + restingStart[index] + kDockIcon * 0.5f)) / (kDockIcon * kMagnifyReach);
            const float influence = distance < 1.0f ? 0.5f + 0.5f * std::cos(3.14159265f * distance) : 0.0f;
            size[index] = kDockIcon + growth * g_dock.magnify * influence;
            if (divided && index == productCount) x += kDockDivider + kDockGap;
            start[index] = x;
            x += size[index] + kDockGap;
        }
        const float width = x - kDockGap;

        // The point under the pointer stays where it is while the icons
        // around it grow, so the hovered icon never slides away.
        const float resting = g_dock.pointerX - restingLeft;
        float grown = resting;
        for (int index = 0; index < count; ++index) {
            if (resting < restingStart[index]) {
                grown = start[index] - (restingStart[index] - resting);
                break;
            }
            if (resting <= restingStart[index] + kDockIcon) {
                grown = start[index] + (resting - restingStart[index]) * size[index] / kDockIcon;
                break;
            }
            grown = start[index] + size[index] + (resting - restingStart[index] - kDockIcon);
        }
        const float left = g_dock.magnify > 0.0f ? std::floor(g_dock.pointerX - grown) : restingLeft;
        g_dock.shelfLeft = left - kDockPadding;
        g_dock.shelfRight = left + width + kDockPadding;

        const float alpha = ImGui::GetStyle().Alpha;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect(areaMinimum, areaMaximum, false);
        const ImVec2 shelfMinimum(g_dock.shelfLeft, shelfTop);
        const ImVec2 shelfMaximum(g_dock.shelfRight, shelfBottom);
        const float shelfRounding = std::round((shelfBottom - shelfTop) * 0.34f);
        UiWidgets::DrawShadow(draw, shelfMinimum, shelfMaximum, shelfRounding, 0.5f);
        draw->AddRectFilled(shelfMinimum, shelfMaximum, ScaleAlpha(kShelfFill, alpha), shelfRounding);
        draw->AddRect(ImVec2(shelfMinimum.x + 0.5f, shelfMinimum.y + 0.5f), ImVec2(shelfMaximum.x - 0.5f, shelfMaximum.y - 0.5f), ScaleAlpha(Palette::Rim, alpha), shelfRounding, 0, 1.0f);
        if (divided) {
            const float dividerX = std::floor(left + start[productCount] - kDockGap - kDockDivider * 0.5f) + 0.5f;
            draw->AddLine(ImVec2(dividerX, shelfTop + kDockPadding + 6.0f), ImVec2(dividerX, shelfBottom - kDockPadding - 6.0f), ScaleAlpha(IM_COL32(255, 255, 255, 40), alpha), 1.0f);
        }

        IconMotion motion[kDockCapacity];
        for (int index = 0; index < count; ++index) {
            motion[index].id = items[index].id;
            motion[index].index = index;
            for (int previous = 0; previous < g_dock.iconCount; ++previous) {
                if (g_dock.icons[previous].id == items[index].id) motion[index] = g_dock.icons[previous];
            }
        }

        // The dragged icon is drawn over the others.
        draw->ChannelsSplit(2);
        for (int index = 0; index < count; ++index) {
            const DockItem& item = items[index];
            IconMotion& icon = motion[index];
            const bool isDragged = index == dragged;
            const float placeLeft = left + start[index];
            if (isDragged) {
                // It follows the pointer, kept among the product pages.
                const float firstLeft = left + start[0];
                const float lastLeft = left + start[productCount - 1] + size[productCount - 1] - size[index];
                icon.shift = std::clamp(mouse.x - g_dock.grab * size[index], firstLeft, lastLeft) - placeLeft;
                icon.shiftVelocity = 0.0f;
            } else {
                if (icon.index != index) icon.shift = icon.left - placeLeft;
                if (ReduceMotion()) {
                    icon.shift = 0.0f;
                    icon.shiftVelocity = 0.0f;
                } else {
                    Spring(icon.shift, icon.shiftVelocity, 0.0f, kReorderResponse);
                }
            }
            icon.index = index;
            icon.left = placeLeft + icon.shift;
            draw->ChannelsSetCurrent(isDragged ? 1 : 0);

            ImGui::PushID(item.id);
            const ImVec2 minimum(icon.left, iconBottom - size[index]);
            ImGui::SetCursorScreenPos(minimum);
            const ImGuiID id = ImGui::GetID("##page");
            const bool pressed = ImGui::InvisibleButton("##page", ImVec2(size[index], size[index]));
            const bool hovered = ImGui::IsItemHovered();
            const bool held = ImGui::IsItemActive();
            if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (pressed && !isDragged) selectedSection = item.id;
            if (isDragged && !held) {
                // Letting go keeps the new order. A drag the menu cut short,
                // such as by closing, puts the icon back.
                if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) StoreProductOrder(items, productCount);
                g_dock.draggedId = -1;
            } else if (held && !isDragged && index < productCount && productCount > 1 && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                g_dock.draggedId = item.id;
                g_dock.grab = UiColor::Clamp01((mouse.x - minimum.x) / size[index]);
            }

            Spring(icon.squash, icon.squashVelocity, held ? kPressSquash : 0.0f, kPressResponse, ReduceMotion() ? 1.0f : kPressDamping);
            const float tileSize = size[index] * (1.0f - icon.squash);
            const ImVec2 center(minimum.x + size[index] * 0.5f, minimum.y + size[index] * 0.5f);
            DrawTile(draw, item, center, tileSize, alpha);
            // The chosen page, like a running app.
            if (item.id == selectedSection) draw->AddCircleFilled(ImVec2(center.x, shelfBottom - std::round(kDockPadding * 0.5f)), 2.5f, ScaleAlpha(Palette::Text, alpha * 0.85f), 12);
            if (hovered && !isDragged) {
                ImGui::SetNextWindowPos(ImVec2(center.x, minimum.y - 8.0f), ImGuiCond_Always, ImVec2(0.5f, 1.0f));
                UiWidgets::Tooltip(item.name);
            }
            ImGui::RenderNavCursor(ImRect(minimum, ImVec2(minimum.x + size[index], minimum.y + size[index])), id);
            ImGui::PopID();
        }
        draw->ChannelsMerge();
        std::copy(motion, motion + count, g_dock.icons);
        g_dock.iconCount = count;
        draw->PopClipRect();
        ImGui::EndChild();
        return selectedSection;
    }

    void RenderKeybindsSection() {
        UiWidgets::PageHeader("Keybinds");
        KeyMap::Begin();
        UiWidgets::BeginGroups();
        UiWidgets::BeginRings("Menu");
        UiWidgets::RingKey("menuToggle", "Open and close the menu", overlayKeybinds.menuToggle, nullptr, UiWidgets::HotkeyKind::MenuToggle);
        UiWidgets::EndRings();

        bool extensionRebinding = false;
        ProductExtension::RenderKeybinds(ImGui::GetCurrentContext(), overlayState.uiAccent, &extensionRebinding);
        g_productExtensionRebinding = extensionRebinding;
        UiWidgets::EndGroups();
        KeyMap::End();
    }

    namespace {
        void WritePercent(const float percent, char* buffer, const std::size_t size) {
            std::snprintf(buffer, size, "%.0f%%", percent);
        }

        void WriteScale(const float scale, char* buffer, const std::size_t size) {
            WritePercent(scale * 100.0f, buffer, size);
        }

        void AccentDials() {
            UiWidgets::BeginRings("Accent colour");
            UiWidgets::BeginDials(IM_ARRAYSIZE(kAccentPresets));
            for (int index = 0; index < IM_ARRAYSIZE(kAccentPresets); ++index) {
                const AccentPreset& preset = kAccentPresets[index];
                UiWidgets::DialContent content;
                content.color = IM_COL32(preset.r, preset.g, preset.b, 255);
                if (!UiWidgets::DialOption(preset.name, preset.name, content, nullptr, overlayState.uiAccent == index)) continue;
                overlayState.uiAccent = index;
                ApplyAccent(index);
            }
            UiWidgets::EndDials();
            UiWidgets::EndRings();
        }

        void SizeDials() {
            struct SizePreset {
                const char* name;
                const char* text;
                float scale;
            };
            static constexpr SizePreset kSizes[] = {
                {"Small", "75%", 0.75f}, {"Normal", "100%", 1.00f}, {"Large", "125%", 1.25f}, {"Larger", "150%", 1.50f}, {"Largest", "175%", 1.75f},
            };
            UiWidgets::BeginRings("Interface size");
            UiWidgets::BeginDials(IM_ARRAYSIZE(kSizes) + 1);
            for (const SizePreset& size : kSizes) {
                UiWidgets::DialContent content;
                content.text = size.text;
                content.amount = (size.scale - UiScale::kMinimum) / (UiScale::kMaximum - UiScale::kMinimum);
                if (UiWidgets::DialOption(size.name, size.name, content, nullptr, std::fabs(UiScale::Current() - size.scale) < 0.005f)) overlayState.uiScale = size.scale;
            }
            // The menu zooms about the pointer, so the dial stays under it.
            UiWidgets::DialAmount("uiScale", "Exact size", &overlayState.uiScale, UiScale::kMinimum, UiScale::kMaximum, WriteScale);
            UiWidgets::EndDials();
            UiWidgets::EndRings();
        }

        // A loudspeaker with two waves in front of it.
        void DrawSoundIcon(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color, int) {
            const float left = center.x - size * 0.95f;
            const float horn = center.x - size * 0.05f;
            draw->AddRectFilled(ImVec2(left, center.y - size * 0.32f), ImVec2(left + size * 0.5f, center.y + size * 0.32f), color, size * 0.08f);
            const ImVec2 cone[] = {ImVec2(left + size * 0.4f, center.y - size * 0.3f), ImVec2(horn, center.y - size * 0.75f), ImVec2(horn, center.y + size * 0.75f), ImVec2(left + size * 0.4f, center.y + size * 0.3f)};
            draw->AddConvexPolyFilled(cone, IM_ARRAYSIZE(cone), color);
            for (const float radius : {size * 0.5f, size * 0.9f}) {
                draw->PathArcTo(ImVec2(horn, center.y), radius, -0.8f, 0.8f, 16);
                draw->PathStroke(color, ImDrawFlags_None, size * 0.18f);
            }
        }

        void SoundDials() {
            UiWidgets::BeginRings("Sounds");
            UiWidgets::BeginDials(3);
            UiWidgets::DialSwitch("Interface sounds", DrawSoundIcon, 0, &overlayState.uiSounds);
            ImGui::BeginDisabled(!overlayState.uiSounds);
            UiWidgets::DialAmount("uiSoundVolume", "Volume", &overlayState.uiSoundVolume, 0.0f, 100.0f, WritePercent);
            UiWidgets::DialAmount("uiSoundPitch", "Pitch", &overlayState.uiSoundPitch, 60.0f, 140.0f, WritePercent);
            ImGui::EndDisabled();
            UiWidgets::EndDials();
            UiWidgets::EndRings();
        }

        enum StreamerIcon {
            StreamerMe,
            StreamerOthers,
            StreamerFriends
        };

        // Head and shoulders, from about size above center to size below it.
        void DrawPerson(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color) {
            draw->AddCircleFilled(ImVec2(center.x, std::round(center.y - size * 0.45f)), std::round(size * 0.38f), color, 20);
            const float half = std::round(size * 0.74f);
            draw->AddRectFilled(ImVec2(center.x - half, std::round(center.y + size * 0.1f)), ImVec2(center.x + half, std::round(center.y + size * 0.95f)), color, half, ImDrawFlags_RoundCornersTop);
        }

        void DrawHeart(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color) {
            const float lobe = size * 0.52f;
            draw->AddCircleFilled(ImVec2(center.x - lobe * 0.95f, center.y - lobe * 0.35f), lobe, color, 16);
            draw->AddCircleFilled(ImVec2(center.x + lobe * 0.95f, center.y - lobe * 0.35f), lobe, color, 16);
            draw->AddTriangleFilled(ImVec2(center.x - lobe * 1.9f, center.y - lobe * 0.05f), ImVec2(center.x + lobe * 1.9f, center.y - lobe * 0.05f), ImVec2(center.x, center.y + lobe * 2.0f), color);
        }

        void DrawStreamerHideIcon(ImDrawList* draw, const ImVec2 center, const float iconSize, const ImU32 color, const int kind) {
            // People read small at an icon's usual size.
            const float size = iconSize * 1.25f;
            if (kind == StreamerMe) {
                DrawPerson(draw, center, size, color);
                return;
            }
            if (kind == StreamerOthers) {
                const float step = std::round(size * 1.4f);
                const float sideSize = size * 0.82f;
                DrawPerson(draw, ImVec2(center.x - step, center.y + size - sideSize), sideSize, ScaleAlpha(color, 0.55f));
                DrawPerson(draw, ImVec2(center.x + step, center.y + size - sideSize), sideSize, ScaleAlpha(color, 0.55f));
                DrawPerson(draw, center, size, color);
                return;
            }
            const float step = std::round(size * 0.9f);
            DrawPerson(draw, ImVec2(center.x - step, center.y), size, color);
            DrawPerson(draw, ImVec2(center.x + step, center.y), size, color);
            DrawHeart(draw, ImVec2(center.x, std::round(center.y - size * 1.05f)), size * 0.42f, color);
        }

        // A screen with the game's name tag at its foot and Wolper's panel in its corner, filled where names
        // are hidden.
        void DrawStreamerWhereIcon(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color, const int gameOnly) {
            const ImVec2 half(std::round(size * 1.5f), std::round(size * 0.95f));
            const ImVec2 minimum(center.x - half.x, center.y - half.y);
            const ImVec2 maximum(center.x + half.x, center.y + half.y);
            draw->AddRect(minimum, maximum, ScaleAlpha(color, 0.45f), 2.0f, 0, 1.5f);
            const float inset = std::round(size * 0.4f);
            draw->AddRectFilled(ImVec2(minimum.x + inset, maximum.y - inset - std::round(size * 0.3f)), ImVec2(minimum.x + inset + std::round(size * 1.2f), maximum.y - inset), color, 1.0f);
            const ImVec2 panelMinimum(maximum.x - inset - std::round(size * 0.9f), minimum.y + inset);
            const ImVec2 panelMaximum(maximum.x - inset, minimum.y + inset + std::round(size * 0.85f));
            if (gameOnly)
                draw->AddRect(panelMinimum, panelMaximum, ScaleAlpha(color, 0.45f), 1.0f, 0, 1.0f);
            else
                draw->AddRectFilled(panelMinimum, panelMaximum, color, 1.0f);
        }

        // A dot that sends out waves to both sides, as live pictures are marked.
        void DrawLiveIcon(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color, int) {
            draw->AddCircleFilled(center, size * 0.28f, color, 16);
            for (const float radius : {size * 0.62f, size * 1.05f}) {
                for (const float side : {0.0f, std::numbers::pi_v<float>}) {
                    draw->PathArcTo(center, radius, side - 0.75f, side + 0.75f, 16);
                    draw->PathStroke(color, ImDrawFlags_None, size * 0.18f);
                }
            }
        }

        void StreamerDials() {
            UiWidgets::BeginRings("Streaming");
            UiWidgets::BeginDials(5);
            UiWidgets::DialSwitch("Streamer mode", DrawLiveIcon, 0, &overlayState.streamerMode, "Hides player names in the game and in Wolper. Match IDs and dates, player IDs and ranked stats are hidden too.");
            ImGui::BeginDisabled(!overlayState.streamerMode);
            UiWidgets::DialSwitch("Hide my name", DrawStreamerHideIcon, StreamerMe, &overlayState.streamerHideLocal, "Yours shows as You.");
            UiWidgets::DialSwitch("Hide others", DrawStreamerHideIcon, StreamerOthers, &overlayState.streamerHideOthers, "Everyone else's shows as Player.");
            // Friends are other players, so they show whenever other players do.
            bool hideFriends = overlayState.streamerHideOthers && overlayState.streamerHideFriends;
            ImGui::BeginDisabled(!overlayState.streamerHideOthers);
            if (UiWidgets::DialSwitch("Hide friends", DrawStreamerHideIcon, StreamerFriends, &hideFriends, "Friends and your party show as Player too.")) overlayState.streamerHideFriends = hideFriends;
            ImGui::EndDisabled();
            static constexpr UiWidgets::Segment kWhere[] = {{"Game and Wolper"}, {"Only the game", nullptr, true, "Wolper's own panels keep showing names and IDs."}};
            int where = overlayState.streamerGameOnly ? 1 : 0;
            if (UiWidgets::DialChoice("streamerWhere", "Where", DrawStreamerWhereIcon, kWhere, IM_ARRAYSIZE(kWhere), &where)) overlayState.streamerGameOnly = where == 1;
            ImGui::EndDisabled();
            UiWidgets::EndDials();
            UiWidgets::EndRings();
        }
    } // namespace

    void RenderAppearanceSection() {
        UiWidgets::PageHeader("Appearance");
        UiWidgets::BeginGroups(2);
        AccentDials();
        SizeDials();
        SoundDials();
        StreamerDials();
        UiWidgets::EndGroups();
    }

    void BeginSectionFrame() {
        g_productExtensionRebinding = false;
    }

    void RenderSection(const int section) {
        if (ProductExtension::RenderTab(section, ImGui::GetCurrentContext(), overlayState.uiAccent)) return;
        if (section == MenuSection::Keybinds) {
            RenderKeybindsSection();
        } else if (section == MenuSection::Appearance) {
            RenderAppearanceSection();
        } else {
            UiWidgets::Caption("Choose a page in the dock.");
        }
    }

    namespace {
        // A page drawn out of sight never closes the menu. Returns whether
        // it waits for a key.
        bool RenderSectionOutOfSight(const int section) {
            const bool open = overlayState.menuOpen.load(std::memory_order_acquire);
            const bool rebinding = g_productExtensionRebinding;
            g_productExtensionRebinding = false;
            const bool rendered = ProductExtension::RenderTab(section, ImGui::GetCurrentContext(), overlayState.uiAccent);
            if (!rendered && section == MenuSection::Keybinds) RenderKeybindsSection();
            if (!rendered && section == MenuSection::Appearance) RenderAppearanceSection();
            const bool waiting = g_productExtensionRebinding;
            g_productExtensionRebinding = rebinding;
            overlayState.menuOpen.store(open, std::memory_order_release);
            return waiting;
        }
    } // namespace

    void RenderSectionForSearch(const int section) {
        RenderSectionOutOfSight(section);
    }

    bool RenderSectionForResult(const int section) {
        const bool waiting = RenderSectionOutOfSight(section);
        g_productExtensionRebinding = g_productExtensionRebinding || waiting;
        return IsRebinding();
    }

    bool IsRebinding() {
        return UiWidgets::IsHotkeyRebinding() || g_productExtensionRebinding;
    }
} // namespace OverlayMenuSections
