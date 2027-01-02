#include "OverlayMenuSections.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_internal.h"
#include "src/Overlay/KeyMap.h"
#include "src/Overlay/MenuSearch.h"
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
        std::set<int> g_widePages;

        constexpr int kDockCapacity = 24;
        // Keybinds and Appearance follow the product pages and keep their
        // places; only product pages can be dragged to a new one.
        constexpr int kSharedPages = 2;

        // Icon tile colours, chosen by page id so a page keeps its colour
        // whichever products are installed. Every colour carries a white
        // glyph.
        constexpr ImU32 kTileColors[] = {
            IM_COL32(126, 126, 134, 255), IM_COL32(232, 72, 64, 255),  IM_COL32(88, 86, 214, 255),  IM_COL32(48, 160, 190, 255), IM_COL32(10, 122, 240, 255), IM_COL32(46, 170, 82, 255),  IM_COL32(236, 132, 20, 255), IM_COL32(232, 56, 98, 255),  IM_COL32(32, 150, 176, 255),
            IM_COL32(94, 92, 220, 255),   IM_COL32(170, 120, 70, 255), IM_COL32(164, 76, 206, 255), IM_COL32(60, 140, 120, 255), IM_COL32(0, 160, 150, 255),  IM_COL32(200, 90, 150, 255), IM_COL32(196, 136, 36, 255), IM_COL32(150, 84, 130, 255), IM_COL32(136, 78, 236, 255),
        };
        // A product without a page has no icon in the dock and takes a colour no page has.
        ImU32 TileColor(const int id) {
            constexpr int kWithoutPage = 14;
            return kTileColors[static_cast<unsigned>(id < 0 ? kWithoutPage : id) % IM_ARRAYSIZE(kTileColors)];
        }

        constexpr ImU32 kMenuKeysTile = kTileColors[3];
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
                items[count++] = {tab.id, tab.glyph, tab.label, tab.drawGlyph, TileColor(tab.id)};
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

    const char* SectionName(const int section) {
        if (section == MenuSection::Keybinds) return "Keybinds";
        if (section == MenuSection::Appearance) return "Appearance";
        for (const ProductExtension::Tab& tab : ProductExtension::Tabs()) {
            if (tab.id == section) return tab.label;
        }
        return "";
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

    namespace {
        void MenuKeys() {
            // As much room as a section with a title leaves above itself.
            ImGui::Dummy(ImVec2(0.0f, std::round(ImGui::GetFontSize() * 0.4f)));
            UiWidgets::BeginSection(nullptr);
            UiWidgets::KeybindRow("Open and close the menu", "menuToggle", overlayKeybinds.menuToggle, nullptr, UiWidgets::HotkeyKind::MenuToggle);
            UiWidgets::KeybindRow("Find a setting", "menuSearch", overlayKeybinds.menuSearch, "Opens the search in the menu's top right corner.", UiWidgets::HotkeyKind::Menu);
            UiWidgets::EndSection();
        }

        // The products with keys, in the dock's order.
        std::vector<ProductExtension::KeyList> OrderedKeyLists() {
            std::vector<ProductExtension::KeyList> lists = ProductExtension::KeyLists();
            const std::vector<int>& order = overlayState.dockOrder;
            const auto place = [&](const ProductExtension::KeyList& list) { return std::pair(list.product.id < 0, std::pair(std::find(order.begin(), order.end(), list.product.id) - order.begin(), list.product.id)); };
            std::sort(lists.begin(), lists.end(), [&](const auto& left, const auto& right) { return place(left) < place(right); });
            return lists;
        }

        // The menu's own keys and every product's as the keyboard and the lists beside it show them.
        std::vector<DockItem> g_keyItems;
        // The name of the one whose keys show alone, or empty for all.
        std::string g_keysOf;

        void DrawKeyIcon(ImDrawList* draw, const int list, const ImVec2 minimum, const float size) {
            DrawTile(draw, g_keyItems[static_cast<std::size_t>(list)], ImVec2(minimum.x + size * 0.5f, minimum.y + size * 0.5f), size, ImGui::GetStyle().Alpha);
        }

        void KeyListTitle(const int list) {
            const float icon = std::round(ImGui::GetFontSize() * 1.5f);
            const ImVec2 position = ImGui::GetCursorScreenPos();
            ImDrawList* draw = ImGui::GetWindowDrawList();
            DrawKeyIcon(draw, list, position, icon);
            draw->AddText(StrongFont(), ImGui::GetFontSize(), ImVec2(position.x + icon + std::round(icon * 0.4f), std::floor(position.y + (icon - ImGui::GetFontSize()) * 0.5f)), ImGui::GetColorU32(Palette::Text), g_keyItems[static_cast<std::size_t>(list)].name);
            // The first section leaves room above itself.
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2());
            ImGui::Dummy(ImVec2(icon, icon));
            ImGui::PopStyleVar();
        }

        void RenderKeyList(const int list, const std::vector<ProductExtension::KeyList>& products) {
            if (list == 0) {
                MenuKeys();
            } else if (ProductExtension::RenderKeyList(products[static_cast<std::size_t>(list - 1)], ImGui::GetCurrentContext(), overlayState.uiAccent)) {
                g_productExtensionRebinding = true;
            }
        }

        // Every list under its name, or the selected one alone.
        void RenderKeyLists(const std::vector<ProductExtension::KeyList>& products, const int selected) {
            const int count = static_cast<int>(g_keyItems.size());
            KeyMap::BeginRows();
            for (int list = 0; list < count; ++list) {
                if (selected >= 0 && list != selected) continue;
                if (selected < 0) {
                    if (list > 0) ImGui::Dummy(ImVec2(0.0f, std::round(ImGui::GetFontSize() * 0.6f)));
                    KeyListTitle(list);
                }
                KeyMap::SetList(list);
                RenderKeyList(list, products);
            }
            if (selected >= 0) {
                // The keyboard marks a key that two products use, so it also has to know the lists that don't show.
                ImGui::BeginChild("##hiddenKeyLists", ImVec2(1.0f, 1.0f), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoInputs);
                for (int list = 0; list < count; ++list) {
                    if (list == selected) continue;
                    KeyMap::SetList(list);
                    RenderKeyList(list, products);
                }
                ImGui::EndChild();
            }
            KeyMap::EndRows();
        }
    } // namespace

    void RenderKeybindsSection() {
        UiWidgets::PageHeader("Keybinds", "Hold or click Ctrl, Alt or Shift to see their combinations.");
        const std::vector<ProductExtension::KeyList> products = OrderedKeyLists();
        if (UiWidgets::ReadingForSearch()) {
            for (int list = 0; list <= static_cast<int>(products.size()); ++list)
                RenderKeyList(list, products);
            return;
        }

        g_keyItems.assign(1, {MenuSection::Keybinds, MenuSection::Keybinds, "Menu", nullptr, kMenuKeysTile});
        for (const auto& [product, render] : products)
            g_keyItems.push_back({product.id, product.glyph, product.label, product.drawGlyph, TileColor(product.id)});
        std::vector<KeyMap::List> lists;
        for (const DockItem& item : g_keyItems)
            lists.push_back({item.name, item.tile, DrawKeyIcon});

        // A row chosen in the search can be in any list.
        if (MenuSearch::BringsUpRow(MenuSection::Keybinds)) g_keysOf.clear();
        const auto shown = std::find_if(g_keyItems.begin(), g_keyItems.end(), [](const DockItem& item) { return g_keysOf == item.name; });
        int selected = shown == g_keyItems.end() ? -1 : static_cast<int>(shown - g_keyItems.begin());
        const auto drawKeyboard = [&](const bool tall) {
            KeyMap::Draw(lists.data(), static_cast<int>(lists.size()), &selected, tall);
            g_keysOf = selected < 0 ? "" : lists[static_cast<std::size_t>(selected)].name;
        };

        const float fontSize = ImGui::GetFontSize();
        const float gap = std::round(fontSize * 1.8f);
        const float available = ImGui::GetContentRegionAvail().x;
        const float widestKeyboard = available - gap - std::round(fontSize * 27.2f);
        // As large as it can be without reaching under the dock.
        const float tallKeyboard = KeyMap::TallWidth(UiWidgets::PageRoom());
        const bool tall = tallKeyboard >= fontSize * 36.0f;
        if (widestKeyboard < fontSize * (tall ? 36.0f : 44.0f)) {
            drawKeyboard(false);
            ImGui::Dummy(ImVec2(0.0f, std::round(fontSize * 0.6f)));
            RenderKeyLists(products, selected);
            return;
        }

        const float keyboardWidth = tall ? (std::min)(tallKeyboard, widestKeyboard) : widestKeyboard;
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        float listBottom = 0.0f;
        {
            const UiWidgets::Region region(ImVec2(origin.x + keyboardWidth + gap, origin.y), available - keyboardWidth - gap);
            RenderKeyLists(products, selected);
            listBottom = region.Bottom();
        }
        // The keyboard stays in view while the lists scroll beside it.
        static float keyboardHeight = 0.0f;
        const float pinned = ImGui::GetWindowPos().y + std::round(fontSize * 0.8f);
        const float top = (std::max)(origin.y, (std::min)(pinned, listBottom - keyboardHeight));
        {
            const UiWidgets::Region region(ImVec2(origin.x, top), keyboardWidth);
            drawKeyboard(tall);
            keyboardHeight = region.Bottom() - top;
        }
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(available, (std::max)(listBottom, top + keyboardHeight) - origin.y));
    }

    void AccentSwatches() {
        constexpr int count = IM_ARRAYSIZE(kAccentPresets);
        const float swatch = std::round(ImGui::GetFontSize() * 1.45f);
        const float spacing = std::round(swatch * 0.5f);
        UiWidgets::BeginRow("Accent colour", nullptr, swatch * count + spacing * (count - 1), swatch + 6.0f);
        const float alpha = ImGui::GetStyle().Alpha;
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 start = ImGui::GetCursorScreenPos();
        for (int index = 0; index < count; ++index) {
            ImGui::PushID(index);
            const ImVec2 position(start.x + index * (swatch + spacing), start.y + 3.0f);
            ImGui::SetCursorScreenPos(position);
            const ImGuiID swatchId = ImGui::GetID("##swatch");
            const bool pressed = ImGui::InvisibleButton("##swatch", ImVec2(swatch, swatch));
            const bool hovered = ImGui::IsItemHovered();
            const bool held = ImGui::IsItemActive();
            if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const bool selected = overlayState.uiAccent == index;
            if (pressed) {
                overlayState.uiAccent = index;
                ApplyAccent(index);
            }
            const AccentPreset& preset = kAccentPresets[index];
            const ImVec2 center(position.x + swatch * 0.5f, position.y + swatch * 0.5f);
            const float radius = swatch * 0.5f * InteractionScale(swatchId, held);
            // The chosen colour gets a ring outside it with a gap, so the
            // colour itself is never tinted by its indicator.
            if (selected || hovered) drawList->AddCircle(center, swatch * 0.5f + 3.0f, ScaleAlpha(selected ? Palette::Text : Palette::BorderStrong, alpha), 32, 2.0f);
            drawList->AddCircleFilled(center, radius - (selected ? 1.5f : 0.0f), ScaleAlpha(IM_COL32(preset.r, preset.g, preset.b, 255), alpha), 32);
            ImGui::RenderNavCursor(ImRect(position, ImVec2(position.x + swatch, position.y + swatch)), swatchId);
            if (hovered) UiWidgets::Tooltip(preset.name);
            ImGui::PopID();
        }
        UiWidgets::EndRow();
    }

    void RenderInterfaceScale() {
        struct ScalePreset {
            const char* label;
            float value;
        };
        static constexpr ScalePreset presets[] = {
            {"75%", 0.75f}, {"100%", 1.00f}, {"125%", 1.25f}, {"150%", 1.50f}, {"175%", 1.75f},
        };
        constexpr int presetCount = IM_ARRAYSIZE(presets);
        constexpr int custom = presetCount;
        // Custom stays chosen while its slider is used, even on a preset's value.
        static bool customChosen = false;

        const char* labels[presetCount + 1];
        int chosen = custom;
        for (int index = 0; index < presetCount; ++index) {
            labels[index] = presets[index].label;
            if (!customChosen && std::fabs(UiScale::Clamp(overlayState.uiScale) - presets[index].value) < 0.005f) chosen = index;
        }
        labels[custom] = "Custom";
        if (UiWidgets::SegmentedRow("uiScalePresets", "Size", labels, presetCount + 1, &chosen)) {
            customChosen = chosen == custom;
            if (!customChosen) overlayState.uiScale = UiScale::Clamp(presets[chosen].value);
        }

        // The size follows the slider as it moves; the menu zooms about the
        // pointer, so the knob stays under it.
        if (BeginReveal("uiScaleCustom", chosen == custom)) {
            UiWidgets::SliderRow("uiScale", "Custom size", &overlayState.uiScale, UiScale::kMinimum, UiScale::kMaximum, UiWidgets::PercentText);
            EndReveal();
        }
    }

    namespace {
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
            // People read small at the cards' icon size.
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

        float CardWidth(const int count) {
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            return std::floor((ImGui::GetContentRegionAvail().x - gap * static_cast<float>(count - 1)) / static_cast<float>(count));
        }

        void StreamerModeCards(const bool streaming) {
            const float gap = ImGui::GetStyle().ItemSpacing.x;
            UiWidgets::SubHeader("Hide");
            const ImVec2 hideSize(CardWidth(3), 0.0f);
            UiWidgets::ToggleCard("hideLocal", "My name", overlayState.streamerHideLocal ? "Shows as You" : "Shown", &overlayState.streamerHideLocal, hideSize, DrawStreamerHideIcon, StreamerMe);
            ImGui::SameLine(0.0f, gap);
            UiWidgets::ToggleCard("hideOthers", "Other players", overlayState.streamerHideOthers ? "Shows as Ally 1 or Enemy 1" : "Shown", &overlayState.streamerHideOthers, hideSize, DrawStreamerHideIcon, StreamerOthers);
            ImGui::SameLine(0.0f, gap);
            // Friends are other players, so they show whenever other players do.
            bool hideFriends = overlayState.streamerHideOthers && overlayState.streamerHideFriends;
            ImGui::BeginDisabled(!overlayState.streamerHideOthers);
            if (UiWidgets::ToggleCard("hideFriends", "Friends and party", hideFriends ? "Shows as Ally 1 or Enemy 1" : "Shown", &hideFriends, hideSize, DrawStreamerHideIcon, StreamerFriends)) overlayState.streamerHideFriends = hideFriends;
            ImGui::EndDisabled();

            ImGui::Dummy(ImVec2(0.0f, std::round(ImGui::GetFontSize() * 0.3f)));
            UiWidgets::SubHeader("Where");
            const ImVec2 whereSize(CardWidth(2), 0.0f);
            const bool gameOnly = streaming || overlayState.streamerGameOnly;
            ImGui::BeginDisabled(streaming);
            if (UiWidgets::ChoiceCard("everywhere", "Game and Wolper", nullptr, nullptr, !gameOnly, whereSize, DrawStreamerWhereIcon, 0)) overlayState.streamerGameOnly = false;
            ImGui::SameLine(0.0f, gap);
            if (UiWidgets::ChoiceCard("gameOnly", "Only the game", nullptr, "Wolper's own panels keep showing names and IDs.", gameOnly, whereSize, DrawStreamerWhereIcon, 1)) overlayState.streamerGameOnly = true;
            ImGui::EndDisabled();
        }
    } // namespace

    void RenderAppearanceSection() {
        UiWidgets::PageHeader("Appearance", "Colour, size, sounds, and streaming.");

        UiWidgets::BeginSection("Colour");
        AccentSwatches();
        UiWidgets::EndSection();

        UiWidgets::BeginSection("Interface size");
        RenderInterfaceScale();
        UiWidgets::EndSection();

        UiWidgets::BeginSection("Sounds");
        UiWidgets::SwitchRow("Interface sounds", &overlayState.uiSounds);
        if (BeginReveal("interfaceSoundControls", overlayState.uiSounds)) {
            UiWidgets::SliderRow("uiSoundVolume", "Volume", &overlayState.uiSoundVolume, 0.0f, 100.0f, "%.0f%%");
            UiWidgets::SliderRow("uiSoundPitch", "Pitch", &overlayState.uiSoundPitch, 60.0f, 140.0f, "%.0f%%");
            EndReveal();
        }
        UiWidgets::EndSection();

        UiWidgets::BeginSection("Streaming");
        // A stream that hides names turns it on by itself, and the player's own choice is back after it.
        const bool streaming = ProductExtension::NamesHiddenFromViewers();
        bool streamerMode = streaming || overlayState.streamerMode;
        ImGui::BeginDisabled(streaming);
        if (UiWidgets::SwitchRow("Streamer mode", &streamerMode, "Hides player names in the game and in Wolper. Yours shows as You, the others in a match as Ally 1 to 4 and Enemy 1 to 5, and anyone else's as Player. Match IDs and dates, player IDs and ranked stats are hidden too.")) overlayState.streamerMode = streamerMode;
        ImGui::EndDisabled();
        if (streaming) UiWidgets::StatusLine(UiWidgets::Tone::Success, "On while you stream");
        if (BeginReveal("streamerModeOptions", streamerMode)) {
            UiWidgets::BeginBlock();
            StreamerModeCards(streaming);
            UiWidgets::EndBlock();
            EndReveal();
        }
        UiWidgets::EndSection();
    }

    void BeginSectionFrame() {
        g_productExtensionRebinding = false;
    }

    void RenderSection(const int section) {
        bool widePage = false;
        const bool rendered = ProductExtension::RenderTab(section, ImGui::GetCurrentContext(), overlayState.uiAccent, &widePage, &g_productExtensionRebinding);
        if (widePage || section == MenuSection::Keybinds)
            g_widePages.insert(section);
        else
            g_widePages.erase(section);
        if (rendered) return;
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
            bool widePage = false;
            const bool rendered = ProductExtension::RenderTab(section, ImGui::GetCurrentContext(), overlayState.uiAccent, &widePage, &g_productExtensionRebinding);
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

    bool WantsWidePage(const int section) {
        return g_widePages.contains(section);
    }

    bool IsRebinding() {
        return UiWidgets::IsHotkeyRebinding() || g_productExtensionRebinding;
    }
} // namespace OverlayMenuSections
