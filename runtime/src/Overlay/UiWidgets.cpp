#include "UiWidgets.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <string>
#include <unordered_map>

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_internal.h"
#include "src/Input/InputBinding.h"
#include "src/Overlay/KeyMap.h"
#include "src/Overlay/MenuSearch.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiColor.h"
#include "src/Overlay/UiFeedback.h"
#include "src/Overlay/UiScale.h"
#include "src/State/OverlayState.h"

namespace {
    using UiColor::Clamp01;
    using UiColor::Lerp;
    using UiColor::ScaleAlpha;
    namespace Metrics = OverlayMenuTheme::Metrics;

    namespace Palette {
        using namespace OverlayMenuTheme::Palette;
        constexpr ImU32 TrackOff = IM_COL32(62, 62, 68, 255);
        constexpr ImU32 Knob = IM_COL32(248, 248, 250, 255);
        constexpr ImU32 KnobShadow = IM_COL32(0, 0, 0, 72);
        constexpr ImU32 Scrim = IM_COL32(0, 0, 0, 150);
    } // namespace Palette

    // Colours with the style alpha applied, so content dims while disabled,
    // revealing, or fading.
    ImU32 Col(const ImU32 color) {
        return ImGui::GetColorU32(color);
    }

    // The accent is read from the shared style, which the host keeps current
    // for every module; overlays do not get the accent index passed in.
    ImU32 AccentColor() {
        return ImGui::GetColorU32(ImGuiCol_SliderGrab);
    }

    ImU32 AccentBrightColor() {
        return ImGui::GetColorU32(ImGuiCol_CheckMark);
    }

    ImU32 AccentRaw() {
        return ImGui::ColorConvertFloat4ToU32(ImGui::GetStyleColorVec4(ImGuiCol_SliderGrab));
    }

    ImU32 OnAccentColor() {
        const ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_SliderGrab);
        const float luminance = 0.2126f * accent.x * accent.x + 0.7152f * accent.y * accent.y + 0.0722f * accent.z * accent.z;
        return Col(luminance > 0.28f ? IM_COL32(18, 18, 20, 255) : IM_COL32(255, 255, 255, 255));
    }

    float FontSize() {
        return ImGui::GetFontSize();
    }

    // Explanations, footers, and group titles.
    float SmallSize() {
        return std::round(FontSize() * 0.86f);
    }

    float RowPadding() {
        return std::round(FontSize() * 0.62f);
    }

    float RowMinHeight() {
        return std::round(FontSize() * 2.6f);
    }

    float RowGap() {
        return std::round(FontSize() * 1.2f);
    }

    // Between the facts of a line of text `size` high.
    float FactGap(const float size) {
        return size * 0.9f;
    }

    // Wrap prose at a readable measure on wide windows.
    float ProseWidth(const float available) {
        return (std::max)(1.0f, (std::min)(available, FontSize() * 46.0f));
    }

    float TextWidth(ImFont* font, const float size, const char* text, const char* end = nullptr) {
        return font->CalcTextSizeA(size, FLT_MAX, 0.0f, text, end).x;
    }

    float WrappedHeight(ImFont* font, const float size, const char* text, const float wrap) {
        return font->CalcTextSizeA(size, FLT_MAX, wrap, text).y;
    }

    ImVec2 Floor(const ImVec2 point) {
        return ImVec2(std::floor(point.x), std::floor(point.y));
    }

    // Shrinks a control's drawn bounds around its centre while it is held.
    void PressBounds(const ImGuiID id, const bool active, ImVec2& minimum, ImVec2& maximum) {
        const float scale = OverlayMenuTheme::InteractionScale(id, active);
        const ImVec2 center((minimum.x + maximum.x) * 0.5f, (minimum.y + maximum.y) * 0.5f);
        const ImVec2 halfSize((maximum.x - minimum.x) * 0.5f * scale, (maximum.y - minimum.y) * 0.5f * scale);
        minimum = ImVec2(center.x - halfSize.x, center.y - halfSize.y);
        maximum = ImVec2(center.x + halfSize.x, center.y + halfSize.y);
    }

    // The light edge of a list or card, drawn over the current child window
    // just before it ends.
    void DrawRim() {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImRect& visible = window->OuterRectClipped;
        window->DrawList->PushClipRect(visible.Min, visible.Max, false);
        window->DrawList->AddRect(ImVec2(window->Pos.x + 0.5f, window->Pos.y + 0.5f), ImVec2(window->Pos.x + window->Size.x - 0.5f, window->Pos.y + window->Size.y - 0.5f), Col(Palette::Rim), Metrics::CardRounding, 0, 1.0f);
        window->DrawList->PopClipRect();
    }

    // ImGui hides a new child for a frame to measure it and gives it no
    // height meanwhile, so what follows would jump, one more frame for each
    // child inside another. The measured height is known here already.
    void EndFittedChild() {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        if ((window->ChildFlags & ImGuiChildFlags_AutoResizeY) && window->HiddenFramesCannotSkipItems > 0) window->Size.y = window->DC.CursorMaxPos.y - window->DC.CursorStartPos.y + window->WindowPadding.y * 2.0f;
        ImGui::EndChild();
    }

    // ---- Sections and rows ---------------------------------------------

    // Lists of the same width in one window share a control column: sliders,
    // segmented controls, and keys all start at its left edge, which is set
    // by the widest of them the frame before. They share one layout too: a
    // control too wide to sit beside its label puts every control of those
    // lists under its label from the next frame on, and segmented controls
    // under their labels share the widest one's width. The window's storage
    // holds it all, so lists drawn by different modules agree.
    struct SharedColumn {
        ImGuiStorage* storage = nullptr;
        ImGuiID widestKey = 0;
        ImGuiID tooWideKey = 0;
        ImGuiID stackedWidestKey = 0;
        float width = 0.0f;
        bool stacked = false;
        float stackedWidth = 0.0f;
    };

    SharedColumn OpenSharedColumn(const float listWidth) {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const int widthKey = static_cast<int>(std::round(listWidth));
        const ImGuiID seed = ImHashData(&widthKey, sizeof(widthKey), ImHashStr("##controlColumn"));
        const ImGuiID frameKey = ImHashStr("frame", 0, seed);
        const ImGuiID columnKey = ImHashStr("column", 0, seed);
        const ImGuiID widestKey = ImHashStr("widest", 0, seed);
        const ImGuiID stackedKey = ImHashStr("stacked", 0, seed);
        const ImGuiID tooWideKey = ImHashStr("tooWide", 0, seed);
        const ImGuiID stackedWidthKey = ImHashStr("stackedWidth", 0, seed);
        const ImGuiID stackedWidestKey = ImHashStr("stackedWidest", 0, seed);
        ImGuiStorage& storage = window->StateStorage;
        if (storage.GetInt(frameKey, -1) != ImGui::GetFrameCount()) {
            storage.SetFloat(columnKey, storage.GetFloat(widestKey, 0.0f));
            storage.SetFloat(widestKey, 0.0f);
            storage.SetBool(stackedKey, storage.GetBool(tooWideKey, false));
            storage.SetBool(tooWideKey, false);
            storage.SetFloat(stackedWidthKey, storage.GetFloat(stackedWidestKey, 0.0f));
            storage.SetFloat(stackedWidestKey, 0.0f);
            storage.SetInt(frameKey, ImGui::GetFrameCount());
        }
        return {&storage, widestKey, tooWideKey, stackedWidestKey, storage.GetFloat(columnKey, 0.0f), storage.GetBool(stackedKey, false), storage.GetFloat(stackedWidthKey, 0.0f)};
    }

    struct SectionFrame {
        ImGuiWindow* window = nullptr;
        int rows = 0;
        bool inBlock = false;
        SharedColumn column;
        // The widest control asked for in this list this frame.
        float widest = 0.0f;
        // Whether the lists of this width put their controls under the
        // labels this frame, and whether a control of this list asked for it.
        bool stacked = false;
        bool tooWide = false;
        // The width segmented controls under their labels share, and the
        // widest asked for in this list this frame.
        float stackedWidth = 0.0f;
        float stackedWidest = 0.0f;
    };

    constexpr int kMaxSections = 8;
    SectionFrame g_sections[kMaxSections];
    int g_sectionDepth = 0;

    // The section whose rows are being drawn in the current window, if any.
    SectionFrame* CurrentSection() {
        if (g_sectionDepth == 0 || g_sectionDepth > kMaxSections) return nullptr;
        SectionFrame& frame = g_sections[g_sectionDepth - 1];
        return frame.window == ImGui::GetCurrentWindow() && !frame.inBlock ? &frame : nullptr;
    }

    int g_stackedRows = 0;

    // Width of the column for a control that needs `natural` pixels, or 0
    // when the row is too narrow and the control goes under its label.
    float ControlColumn(const float natural) {
        if (g_stackedRows) return 0.0f;
        // The labels keep at least half the list; wider controls go under
        // their label instead of pushing every control in the list over.
        const float listWidth = ImGui::GetCurrentWindow()->WorkRect.GetWidth();
        const float limit = (std::min)(ImGui::GetContentRegionAvail().x - FontSize() * 9.0f - RowGap(), std::floor(listWidth * 0.5f));
        SectionFrame* section = CurrentSection();
        if (natural > limit) {
            if (section) section->tooWide = true;
            return 0.0f;
        }
        if (section && section->stacked) return 0.0f;
        float column = (std::max)(natural, std::round(std::clamp(listWidth * 0.38f, FontSize() * 11.0f, FontSize() * 17.0f)));
        if (section) {
            section->widest = (std::max)(section->widest, natural);
            column = (std::max)(column, section->column.width);
        }
        return std::floor((std::min)(column, limit));
    }

    // A hairline above every row after the first of a section, running from
    // the row's text to the list's right edge.
    void RowDivider(const ImVec2 origin) {
        SectionFrame* section = CurrentSection();
        if (!section) return;
        if (section->rows++ == 0) return;
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const float y = std::floor(origin.y) + 0.5f;
        window->DrawList->AddLine(ImVec2(origin.x, y), ImVec2(window->Pos.x + window->Size.x, y), Col(Palette::Divider), 1.0f);
    }

    float InfoDiameter() {
        return std::round(FontSize() * 0.9f);
    }

    float InfoGap() {
        return std::round(FontSize() * 0.4f);
    }

    // A small "?" that shows `text` on hover. It is an item of its own that
    // takes no layout space, so it can sit inside a row that is itself a hit
    // target. The item before it stays the last item.
    void InfoBubble(const ImGuiID id, const char* text, const ImVec2 center) {
        const ImGuiLastItemData previous = GImGui->LastItemData;
        const float radius = InfoDiameter() * 0.5f;
        const ImRect bounds(ImVec2(center.x - radius, center.y - radius), ImVec2(center.x + radius, center.y + radius));
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        if (ImGui::ItemAdd(bounds, id)) {
            bool hovered = false;
            bool held = false;
            ImGui::ButtonBehavior(bounds, id, &hovered, &held);
            hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->AddCircleFilled(center, radius, Col(hovered ? Palette::FillHover : Palette::Fill), 20);
            const float size = std::round(radius * 2.0f * 0.78f);
            ImFont* font = OverlayMenuTheme::StrongFont();
            draw->AddText(font, size, Floor(ImVec2(center.x - TextWidth(font, size, "?") * 0.5f, center.y - size * 0.5f)), Col(hovered ? Palette::Text : Palette::TextMuted), "?");
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) UiWidgets::Tooltip(text);
        }
        ImGui::PopItemFlag();
        GImGui->LastItemData = previous;
    }

    // A row's label, an optional muted detail under it, and an optional
    // explanation behind a "?" after the label.
    struct RowText {
        const char* label = nullptr;
        const char* detail = nullptr;
        ImU32 labelColor = Palette::Text;
        ImFont* labelFont = nullptr;
        const char* info = nullptr;
    };

    struct RowFrame {
        ImVec2 origin;
        float width = 0.0f;
        float height = 0.0f;
        // Centre of the space left of the label, for a dot or an icon.
        ImVec2 leading;
        ImVec2 textPosition;
        float textWidth = 0.0f;
        const char* info = nullptr;
        ImGuiID infoId = 0;
        ImVec2 infoCenter;
    };

    RowFrame g_row;

    bool HasInfo(const RowText& text) {
        return text.info && *text.info && text.label && *text.label;
    }

    ImFont* LabelFont(const RowText& text) {
        return text.labelFont ? text.labelFont : ImGui::GetFont();
    }

    // The label wraps short of the "?" that follows it.
    float LabelWrap(const RowText& text, const float width) {
        return HasInfo(text) ? (std::max)(1.0f, width - InfoDiameter() - InfoGap()) : width;
    }

    float LabelBlockHeight(const RowText& text, const float width) {
        float height = 0.0f;
        if (text.label && *text.label) height += WrappedHeight(LabelFont(text), FontSize(), text.label, LabelWrap(text, width));
        if (text.detail && *text.detail) height += (height > 0.0f ? 2.0f : 0.0f) + WrappedHeight(ImGui::GetFont(), SmallSize(), text.detail, width);
        return height;
    }

    // After the label's widest line, centred on its first line.
    ImVec2 InfoCenter(const RowText& text, const ImVec2 position, const float width) {
        const float labelWidth = LabelFont(text)->CalcTextSizeA(FontSize(), FLT_MAX, LabelWrap(text, width), text.label).x;
        return ImVec2(std::floor(position.x + labelWidth + InfoGap() + InfoDiameter() * 0.5f), std::floor(position.y + FontSize() * 0.5f) + 0.5f);
    }

    void DrawLabelBlock(const RowText& text, ImVec2 position, const float width) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        position = Floor(position);
        if (text.label && *text.label) {
            const float wrap = LabelWrap(text, width);
            draw->AddText(LabelFont(text), FontSize(), position, Col(text.labelColor), text.label, nullptr, wrap);
            position.y += WrappedHeight(LabelFont(text), FontSize(), text.label, wrap) + 2.0f;
        }
        if (text.detail && *text.detail) draw->AddText(ImGui::GetFont(), SmallSize(), position, Col(Palette::TextMuted), text.detail, nullptr, width);
    }

    RowText LabelWithInfo(const char* label, const char* info) {
        return {label, nullptr, Palette::Text, nullptr, info};
    }

    // ---- The menu's search ------------------------------------------------

    // The owner's link for the menu the current window belongs to, or null
    // outside the menu and under an owner without search.
    MenuSearch::Link* SearchLink() {
        static int frame = -1;
        static const ImGuiWindow* root = nullptr;
        static MenuSearch::Link* link = nullptr;
        const ImGuiWindow* window = GImGui->CurrentWindow;
        if (!window) return nullptr;
        if (frame != ImGui::GetFrameCount() || root != window->RootWindow) {
            frame = ImGui::GetFrameCount();
            root = window->RootWindow;
            link = static_cast<MenuSearch::Link*>(root->StateStorage.GetVoidPtr(MenuSearch::LinkKey()));
            if (link && link->structSize < sizeof(MenuSearch::Link)) link = nullptr;
        }
        return link;
    }

    // Whether the page is drawn for a search result to show one control,
    // which then stands on the result's own ground.
    bool ShownInResult() {
        const MenuSearch::Link* link = SearchLink();
        return link && link->reading && link->shownRow;
    }

    // The view the page being drawn said it shows, which holds for that page
    // and frame only: -1 for a page without views.
    struct PageView {
        int index = -1;
        int frame = -1;
        int page = -1;
    };

    PageView g_pageView;

    int CurrentPageView(const MenuSearch::Link& link) {
        return g_pageView.frame == ImGui::GetFrameCount() && g_pageView.page == link.page ? g_pageView.index : -1;
    }

    // A page's view while it is changed only to be read, and what it was.
    struct ReadView {
        int* view = nullptr;
        int shown = 0;
    };

    ReadView g_readView;
    const char* g_sectionTitle = nullptr;

    // While the page is read, shows the view asked for and reports it. While
    // a result on another view is wanted, opens that view. Returns true when
    // the view was changed for a result.
    bool FollowSearchViews(const char* const* names, const int count, int* view) {
        MenuSearch::Link* link = SearchLink();
        if (!link || !names || count <= 0 || !view) return false;
        g_pageView = {*view, ImGui::GetFrameCount(), link->page};
        if (link->reading) {
            link->viewCount = count;
            const int shown = std::clamp(link->readView, 0, count - 1);
            if (!g_readView.view) g_readView = {view, *view};
            *view = shown;
            g_pageView.index = shown;
            if (names[shown] && !link->shownRow) link->addView(link, shown, names[shown]);
            return false;
        }
        if (!link->wantedRow || link->wantedPage != link->page || link->wantedView < 0 || link->wantedView >= count || *view == link->wantedView) return false;
        *view = link->wantedView;
        g_pageView.index = *view;
        return true;
    }

    // The row laid out last is the one a search result shows.
    bool g_rowInResult = false;

    // For a control in the row laid out last: tells the result that shows
    // the row what its control is, and takes the key the result passes to
    // it. The row's first control takes it.
    int ResultKey(const MenuSearch::ResultControl control) {
        MenuSearch::Link* link = g_rowInResult ? SearchLink() : nullptr;
        if (!link) return MenuSearch::KeyNone;
        g_rowInResult = false;
        link->shownControl = control;
        return (GImGui->CurrentItemFlags & ImGuiItemFlags_Disabled) ? MenuSearch::KeyNone : link->shownKey;
    }

    // Whether a key from a search result changes a switch: Space flips it,
    // the arrows set it off and on.
    bool SwitchKeyed(const bool on) {
        const int key = ResultKey(MenuSearch::ControlSwitch);
        return key == MenuSearch::KeyToggle || (key == MenuSearch::KeyBack && on) || (key == MenuSearch::KeyForward && !on);
    }

    ImRect RowBounds() {
        return ImRect(g_row.origin, ImVec2(g_row.origin.x + g_row.width, g_row.origin.y + g_row.height));
    }

    // Fills the row laid out last, inset so it never touches the list's
    // rounded corners.
    void FillRow(const ImU32 color) {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImRect bounds = RowBounds();
        const bool inSection = CurrentSection() != nullptr;
        const float left = inSection ? window->Pos.x + 5.0f : bounds.Min.x - 6.0f;
        const float right = inSection ? window->Pos.x + window->Size.x - 5.0f : bounds.Max.x + 6.0f;
        window->DrawList->AddRectFilled(ImVec2(left, bounds.Min.y + 3.0f), ImVec2(right, bounds.Max.y - 3.0f), color, Metrics::ControlRounding);
    }

    ImU32 LitRowColor() {
        return Col(Lerp(Palette::BoxBg, AccentRaw(), 0.3f));
    }

    void BringRowIntoView() {
        ImGuiWindow* scrolling = ImGui::GetCurrentWindow();
        while ((scrolling->Flags & ImGuiWindowFlags_ChildWindow) && scrolling->ParentWindow && ((scrolling->Flags & ImGuiWindowFlags_NoScrollWithMouse) || scrolling->ScrollMax.y <= 0.0f))
            scrolling = scrolling->ParentWindow;
        ImGui::ScrollToRectEx(scrolling, RowBounds(), ImGuiScrollFlags_KeepVisibleCenterY);
    }

    // Reports the row while its page is read, or where its control is while
    // a result shows it. Brings the row into view and lights it for a moment
    // while it is the result that was chosen.
    void SearchRow(const RowText& text, const ImVec2 control, const ImVec2 controlSize) {
        constexpr double ScrollSeconds = 0.4;
        constexpr double LitSeconds = 1.8;
        g_rowInResult = false;
        MenuSearch::Link* link = SearchLink();
        if (!link || !text.label || !*text.label) return;
        if (link->reading && link->shownRow) {
            if (link->shownFound || MenuSearch::RowKey(g_sectionTitle, text.label) != link->shownRow) return;
            const ImGuiWindow* window = ImGui::GetCurrentWindow();
            g_rowInResult = true;
            link->shownFound = true;
            link->shownLaidOut = !window->SkipItems;
            link->shownPosition = window->SkipItems ? window->Pos : Floor(control);
            link->shownSize = controlSize;
            return;
        }
        if (link->reading) {
            link->addRow(link, CurrentPageView(*link), g_sectionTitle, text.label, text.info);
            return;
        }
        if (!link->wantedRow || link->wantedPage != link->page || MenuSearch::RowKey(g_sectionTitle, text.label) != link->wantedRow) return;

        const double since = ImGui::GetTime() - link->wantedAt;
        if (since > LitSeconds) return;
        // A page that just opened takes a few frames to reach its height, so
        // the row is asked for until it has.
        if (since < ScrollSeconds) BringRowIntoView();
        FillRow(ScaleAlpha(LitRowColor(), Clamp01(static_cast<float>((LitSeconds - since) / 0.6))));
    }

    // Set while the Keybinds page draws its rows.
    KeyMap::Link* KeyMapLink() {
        auto* map = static_cast<KeyMap::Link*>(GImGui->CurrentWindow->RootWindow->StateStorage.GetVoidPtr(KeyMap::LinkKey()));
        return map && map->structSize == sizeof(KeyMap::Link) ? map : nullptr;
    }

    // Puts the keys of the row laid out last on the drawn keyboard, and lights the row while the keyboard points at one
    // of them. Returns the first key's place in the map, or -1 without one.
    int MapRow(const UiWidgets::KeySlot* slots, const int count, const char* help, const UiWidgets::HotkeyKind kind) {
        KeyMap::Link* map = KeyMapLink();
        if (!map || map->rows >= KeyMap::Link::kRows || map->count + count > KeyMap::Link::kUses) return -1;
        const int row = map->rows++;
        const int first = map->count;
        for (int index = 0; index < count; ++index) {
            KeyMap::Use& use = map->uses[map->count++];
            use = {*slots[index].value, map->list, row, kind, {}, {}, {}};
            std::snprintf(use.action, sizeof(use.action), "%s", slots[index].action);
            std::snprintf(use.place, sizeof(use.place), "%s", g_sectionTitle ? g_sectionTitle : "");
            std::snprintf(use.help, sizeof(use.help), "%s", help ? help : "");
        }
        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && RowBounds().Contains(ImGui::GetIO().MousePos)) map->pointedRow = row;
        if (map->marked[row]) FillRow(LitRowColor());
        if (map->wantedRow == row) BringRowIntoView();
        return first;
    }

    void SubmitRowInfo() {
        if (g_row.info) InfoBubble(g_row.infoId, g_row.info, g_row.infoCenter);
    }

    // Lays out a row and, unless `deferText`, draws its text. Returns where
    // the control goes; the row's bounds are in g_row. A stacked row puts the
    // control under the text, for controls too wide to share the line.
    ImVec2 LayoutRow(const RowText& text, const float leadingWidth, const float controlWidth, const float controlHeight, const bool stacked, const bool deferText = false) {
        const ImVec2 origin = Floor(ImGui::GetCursorScreenPos());
        const float width = (std::max)(1.0f, ImGui::GetContentRegionAvail().x);
        const float padding = RowPadding();
        const float leading = leadingWidth > 0.0f ? leadingWidth + std::round(FontSize() * 0.6f) : 0.0f;
        const float textWidth = (std::max)(1.0f, stacked || controlWidth <= 0.0f ? width - leading : width - leading - controlWidth - RowGap());
        const float blockHeight = LabelBlockHeight(text, textWidth);

        float height;
        ImVec2 textPosition;
        ImVec2 control;
        if (stacked) {
            const float textGap = blockHeight > 0.0f ? std::round(padding * 0.8f) : 0.0f;
            height = padding + blockHeight + textGap + controlHeight + padding;
            textPosition = ImVec2(origin.x + leading, origin.y + padding);
            control = ImVec2(origin.x + leading, origin.y + padding + blockHeight + textGap);
        } else {
            height = std::round((std::max)(RowMinHeight(), (std::max)(blockHeight, controlHeight) + padding * 2.0f));
            textPosition = ImVec2(origin.x + leading, origin.y + (height - blockHeight) * 0.5f);
            control = ImVec2(origin.x + width - controlWidth, origin.y + (height - controlHeight) * 0.5f);
        }

        RowDivider(origin);
        g_row = {origin, width, height, ImVec2(origin.x + leadingWidth * 0.5f, origin.y + height * 0.5f), textPosition, textWidth};
        if (HasInfo(text)) {
            g_row.info = text.info;
            g_row.infoId = ImGui::GetID(text.label);
            g_row.infoCenter = InfoCenter(text, Floor(textPosition), textWidth);
        }
        SearchRow(text, control, ImVec2(controlWidth, controlHeight));
        if (!deferText) DrawLabelBlock(text, textPosition, textWidth);
        control = Floor(control);
        ImGui::SetCursorScreenPos(control);
        return control;
    }

    // Claims the row's space. The row's control stays the last item, so
    // IsItemActive and the like after a row still describe the control.
    void FinishRow() {
        SubmitRowInfo();
        const ImGuiLastItemData control = GImGui->LastItemData;
        ImGui::SetCursorScreenPos(g_row.origin);
        ImGui::Dummy(ImVec2(g_row.width, g_row.height));
        GImGui->LastItemData = control;
    }

    // Submits the whole row as one hit target. Returns true when pressed.
    // The row's "?" sits on top and takes the pointer from it.
    bool RowBehavior(const ImGuiID id, bool* hovered, bool* held) {
        const ImRect bounds(g_row.origin, ImVec2(g_row.origin.x + g_row.width, g_row.origin.y + g_row.height));
        ImGui::SetCursorScreenPos(g_row.origin);
        ImGui::ItemSize(bounds.GetSize());
        if (g_row.info) ImGui::SetNextItemAllowOverlap();
        if (!ImGui::ItemAdd(bounds, id)) return false;
        const bool pressed = ImGui::ButtonBehavior(bounds, id, hovered, held);
        if (*hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        return pressed;
    }

    // Hover and press fill for clickable rows.
    void RowHighlight(const bool hovered, const bool held) {
        if (hovered || held) FillRow(Col(held ? Palette::FillHover : Palette::BoxHover));
    }

    int NextUntitledSection() {
        struct Counter {
            int frame = -1;
            int count = 0;
        };
        static std::unordered_map<ImGuiID, Counter> counters;
        Counter& counter = counters[ImGui::GetCurrentWindow()->ID];
        if (counter.frame != ImGui::GetFrameCount()) {
            counter.frame = ImGui::GetFrameCount();
            counter.count = 0;
        }
        return counter.count++;
    }

    void GroupTitle(const char* text, const float above, const char* info = nullptr) {
        const float size = SmallSize();
        ImGui::Dummy(ImVec2(0.0f, above));
        const ImVec2 position = Floor(ImGui::GetCursorScreenPos());
        ImFont* font = OverlayMenuTheme::StrongFont();
        const float width = TextWidth(font, size, text);
        ImGui::GetWindowDrawList()->AddText(font, size, position, Col(Palette::TextMuted), text);
        ImGui::Dummy(ImVec2(width, size));
        if (!info || !*info) return;
        InfoBubble(ImGui::GetID(text), info, ImVec2(std::floor(position.x + width + InfoGap() + InfoDiameter() * 0.5f), std::floor(position.y + size * 0.5f) + 0.5f));
    }

    // ---- Controls ------------------------------------------------------

    // While a slider is dragged, its value follows how far the pointer moves
    // on screen, measured against the track's length on screen, rather than
    // where the pointer is over the track. The size slider zooms the menu,
    // track included, so the track can move under a pointer that holds
    // still. Past an end, the value waits there until the pointer comes back.
    struct SliderDrag {
        ImGuiID id = 0;
        float value = 0.0f;
        float pointerX = 0.0f;
    };

    SliderDrag g_sliderDrag;

    // Call right after the slider's item while the mouse drags it. `travel`
    // is the knob's travel in interface units.
    void FollowSliderDrag(const ImGuiID id, float* value, const float minimum, const float maximum, const float travel) {
        const ImGuiIO& io = ImGui::GetIO();
        const float scale = io.DisplayFramebufferScale.x;
        ImVec2 pointer;
        const bool moved = UiScale::PointerMove(pointer);
        // The press leaves the knob where ImGui put it.
        if (ImGui::IsItemActivated() || g_sliderDrag.id != id) {
            g_sliderDrag = {id, *value, moved ? pointer.x : std::round(io.MousePos.x * scale)};
            return;
        }
        if (moved && travel > 0.0f) {
            g_sliderDrag.value += (pointer.x - g_sliderDrag.pointerX) / (travel * scale) * (maximum - minimum);
            g_sliderDrag.pointerX = pointer.x;
        }
        *value = std::clamp(g_sliderDrag.value, minimum, maximum);
    }

    int* g_activeHotkeyBinding = nullptr;
    bool g_waitingForHotkeyRelease = false;
    // The Ctrl, Alt or Shift held so far while a key is recorded. Let go without another key, it is the key.
    int g_loneModifier = 0;
    int g_recentlyBoundCode = 0;
    int g_hotkeyFrame = -1;
    bool g_hotkeyListeningThisFrame = false;

    void BeginHotkeyFrame() {
        const int frame = ImGui::GetFrameCount();
        if (g_hotkeyFrame == frame) return;
        g_hotkeyFrame = frame;
        g_hotkeyListeningThisFrame = false;
    }

    // The keybind being drawn: what it does, which the capture sheet says, and its place in the key map or -1.
    const char* g_hotkeyAction = nullptr;
    int g_hotkeyUse = -1;

    // Whether another key on this page is bound to `code`. The page's window is shared, so the keys of every module count.
    bool SharesKey(const int code) {
        if (code == 0 || code == InputBinding::Unbound || UiWidgets::ReadingForSearch()) return false;
        // The map also knows which of them never work at the same time.
        if (const KeyMap::Link* map = KeyMapLink()) return g_hotkeyUse >= 0 && map->clashing[g_hotkeyUse];
        ImGuiStorage& storage = ImGui::GetCurrentWindow()->RootWindow->StateStorage;
        const ImGuiID id = ImHashData(&code, sizeof(code), ImHashStr("##boundKey"));
        const ImGuiID frameId = ImHashStr("frame", 0, id);
        const ImGuiID usesId = ImHashStr("uses", 0, id);
        const ImGuiID usesBeforeId = ImHashStr("usesBefore", 0, id);
        const int frame = ImGui::GetFrameCount();
        const int countedFrame = storage.GetInt(frameId);
        if (countedFrame != frame) {
            // The keys further down are not counted yet, so the last frame speaks for them.
            storage.SetInt(usesBeforeId, countedFrame == frame - 1 ? storage.GetInt(usesId) : 0);
            storage.SetInt(usesId, 0);
            storage.SetInt(frameId, frame);
        }
        const int uses = storage.GetInt(usesId) + 1;
        storage.SetInt(usesId, uses);
        return uses > 1 || storage.GetInt(usesBeforeId) > 1;
    }

    bool IsAnyBindingInputDown() {
        for (int candidate = 1; candidate < InputBinding::CodeCount; ++candidate) {
            if (InputBinding::IsKeyDown(candidate)) return true;
        }
        return false;
    }

    // Windows acts on these itself, or closes the game.
    bool IsTakenByWindows(const int binding) {
        switch (binding) {
            case InputBinding::Alt | VK_TAB:
            case InputBinding::Alt | VK_ESCAPE:
            case InputBinding::Alt | VK_SPACE:
            case InputBinding::Alt | VK_RETURN:
            case InputBinding::Alt | VK_F4:
            case InputBinding::Ctrl | VK_ESCAPE:
            case InputBinding::Ctrl | InputBinding::Shift | VK_ESCAPE:
                return true;
            default:
                return false;
        }
    }

    int HeldModifierKey() {
        // Windows also holds the left Ctrl down for AltGr, so the right Alt is asked first.
        for (const int key : {VK_RMENU, VK_LMENU, VK_LCONTROL, VK_RCONTROL, VK_LSHIFT, VK_RSHIFT}) {
            if (InputBinding::IsKeyDown(key)) return key;
        }
        return 0;
    }

    // The binding the player has pressed, or 0: the first key that is down with the modifiers held, or a modifier that
    // was let go again without one.
    int PressedBinding(const UiWidgets::HotkeyKind kind) {
        for (int candidate = 1; candidate < InputBinding::CodeCount; ++candidate) {
            if (InputBinding::ModifierOf(candidate) != 0 || !InputBinding::IsKeyDown(candidate)) continue;
            if (kind == UiWidgets::HotkeyKind::MenuToggle && !InputBinding::IsValidMenuCode(candidate)) continue;
            g_loneModifier = 0;
            const int binding = InputBinding::IsGamepadCode(candidate) ? candidate : candidate | InputBinding::HeldModifiers();
            if (!IsTakenByWindows(binding)) return binding;
            g_waitingForHotkeyRelease = true;
            return 0;
        }
        const int held = HeldModifierKey();
        const int pressed = held == 0 ? g_loneModifier : 0;
        g_loneModifier = held;
        return pressed;
    }

    // A keycap: a face over a darker lower edge. `sink` lowers the face onto
    // the edge while the key is pressed. Returns the face.
    ImRect DrawKeycap(ImDrawList* draw, const ImVec2 minimum, const ImVec2 maximum, const ImU32 face, const float sink) {
        constexpr float depth = 3.0f;
        constexpr float rounding = Metrics::ControlRounding;
        draw->AddRectFilled(ImVec2(minimum.x, minimum.y + depth), maximum, Col(Palette::KeyEdge), rounding);
        const ImRect faceRect(ImVec2(minimum.x, minimum.y + sink), ImVec2(maximum.x, maximum.y - depth + sink));
        draw->AddRectFilled(faceRect.Min, faceRect.Max, Col(face), rounding);
        return faceRect;
    }

    void CenteredText(ImDrawList* draw, ImFont* font, const float size, const float centerX, const float y, const ImU32 color, const char* text) {
        draw->AddText(font, size, ImVec2(std::floor(centerX - TextWidth(font, size, text) * 0.5f), y), color, text);
    }

    // A ring that breathes around something waiting for input, the kind of
    // live state that earns motion.
    void DrawListeningRing(ImDrawList* draw, const ImRect& around, const float rounding) {
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 5.0f);
        draw->AddRect(ImVec2(around.Min.x - 2.0f, around.Min.y - 2.0f), ImVec2(around.Max.x + 2.0f, around.Max.y + 2.0f), ImGui::GetColorU32(ImGuiCol_SliderGrab, 0.45f + 0.55f * pulse), rounding + 2.0f, 0, 2.0f);
    }

    // The sheet's buttons from the previous frame. They are hit-tested
    // against raw input like the capture itself, so a click on them acts
    // before it could be recorded as the left mouse button.
    struct CaptureSheetButtons {
        ImRect cancel;
        ImRect remove;
    };
    CaptureSheetButtons g_captureButtons;

    // While a key is being recorded, a sheet in the middle of the screen asks
    // for it over a dimmed backdrop: the key it replaces, what it is for, and
    // the ways out.
    void DrawCaptureSheet(const char* action, const int value, const UiWidgets::HotkeyKind kind) {
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const float appear = OverlayMenuTheme::AppearAnimation(ImHashStr("##wolperKeyCapture"), 16.0f);
        ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
        ImGui::SetNextWindowSize(display);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * appear);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav;
        g_captureButtons = {};
        if (ImGui::Begin("##WolperKeyCapture", nullptr, flags)) {
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(ImVec2(0.0f, 0.0f), display, Col(Palette::Scrim));

            const float fontSize = FontSize();
            const float padding = std::round(fontSize * 1.5f);
            ImFont* strong = OverlayMenuTheme::StrongFont();
            const float titleSize = std::round(fontSize * 1.3f);
            constexpr const char* title = "Press a key or a combination";
            const char* hint = kind == UiWidgets::HotkeyKind::MenuToggle ? "Controller buttons work too. Esc cancels." : "Mouse and controller buttons work too. Esc cancels.";
            const std::string current = InputBinding::Name(value);
            const bool combining = g_loneModifier != 0;
            const std::string keyText = combining ? InputBinding::ModifierNames(InputBinding::HeldModifiers()) : current;
            const std::string hintText = combining ? "Let go to use " + InputBinding::Name(g_loneModifier) + " alone." : hint;
            const bool canRemove = kind != UiWidgets::HotkeyKind::MenuToggle && value != InputBinding::Unbound;

            const float keyHeight = std::round(fontSize * 2.4f);
            const float keyWidth = std::round((std::max)(fontSize * 6.0f, TextWidth(strong, fontSize, keyText.c_str()) + fontSize * 2.0f));
            float contentWidth = (std::max)({fontSize * 17.0f, TextWidth(strong, fontSize, current.c_str()) + fontSize * 2.0f, TextWidth(strong, titleSize, title), TextWidth(ImGui::GetFont(), SmallSize(), hint)});
            if (action) contentWidth = (std::max)(contentWidth, TextWidth(ImGui::GetFont(), fontSize, action));
            const float width = std::round((std::min)(contentWidth + padding * 2.0f, display.x - 32.0f));
            const float buttonHeight = ImGui::GetFrameHeight();
            const float titleGap = std::round(fontSize * 1.1f);
            const float actionHeight = action ? 4.0f + fontSize : 0.0f;
            const float hintGap = std::round(fontSize * 0.55f);
            const float buttonGap = std::round(fontSize * 1.4f);
            const float height = padding + keyHeight + titleGap + titleSize + actionHeight + hintGap + SmallSize() + buttonGap + buttonHeight + padding;

            // The sheet rises a little as it fades in.
            const float lift = OverlayMenuTheme::ReduceMotion() ? 0.0f : (1.0f - appear) * 12.0f;
            const ImVec2 minimum = Floor(ImVec2((display.x - width) * 0.5f, (display.y - height) * 0.5f + lift));
            const ImVec2 maximum(minimum.x + width, minimum.y + height);
            UiWidgets::DrawShadow(draw, minimum, maximum, Metrics::WindowRounding, 0.55f);
            draw->AddRectFilled(minimum, maximum, Col(Palette::Popup), Metrics::WindowRounding);
            draw->AddRect(ImVec2(minimum.x + 0.5f, minimum.y + 0.5f), ImVec2(maximum.x - 0.5f, maximum.y - 0.5f), Col(Palette::Rim), Metrics::WindowRounding, 0, 1.0f);
            draw->PushClipRect(minimum, maximum, true);

            const float centerX = minimum.x + width * 0.5f;
            float y = minimum.y + padding;
            const ImVec2 keyMinimum(std::floor(centerX - keyWidth * 0.5f), y);
            const ImRect face = DrawKeycap(draw, keyMinimum, ImVec2(keyMinimum.x + keyWidth, keyMinimum.y + keyHeight), Palette::Fill, 0.0f);
            DrawListeningRing(draw, face, Metrics::ControlRounding);
            CenteredText(draw, strong, fontSize, centerX, std::floor((face.Min.y + face.Max.y - fontSize) * 0.5f), Col(combining ? Palette::Text : value == InputBinding::Unbound ? Palette::TextFaint : Palette::TextMuted), keyText.c_str());
            y += keyHeight + titleGap;

            CenteredText(draw, strong, titleSize, centerX, y, Col(Palette::Text), title);
            y += titleSize;
            if (action) {
                CenteredText(draw, ImGui::GetFont(), fontSize, centerX, y + 4.0f, Col(Palette::TextMuted), action);
                y += actionHeight;
            }
            y += hintGap;
            CenteredText(draw, ImGui::GetFont(), SmallSize(), centerX, y, Col(Palette::TextFaint), hintText.c_str());
            y += SmallSize() + buttonGap;
            draw->PopClipRect();

            const float innerWidth = width - padding * 2.0f;
            const float spacing = std::round(fontSize * 0.6f);
            const float removeWidth = canRemove ? std::floor((innerWidth - spacing) * 0.5f) : 0.0f;
            ImGui::SetCursorScreenPos(ImVec2(minimum.x + padding, y));
            if (canRemove) {
                UiWidgets::Button("Remove key", ImVec2(removeWidth, buttonHeight), UiWidgets::ButtonKind::Danger);
                g_captureButtons.remove = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
                ImGui::SameLine(0.0f, spacing);
            }
            UiWidgets::Button("Cancel", ImVec2(canRemove ? innerWidth - removeWidth - spacing : innerWidth, buttonHeight));
            g_captureButtons.cancel = ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        }
        ImGui::End();
        ImGui::PopStyleVar(3);
    }

    float SwitchWidth() {
        return std::round(ImGui::GetFrameHeight() * 1.72f);
    }

    struct SwitchMotion {
        float position = 0.0f;
        float velocity = 0.0f;
        float stretch = 0.0f;
    };

    // The knob travels on a critically damped spring and, as on iOS, widens
    // toward its destination while the switch is held.
    void DrawSwitch(const ImGuiID id, const bool on, const ImVec2 minimum, const bool hovered, const bool held) {
        static std::unordered_map<ImGuiID, SwitchMotion> motions;
        const float target = on ? 1.0f : 0.0f;
        auto [iterator, inserted] = motions.try_emplace(id, SwitchMotion{target, 0.0f, 0.0f});
        SwitchMotion& motion = iterator->second;
        const bool reduce = OverlayMenuTheme::ReduceMotion();
        if (reduce) {
            motion.position = target;
            motion.velocity = 0.0f;
        } else if (!inserted) {
            OverlayMenuTheme::Spring(motion.position, motion.velocity, target, 0.24f);
            motion.position = Clamp01(motion.position);
        }
        motion.stretch += ((held && !reduce ? 1.0f : 0.0f) - motion.stretch) * Clamp01(OverlayMenuTheme::FrameDelta() * 22.0f);

        const float height = ImGui::GetFrameHeight();
        const float width = SwitchWidth();
        const ImVec2 maximum(minimum.x + width, minimum.y + height);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImU32 track = Lerp(Palette::TrackOff, AccentRaw(), motion.position);
        if (hovered) track = Lerp(track, IM_COL32(255, 255, 255, 255), 0.07f);
        draw->AddRectFilled(minimum, maximum, Col(track), height * 0.5f);

        constexpr float inset = 2.5f;
        const float radius = height * 0.5f - inset;
        const float extra = motion.stretch * height * 0.3f;
        const float travel = width - (inset + radius) * 2.0f;
        const float centerX = minimum.x + inset + radius + travel * motion.position;
        const float left = centerX - radius - extra * motion.position;
        const float right = centerX + radius + extra * (1.0f - motion.position);
        const float centerY = minimum.y + height * 0.5f;
        draw->AddRectFilled(ImVec2(left, centerY - radius + 1.0f), ImVec2(right, centerY + radius + 1.0f), Col(Palette::KnobShadow), radius);
        draw->AddRectFilled(ImVec2(left, centerY - radius), ImVec2(right, centerY + radius), Col(Palette::Knob), radius);
    }

    void PlaySwitchSound(const bool* value) {
        const bool force = value == &overlayState.uiSounds;
        UiFeedback::Play(*value ? UiFeedback::Sound::ToggleOff : UiFeedback::Sound::ToggleOn, force);
    }

    struct ButtonColors {
        ImU32 background;
        ImU32 text;
    };

    // Buttons are filled shapes without borders. Hover lightens the fill and
    // a press darkens it while the button squashes slightly.
    ButtonColors ButtonPalette(const UiWidgets::ButtonKind kind, const bool hovered, const bool held) {
        switch (kind) {
            case UiWidgets::ButtonKind::Primary: {
                const ImU32 accent = AccentRaw();
                const ImU32 background = held ? Lerp(accent, IM_COL32(0, 0, 0, 255), 0.18f) : (hovered ? Lerp(accent, IM_COL32(255, 255, 255, 255), 0.14f) : accent);
                return {Col(background), OnAccentColor()};
            }
            case UiWidgets::ButtonKind::Danger: {
                const ImU32 background = held ? Lerp(Palette::Fill, Palette::Danger, 0.32f) : (hovered ? Lerp(Palette::Fill, Palette::Danger, 0.2f) : Palette::Fill);
                return {Col(background), Col(Lerp(Palette::Danger, IM_COL32(255, 255, 255, 255), 0.12f))};
            }
            case UiWidgets::ButtonKind::Secondary:
            default:
                return {Col(held ? Palette::Raised : (hovered ? Palette::FillHover : Palette::Fill)), Col(Palette::Text)};
        }
    }

    ImFont* ButtonFont(const UiWidgets::ButtonKind kind) {
        return kind == UiWidgets::ButtonKind::Secondary ? ImGui::GetFont() : OverlayMenuTheme::StrongFont();
    }

    float ButtonPadding(const float fontSize, const bool compact) {
        return std::round(fontSize * (compact ? 0.7f : 0.9f));
    }

    float SmallButtonPaddingY() {
        return std::round(ImGui::GetStyle().FramePadding.y * 0.6f);
    }

    bool DrawButton(const char* label, const ImVec2& requestedSize, const bool compact, const UiWidgets::ButtonKind kind) {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        if (!label || !*label || window->SkipItems) return false;

        const ImGuiStyle& style = ImGui::GetStyle();
        const ImGuiID id = window->GetID(label);
        const char* textEnd = ImGui::FindRenderedTextEnd(label);
        ImFont* font = ButtonFont(kind);
        const float fontSize = compact ? SmallSize() : FontSize();
        const ImVec2 textSize(TextWidth(font, fontSize, label, textEnd), fontSize);
        const ImVec2 padding(ButtonPadding(fontSize, compact), compact ? SmallButtonPaddingY() : style.FramePadding.y);
        const ImVec2 size = ImGui::CalcItemSize(requestedSize, textSize.x + padding.x * 2.0f, textSize.y + padding.y * 2.0f);
        const ImVec2 position = window->DC.CursorPos;
        const ImRect bounds(position, position + size);
        ImGui::ItemSize(size, padding.y);
        if (!ImGui::ItemAdd(bounds, id)) return false;

        bool hovered = false;
        bool held = false;
        const bool pressed = ImGui::ButtonBehavior(bounds, id, &hovered, &held);
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        ImVec2 minimum = bounds.Min;
        ImVec2 maximum = bounds.Max;
        PressBounds(id, held, minimum, maximum);
        const ButtonColors colors = ButtonPalette(kind, hovered, held);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(minimum, maximum, colors.background, compact ? Metrics::ControlRounding - 1.0f : Metrics::ControlRounding);
        const ImVec2 textPosition = Floor(ImVec2((minimum.x + maximum.x - textSize.x) * 0.5f, (minimum.y + maximum.y - textSize.y) * 0.5f));
        draw->PushClipRect(minimum, maximum, true);
        draw->AddText(font, fontSize, textPosition, colors.text, label, textEnd);
        draw->PopClipRect();
        ImGui::RenderNavCursor(bounds, id);
        return pressed;
    }

    void DrawCheck(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color, const float thickness) {
        const ImVec2 points[] = {
            ImVec2(center.x - size * 0.45f, center.y + size * 0.02f),
            ImVec2(center.x - size * 0.12f, center.y + size * 0.34f),
            ImVec2(center.x + size * 0.48f, center.y - size * 0.32f),
        };
        draw->AddPolyline(points, 3, color, ImDrawFlags_None, thickness);
    }

    // A filled circle with a glyph that names the tone: a check for success,
    // an exclamation mark for warnings and danger, and an "i" otherwise.
    void DrawToneIcon(ImDrawList* draw, const ImVec2 center, const float radius, const UiWidgets::Tone tone) {
        const ImU32 glyph = Col(IM_COL32(20, 20, 22, 255));
        draw->AddCircleFilled(center, radius, Col(UiWidgets::ToneColor(tone)), 24);
        switch (tone) {
            case UiWidgets::Tone::Success:
                DrawCheck(draw, center, radius * 1.05f, glyph, 2.0f);
                break;
            case UiWidgets::Tone::Warning:
            case UiWidgets::Tone::Danger:
                draw->AddLine(ImVec2(center.x, center.y - radius * 0.5f), ImVec2(center.x, center.y + radius * 0.12f), glyph, 2.2f);
                draw->AddCircleFilled(ImVec2(center.x, center.y + radius * 0.48f), 1.4f, glyph, 8);
                break;
            default:
                draw->AddCircleFilled(ImVec2(center.x, center.y - radius * 0.46f), 1.4f, glyph, 8);
                draw->AddLine(ImVec2(center.x, center.y - radius * 0.12f), ImVec2(center.x, center.y + radius * 0.52f), glyph, 2.2f);
                break;
        }
    }

    constexpr int kMaxSegments = 16;

    float SegmentContentWidth(const UiWidgets::Segment& segment, const float fontSize, const float badgeSize, const float gap) {
        float width = segment.label ? TextWidth(OverlayMenuTheme::StrongFont(), fontSize, segment.label) : 0.0f;
        if (segment.badge) width += gap + TextWidth(ImGui::GetFont(), badgeSize, segment.badge);
        return width;
    }

    int ToSegments(const char* const* labels, const int count, UiWidgets::Segment (&segments)[kMaxSegments]) {
        const int clamped = (std::min)(count, kMaxSegments);
        for (int index = 0; index < clamped; ++index) {
            segments[index] = UiWidgets::Segment{labels[index]};
        }
        return clamped;
    }

    // Selectable tile. An action tile keeps its label in the accent colour so
    // it reads as a button among plain choices.
    bool Tile(const char* strId, const char* label, const bool selected, const ImVec2& size, const UiWidgets::TileIconFn icon, const int iconValue, const bool action) {
        if (!strId) return false;

        ImGui::PushID(strId);
        const ImVec2 position = ImGui::GetCursorScreenPos();
        const ImGuiID id = ImGui::GetID("##choice");
        const bool clicked = ImGui::InvisibleButton("##choice", size);
        const bool hovered = ImGui::IsItemHovered();
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        ImVec2 minimum = position;
        ImVec2 maximum(position.x + size.x, position.y + size.y);
        PressBounds(id, ImGui::IsItemActive(), minimum, maximum);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        constexpr float rounding = Metrics::ControlRounding + 1.0f;
        const ImU32 background = selected ? Lerp(Palette::Fill, AccentRaw(), 0.22f) : (hovered ? Palette::FillHover : Palette::Fill);
        draw->AddRectFilled(minimum, maximum, Col(background), rounding);
        if (selected) draw->AddRect(ImVec2(minimum.x + 1.0f, minimum.y + 1.0f), ImVec2(maximum.x - 1.0f, maximum.y - 1.0f), AccentColor(), rounding - 1.0f, 0, 2.0f);

        const ImU32 content = selected || action ? AccentBrightColor() : Col(hovered ? Palette::Text : Palette::IconIdle);
        const ImVec2 center((minimum.x + maximum.x) * 0.5f, (minimum.y + maximum.y) * 0.5f);
        if (icon) {
            icon(draw, center, (std::min)(maximum.x - minimum.x, maximum.y - minimum.y) * 0.24f, content, iconValue);
            if (label && hovered) UiWidgets::Tooltip(label);
        } else if (label) {
            ImFont* font = selected || action ? OverlayMenuTheme::StrongFont() : ImGui::GetFont();
            const float width = TextWidth(font, FontSize(), label);
            draw->PushClipRect(minimum, maximum, true);
            draw->AddText(font, FontSize(), Floor(ImVec2(center.x - width * 0.5f, center.y - FontSize() * 0.5f)), content, label);
            draw->PopClipRect();
        }
        ImGui::RenderNavCursor(ImRect(position, ImVec2(position.x + size.x, position.y + size.y)), id);
        ImGui::PopID();
        return clicked;
    }

    // ---- Columns and scrolling -----------------------------------------

    struct ColumnsFrame {
        bool sideBySide = false;
        int index = 0;
        float width = 0.0f;
        float gap = 0.0f;
    };

    constexpr int kMaxColumnDepth = 4;
    ColumnsFrame g_columns[kMaxColumnDepth];
    int g_columnDepth = 0;

    void BeginColumnChild(const ColumnsFrame& frame) {
        ImGui::PushID(frame.index);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::BeginChild("##column", ImVec2(frame.width, 0.0f), ImGuiChildFlags_AutoResizeY, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();
    }

    void EndColumnChild() {
        EndFittedChild();
        ImGui::PopID();
    }

    struct SmoothScroll {
        // The child window from the previous frame.
        ImGuiWindow* window = nullptr;
        float target = 0.0f;
        // The glide keeps its own position: ImGui rounds the scroll it
        // applies to whole pixels, so reading it back would stall the glide
        // just short of its target.
        float presented = 0.0f;
        float velocity = 0.0f;
        // Wheel steps that don't add up to a row yet.
        float pending = 0.0f;
        bool gliding = false;
    };

    std::unordered_map<ImGuiID, SmoothScroll> g_smoothScrolls;
    SmoothScroll* g_preparedScroll = nullptr;
    // Where the scroll bar was grabbed, measured from its top.
    float g_scrollGrab = 0.0f;

    struct ScrollThumb {
        float top = 0.0f;
        float height = 0.0f;
    };

    // The thumb's length is the share of the content in view.
    ScrollThumb ScrollThumbIn(const ImGuiWindow* window, const float trackTop, const float trackHeight, const float viewHeight) {
        const float scrollMax = window->ScrollMax.y;
        const float height = std::clamp(trackHeight * viewHeight / (viewHeight + scrollMax), (std::min)(32.0f, trackHeight), trackHeight);
        return {trackTop + (trackHeight - height) * Clamp01(window->Scroll.y / scrollMax), height};
    }

    // The scroll bar shows while the content moves and for a moment after, and
    // under the pointer.
    float ScrollBarOpacity(ImGuiWindow* window, const bool pointedAt) {
        struct Movement {
            float scroll = 0.0f;
            float scrollMax = 0.0f;
            double shownUntil = 0.0;
        };
        static std::unordered_map<ImGuiID, Movement> movements;
        const ImGuiID id = window->GetID("##scrollBarOpacity");
        const float scroll = window->Scroll.y;
        const float scrollMax = window->ScrollMax.y;
        Movement& movement = movements.try_emplace(id, Movement{scroll, scrollMax}).first->second;
        // Content of another length is another page, which nobody scrolled.
        if (movement.scroll != scroll && movement.scrollMax == scrollMax) movement.shownUntil = ImGui::GetTime() + 0.7;
        movement.scroll = scroll;
        movement.scrollMax = scrollMax;
        const bool shown = pointedAt || ImGui::GetTime() < movement.shownUntil;
        return OverlayMenuTheme::SmoothAnimation(id, shown ? 1.0f : 0.0f, shown ? 18.0f : 8.0f);
    }
} // namespace

namespace UiWidgets {
    ImU32 ToneColor(const Tone tone) {
        switch (tone) {
            case Tone::Accent:
                return ImGui::ColorConvertFloat4ToU32(ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
            case Tone::Success:
                return Palette::Success;
            case Tone::Warning:
                return Palette::Warning;
            case Tone::Danger:
                return Palette::Danger;
            case Tone::Info:
                return Palette::Info;
            case Tone::Neutral:
            default:
                return Palette::TextMuted;
        }
    }

    // ---- Page structure ------------------------------------------------

    namespace {
        struct HeaderViews {
            const char* const* labels = nullptr;
            int count = 0;
            int* selected = nullptr;
        };

        // Marks a page window that drew its own toolbar title this frame. It
        // lives in the window's storage because the page and the menu that
        // draws the toolbar can run in different modules.
        ImGuiID ToolbarTitleKey(const ImGuiWindow* page) {
            return ImHashStr("##toolbarTitle", 0, page->ID);
        }

        void DrawChevronDown(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color) {
            const ImVec2 points[] = {
                ImVec2(center.x - size * 0.5f, center.y - size * 0.25f),
                ImVec2(center.x, center.y + size * 0.25f),
                ImVec2(center.x + size * 0.5f, center.y - size * 0.25f),
            };
            draw->AddPolyline(points, 3, color, ImDrawFlags_None, 1.6f);
        }

        // The pop-up list of views under the toolbar title, with a check on
        // the chosen one.
        bool ViewMenu(const HeaderViews& views, const ImVec2& anchor) {
            ImGui::SetNextWindowPos(anchor, ImGuiCond_Always, ImVec2(0.5f, 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 4.0f));
            const bool open = ImGui::BeginPopup("##viewMenu");
            ImGui::PopStyleVar();
            if (!open) return false;

            // The rows touch, so every point in the menu picks a view.
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
            const float rowHeight = ImGui::GetFrameHeight() + 6.0f;
            const float checkColumn = std::round(FontSize() * 1.6f);
            float labelWidth = 0.0f;
            for (int index = 0; index < views.count; ++index)
                labelWidth = (std::max)(labelWidth, TextWidth(OverlayMenuTheme::StrongFont(), FontSize(), views.labels[index]));
            const float rowWidth = std::ceil(checkColumn + labelWidth + FontSize() * 1.5f);

            bool changed = false;
            ImDrawList* draw = ImGui::GetWindowDrawList();
            for (int index = 0; index < views.count; ++index) {
                ImGui::PushID(index);
                const ImVec2 position = ImGui::GetCursorScreenPos();
                const bool pressed = ImGui::InvisibleButton("##view", ImVec2(rowWidth, rowHeight));
                const bool hovered = ImGui::IsItemHovered();
                if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
                const bool chosen = *views.selected == index;
                if (hovered) draw->AddRectFilled(position, ImVec2(position.x + rowWidth, position.y + rowHeight), Col(Palette::FillHover), Metrics::ControlRounding);
                if (chosen) DrawCheck(draw, ImVec2(position.x + checkColumn * 0.55f, position.y + rowHeight * 0.5f), FontSize() * 0.7f, AccentBrightColor(), 2.0f);
                ImFont* font = chosen ? OverlayMenuTheme::StrongFont() : ImGui::GetFont();
                draw->AddText(font, FontSize(), Floor(ImVec2(position.x + checkColumn, position.y + (rowHeight - FontSize()) * 0.5f)), Col(Palette::Text), views.labels[index]);
                if (pressed) {
                    changed = !chosen;
                    *views.selected = index;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::PopID();
            }
            ImGui::PopStyleVar();
            ImGui::EndPopup();
            return changed;
        }

        // Once the header scrolls away, the page name in the toolbar's middle
        // also names the chosen view and opens a menu of the views. The
        // toolbar is the menu window's band above the page.
        bool ToolbarTitleMenu(const char* title, const HeaderViews& views) {
            ImGuiWindow* page = ImGui::GetCurrentWindow();
            ImGuiWindow* menu = page->ParentWindow;
            const float height = ImGui::GetFrameHeight();
            const float toolbarHeight = menu ? page->Pos.y - menu->Pos.y : 0.0f;
            if (toolbarHeight < height || *views.selected < 0 || *views.selected >= views.count) return false;
            page->StateStorage.SetBool(ToolbarTitleKey(page), true);

            const float reveal = ToolbarTitleReveal(page->Scroll.y);
            if (reveal <= 0.0f) return false;

            ImFont* strong = OverlayMenuTheme::StrongFont();
            const float fontSize = FontSize();
            const char* view = views.labels[*views.selected];
            const float gap = std::round(fontSize * 0.5f);
            const float chevron = std::round(fontSize * 0.55f);
            const float titleWidth = std::ceil(TextWidth(strong, fontSize, title));
            const float viewWidth = TextWidth(ImGui::GetFont(), fontSize, view);
            // The view stands on a surface of its own after the page's name.
            const float viewLeft = titleWidth + std::round(fontSize * 0.65f);
            const ImVec2 size(std::ceil(viewLeft + gap + viewWidth + gap + chevron + gap), height);
            const float lift = OverlayMenuTheme::ReduceMotion() ? 0.0f : (1.0f - reveal) * 6.0f;
            const ImVec2 position(std::floor(menu->Pos.x + (menu->Size.x - size.x) * 0.5f), std::floor(menu->Pos.y + (toolbarHeight - height) * 0.5f + lift));

            const ImVec2 cursor = ImGui::GetCursorScreenPos();
            // The child sits above the page, so the page's clip is widened to it.
            ImGui::PushClipRect(position, ImVec2(position.x + size.x, position.y + size.y), false);
            ImGui::SetCursorScreenPos(position);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            ImGui::BeginChild("##toolbarTitle", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings);
            ImGui::PopStyleVar();

            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * reveal);
            const bool pressed = ImGui::InvisibleButton("##title", size);
            const bool hovered = ImGui::IsItemHovered();
            const bool open = ImGui::IsPopupOpen("##viewMenu");
            if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const float textY = std::floor(position.y + (height - fontSize) * 0.5f);
            draw->AddText(strong, fontSize, ImVec2(position.x, textY), Col(Palette::Text), title);
            const float viewInset = std::round(height * 0.08f);
            draw->AddRectFilled(ImVec2(position.x + viewLeft, position.y + viewInset), ImVec2(position.x + size.x, position.y + height - viewInset), Col(hovered || open ? Palette::FillHover : Palette::Fill), Metrics::ControlRounding);
            const float viewX = position.x + viewLeft + gap;
            draw->AddText(ImGui::GetFont(), fontSize, ImVec2(viewX, textY), Col(Palette::Text), view);
            DrawChevronDown(draw, ImVec2(viewX + viewWidth + gap + chevron * 0.5f, position.y + height * 0.5f + 1.0f), chevron, Col(Palette::TextMuted));
            ImGui::PopStyleVar();

            if (pressed) ImGui::OpenPopup("##viewMenu");
            const bool changed = ViewMenu(views, ImVec2(position.x + (viewLeft + size.x) * 0.5f, position.y + size.y + 6.0f));
            ImGui::EndChild();
            ImGui::PopClipRect();
            ImGui::SetCursorScreenPos(cursor);
            return changed;
        }

        bool DrawPageHeader(const char* title, const char* subtitle, bool* enabled, const char* enabledHelp, const bool canToggle, const HeaderViews& views) {
            if (!title) return false;
            const bool searchedView = FollowSearchViews(views.labels, views.count, views.selected);

            const float titleSize = std::round(FontSize() * 1.75f);
            const float frameHeight = ImGui::GetFrameHeight();
            const float lineHeight = (std::max)(std::round(titleSize * 1.2f), frameHeight);
            const float width = ImGui::GetContentRegionAvail().x;
            const ImVec2 origin = Floor(ImGui::GetCursorScreenPos());

            Segment segments[kMaxSegments];
            const int segmentCount = views.labels ? ToSegments(views.labels, views.count, segments) : 0;
            float controlWidth = 0.0f;
            if (enabled) controlWidth = SwitchWidth();
            if (segmentCount > 0) controlWidth = SegmentedWidth(segments, segmentCount);
            const float titleWidth = width - (controlWidth > 0.0f ? controlWidth + RowGap() : 0.0f);

            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->PushClipRect(origin, ImVec2(origin.x + titleWidth, origin.y + lineHeight), true);
            draw->AddText(OverlayMenuTheme::StrongFont(), titleSize, ImVec2(origin.x, std::floor(origin.y + (lineHeight - titleSize) * 0.5f)), Col(Palette::Text), title);
            draw->PopClipRect();
            ImGui::Dummy(ImVec2(width, lineHeight));
            const ImVec2 afterTitle = ImGui::GetCursorScreenPos();

            bool changed = false;
            const ImVec2 control(origin.x + width - controlWidth, std::floor(origin.y + (lineHeight - frameHeight) * 0.5f));
            if (enabled) {
                ImGui::SetCursorScreenPos(control);
                if (!canToggle) ImGui::BeginDisabled();
                changed = ToggleSwitch("##pageToggle", enabled);
                if (!canToggle) ImGui::EndDisabled();
                if (enabledHelp && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) Tooltip(enabledHelp);
            }
            bool headerViewChanged = false;
            bool toolbarViewChanged = false;
            if (segmentCount > 0) {
                ImGui::SetCursorScreenPos(control);
                headerViewChanged = Segmented("##views", segments, segmentCount, views.selected, controlWidth);
                // A page read for the search has no toolbar above it.
                if (!ReadingForSearch()) toolbarViewChanged = ToolbarTitleMenu(title, views);
            }
            ImGui::SetCursorScreenPos(afterTitle);

            if (subtitle && *subtitle) {
                ImGui::SetCursorScreenPos(ImVec2(afterTitle.x, afterTitle.y - ImGui::GetStyle().ItemSpacing.y + 2.0f));
                const float wrap = ProseWidth(width);
                const ImVec2 position = Floor(ImGui::GetCursorScreenPos());
                draw->AddText(ImGui::GetFont(), FontSize(), position, Col(Palette::TextMuted), subtitle, nullptr, wrap);
                ImGui::Dummy(ImVec2(width, WrappedHeight(ImGui::GetFont(), FontSize(), subtitle, wrap)));
            }
            ImGui::Dummy(ImVec2(0.0f, 4.0f));

            // A view chosen in the header opens at the top of the page. One
            // chosen in the toolbar opens just below the header, so the menu
            // stays in the toolbar. A new view can take a few frames to reach
            // its full height, so the page holds that scroll's height
            // meanwhile instead of letting it snap back to the top.
            ImGuiWindow* page = ImGui::GetCurrentWindow();
            const ImGuiID heldScrollKey = ImHashStr("##heldScroll", 0, page->ID);
            const ImGuiID heldUntilKey = ImHashStr("##heldUntil", 0, page->ID);
            if (headerViewChanged) ImGui::SetScrollY(0.0f);
            if (toolbarViewChanged) {
                const float scroll = ImGui::GetCursorPosY() - page->WindowPadding.y;
                ImGui::SetScrollY(scroll);
                page->StateStorage.SetFloat(heldScrollKey, scroll);
                page->StateStorage.SetInt(heldUntilKey, ImGui::GetFrameCount() + 10);
            }
            if (ImGui::GetFrameCount() < page->StateStorage.GetInt(heldUntilKey)) {
                const float held = page->DC.CursorStartPos.y + page->StateStorage.GetFloat(heldScrollKey) + page->Size.y;
                page->DC.CursorMaxPos.y = (std::max)(page->DC.CursorMaxPos.y, held);
            }
            return changed || headerViewChanged || toolbarViewChanged || searchedView;
        }
    } // namespace

    bool SearchViews(const char* const* names, const int count, int* view) {
        return FollowSearchViews(names, count, view);
    }

    bool ReadingForSearch() {
        const MenuSearch::Link* link = SearchLink();
        return link && link->reading;
    }

    void EndSearchRead() {
        if (!g_readView.view) return;
        *g_readView.view = g_readView.shown;
        g_readView = {};
    }

    bool PageHeader(const char* title, const char* subtitle, bool* enabled, const char* enabledHelp, const bool canToggle) {
        return DrawPageHeader(title, subtitle, enabled, enabledHelp, canToggle, {});
    }

    bool PageHeader(const char* title, const char* subtitle, const char* const* views, const int viewCount, int* view) {
        if (!views || viewCount <= 0 || !view) return PageHeader(title, subtitle);
        return DrawPageHeader(title, subtitle, nullptr, nullptr, true, {views, viewCount, view});
    }

    float ToolbarTitleReveal(const float scroll) {
        return Clamp01((scroll - 34.0f) / 26.0f);
    }

    bool TakeToolbarTitle() {
        ImGuiWindow* page = ImGui::GetCurrentWindow();
        const bool taken = page->StateStorage.GetBool(ToolbarTitleKey(page));
        page->StateStorage.SetBool(ToolbarTitleKey(page), false);
        return taken;
    }

    void BeginSection(const char* title, const char* info) {
        const bool titled = title && *title;
        if (titled) {
            ImGui::Dummy(ImVec2(0.0f, std::round(FontSize() * 0.4f)));
            ImGui::PushID(title);
        } else {
            ImGui::PushID(NextUntitledSection());
        }

        const SharedColumn column = OpenSharedColumn(ImGui::GetContentRegionAvail().x);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(ShownInResult() ? IM_COL32(0, 0, 0, 0) : Palette::BoxBg));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, Metrics::CardRounding);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Metrics::CardPadding, 0.0f));
        ImGui::BeginChild("##section", ImVec2(0.0f, 0.0f), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar(3);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));

        ImGuiWindow* window = ImGui::GetCurrentWindow();
        if (g_sectionDepth < kMaxSections) g_sections[g_sectionDepth] = {window, 0, false, column, 0.0f, column.stacked, false, column.stackedWidth};
        ++g_sectionDepth;
        g_sectionTitle = titled ? title : nullptr;
        if (titled) GroupTitle(title, RowPadding() + 3.0f, info);
    }

    void EndSection(const char* footer) {
        g_sectionTitle = nullptr;
        if (g_sectionDepth > 0) {
            --g_sectionDepth;
            if (g_sectionDepth < kMaxSections) {
                const SectionFrame& frame = g_sections[g_sectionDepth];
                ImGuiStorage& storage = *frame.column.storage;
                storage.SetFloat(frame.column.widestKey, (std::max)(storage.GetFloat(frame.column.widestKey, 0.0f), frame.widest));
                if (frame.tooWide) storage.SetBool(frame.column.tooWideKey, true);
                storage.SetFloat(frame.column.stackedWidestKey, (std::max)(storage.GetFloat(frame.column.stackedWidestKey, 0.0f), frame.stackedWidest));
            }
        }
        ImGui::PopStyleVar();
        DrawRim();
        EndFittedChild();
        ImGui::PopStyleColor();
        ImGui::PopID();

        if (!footer || !*footer) return;
        const float width = ImGui::GetContentRegionAvail().x - Metrics::CardPadding * 2.0f;
        const float wrap = ProseWidth(width);
        const ImVec2 cursor = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(cursor.x, cursor.y - ImGui::GetStyle().ItemSpacing.y + 6.0f));
        const ImVec2 position = Floor(ImGui::GetCursorScreenPos());
        ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), SmallSize(), ImVec2(position.x + Metrics::CardPadding, position.y), Col(Palette::TextMuted), footer, nullptr, wrap);
        ImGui::Dummy(ImVec2(width, WrappedHeight(ImGui::GetFont(), SmallSize(), footer, wrap)));
    }

    void BeginBlock() {
        RowDivider(ImGui::GetCursorScreenPos());
        if (SectionFrame* section = CurrentSection()) section->inBlock = true;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f, 8.0f));
        ImGui::Dummy(ImVec2(0.0f, (std::max)(0.0f, RowPadding() + 2.0f - 8.0f)));
    }

    void EndBlock() {
        ImGui::PopStyleVar();
        ImGui::Dummy(ImVec2(0.0f, (std::max)(0.0f, RowPadding() + 2.0f - 8.0f)));
        if (g_sectionDepth > 0 && g_sectionDepth <= kMaxSections && g_sections[g_sectionDepth - 1].window == ImGui::GetCurrentWindow()) g_sections[g_sectionDepth - 1].inBlock = false;
    }

    void SectionHeader(const char* text, const char* info) {
        if (!text || !*text) return;
        GroupTitle(text, std::round(FontSize() * 0.7f), info);
    }

    void SubHeader(const char* text) {
        if (!text || !*text) return;
        const float size = SmallSize();
        ImFont* font = OverlayMenuTheme::StrongFont();
        const ImVec2 position = Floor(ImGui::GetCursorScreenPos());
        ImGui::GetWindowDrawList()->AddText(font, size, position, Col(Palette::TextMuted), text);
        ImGui::Dummy(ImVec2(TextWidth(font, size, text), size));
    }

    void Caption(const char* text) {
        if (!text || !*text) return;
        if (CurrentSection()) {
            const ImVec2 origin = Floor(ImGui::GetCursorScreenPos());
            const float width = ImGui::GetContentRegionAvail().x;
            const float wrap = ProseWidth(width);
            const float height = WrappedHeight(ImGui::GetFont(), SmallSize(), text, wrap) + RowPadding() * 2.0f;
            RowDivider(origin);
            ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), SmallSize(), ImVec2(origin.x, origin.y + RowPadding()), Col(Palette::TextMuted), text, nullptr, wrap);
            ImGui::Dummy(ImVec2(width, height));
            return;
        }
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(Palette::TextMuted));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ProseWidth(ImGui::GetContentRegionAvail().x));
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
    }

    void FactLine(const ImVec2& position, const float width, const std::vector<Fact>& facts, const float scale) {
        const float size = FontSize() * scale;
        const float right = position.x + width;
        ImVec2 at = Floor(position);
        for (const Fact& fact : facts) {
            if (fact.text.empty()) continue;
            const char* end = fact.text.c_str() + fact.text.size();
            ImFont* font = fact.strong ? OverlayMenuTheme::StrongFont() : ImGui::GetFont();
            const ImVec2 textSize(TextWidth(font, size, fact.text.c_str(), end), size);
            // Neither the fact fits nor a letter with the dots after it.
            if (right - at.x < (std::min)(textSize.x, size * 1.5f)) return;
            ImGui::PushFont(font, size);
            ImGui::PushStyleColor(ImGuiCol_Text, fact.color);
            ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), at, ImVec2(right, at.y + size * 1.4f), right, fact.text.c_str(), end, &textSize);
            ImGui::PopStyleColor();
            ImGui::PopFont();
            at.x += std::ceil(textSize.x + FactGap(size));
        }
    }

    float FactLineWidth(const std::vector<Fact>& facts, const float scale) {
        const float size = FontSize() * scale;
        float width = 0.0f;
        for (const Fact& fact : facts)
            if (!fact.text.empty()) width += std::ceil(TextWidth(fact.strong ? OverlayMenuTheme::StrongFont() : ImGui::GetFont(), size, fact.text.c_str()) + FactGap(size));
        return (std::max)(0.0f, width - FactGap(size));
    }

    void HelpMarker(const char* description) {
        if (!description || !*description) return;
        const float referenceCenterY = (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f;
        ImGui::SameLine(0.0f, 6.0f);
        const float diameter = InfoDiameter();
        const ImVec2 position = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(diameter, diameter));
        InfoBubble(ImGui::GetID(description), description, ImVec2(std::floor(position.x + diameter * 0.5f), std::floor(referenceCenterY) + 0.5f));
    }

    // Tooltips fade in when they first show. Moving straight from one tooltip
    // to the next keeps them fully visible.
    void BeginTooltip() {
        const float appear = OverlayMenuTheme::AppearAnimation(ImHashStr("##wolperTooltip"), 22.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * appear);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(11.0f, 7.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, Metrics::ControlRounding + 1.0f);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(Palette::Popup));
        ImGui::BeginTooltip();
    }

    void EndTooltip() {
        ImGui::EndTooltip();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);
    }

    bool ClosePopup() {
        const ImVector<ImGuiPopupData>& popups = ImGui::GetCurrentContext()->OpenPopupStack;
        if (popups.empty()) return false;
        const ImGuiWindow* window = popups.back().Window;
        if (window && !(window->Flags & ImGuiWindowFlags_Modal)) ImGui::ClosePopupToLevel(popups.Size - 1, true);
        return true;
    }

    namespace {
        constexpr char kTooltipNoteSeparator = '\x1F';

        char ToneCode(const Tone tone) {
            switch (tone) {
                case Tone::Accent:
                    return 'a';
                case Tone::Success:
                    return 's';
                case Tone::Warning:
                    return 'w';
                case Tone::Danger:
                    return 'd';
                case Tone::Info:
                    return 'i';
                default:
                    return 'n';
            }
        }

        Tone ToneFromCode(const char code) {
            switch (code) {
                case 'a':
                    return Tone::Accent;
                case 's':
                    return Tone::Success;
                case 'w':
                    return Tone::Warning;
                case 'd':
                    return Tone::Danger;
                case 'i':
                    return Tone::Info;
                default:
                    return Tone::Neutral;
            }
        }
    } // namespace

    const char* FormatTooltipNote(char* buffer, const std::size_t size, const char* text, const Tone tone, const char* note) {
        if (!buffer || size == 0) return text;
        if (!note || !*note) {
            std::snprintf(buffer, size, "%s", text ? text : "");
            return buffer;
        }
        std::snprintf(buffer, size, "%s%c%c%s", text ? text : "", kTooltipNoteSeparator, ToneCode(tone), note);
        return buffer;
    }

    void Tooltip(const char* text) {
        if (!text || !*text) return;
        const char* separator = std::strchr(text, kTooltipNoteSeparator);
        BeginTooltip();
        ImGui::PushTextWrapPos(FontSize() * 24.0f);
        if (separator && separator[1] && separator[2]) {
            if (separator > text) ImGui::TextUnformatted(text, separator);
            const Tone tone = ToneFromCode(separator[1]);
            const ImU32 color = tone == Tone::Neutral ? Col(Palette::TextMuted) : Col(ToneColor(tone));
            ImGui::Dummy(ImVec2(0.0f, 1.0f));
            ImGui::PushFont(OverlayMenuTheme::StrongFont(), SmallSize());
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextUnformatted(separator + 2);
            ImGui::PopStyleColor();
            ImGui::PopFont();
        } else {
            ImGui::TextUnformatted(text);
        }
        ImGui::PopTextWrapPos();
        EndTooltip();
    }

    void StatusLine(const Tone tone, const char* text, const char* detail, const bool pulse) {
        if (!text) return;
        const float radius = std::round(FontSize() * 0.25f);
        const bool alarming = tone == Tone::Warning || tone == Tone::Danger;
        const RowText rowText{text, detail, alarming ? ToneColor(tone) : Palette::Text, nullptr};
        // The text starts at the indent of dependent options, so actions
        // indented under a status line up with it.
        const float gap = std::round(FontSize() * 0.6f);
        const float dotColumn = (std::max)(radius * 2.0f, Metrics::RevealIndent - gap);
        if (CurrentSection()) {
            LayoutRow(rowText, dotColumn, 0.0f, 0.0f, false);
        } else {
            // Outside a list the status keeps to its text height, with the
            // dot beside the first line.
            const ImVec2 origin = Floor(ImGui::GetCursorScreenPos());
            const float width = ImGui::GetContentRegionAvail().x;
            const float leading = dotColumn + gap;
            const float height = LabelBlockHeight(rowText, width - leading);
            DrawLabelBlock(rowText, ImVec2(origin.x + leading, origin.y), width - leading);
            g_row = {origin, width, height, ImVec2(origin.x + dotColumn * 0.5f, origin.y + std::round(FontSize() * 0.55f)), ImVec2(origin.x + leading, origin.y), width - leading};
        }
        // Only work in progress pulses; a settled state is still.
        const float breathe = pulse ? 0.35f + 0.65f * (0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 3.0f)) : 1.0f;
        ImGui::GetWindowDrawList()->AddCircleFilled(g_row.leading, radius, ImGui::GetColorU32(ToneColor(tone), breathe), 16);
        FinishRow();
    }

    void Notice(const Tone tone, const char* title, const char* body) {
        const float width = ImGui::GetContentRegionAvail().x;
        constexpr float pad = Metrics::CardPadding;
        const float iconRadius = std::round(FontSize() * 0.55f);
        const float textX = pad + iconRadius * 2.0f + std::round(FontSize() * 0.7f);
        const float textWidth = (std::max)(1.0f, (std::min)(width - textX - pad, FontSize() * 46.0f));
        const bool hasTitle = title && *title;
        const bool hasBody = body && *body;
        ImFont* titleFont = OverlayMenuTheme::StrongFont();
        const float titleHeight = hasTitle ? WrappedHeight(titleFont, FontSize(), title, textWidth) : 0.0f;
        const float bodyHeight = hasBody ? WrappedHeight(ImGui::GetFont(), SmallSize(), body, textWidth) : 0.0f;
        const float gap = hasTitle && hasBody ? 3.0f : 0.0f;
        const float textHeight = titleHeight + gap + bodyHeight;
        const float height = std::round(pad * 1.6f + (std::max)(iconRadius * 2.0f, textHeight));

        const ImVec2 minimum = Floor(ImGui::GetCursorScreenPos());
        const ImVec2 maximum(minimum.x + width, minimum.y + height);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImU32 surface = tone == Tone::Neutral ? Palette::BoxBg : Lerp(Palette::BoxBg, ToneColor(tone), 0.11f);
        draw->AddRectFilled(minimum, maximum, Col(surface), Metrics::CardRounding);
        const float textTop = std::floor(minimum.y + (height - textHeight) * 0.5f);
        DrawToneIcon(draw, ImVec2(minimum.x + pad + iconRadius, hasTitle ? textTop + std::round(FontSize() * 0.55f) : minimum.y + height * 0.5f), iconRadius, tone);
        float y = textTop;
        if (hasTitle) {
            draw->AddText(titleFont, FontSize(), ImVec2(minimum.x + textX, y), Col(Palette::Text), title, nullptr, textWidth);
            y += titleHeight + gap;
        }
        if (hasBody) draw->AddText(ImGui::GetFont(), SmallSize(), ImVec2(minimum.x + textX, y), Col(Palette::TextMuted), body, nullptr, textWidth);
        ImGui::Dummy(ImVec2(width, height));
    }

    bool BeginCard(const char* id, const ImVec2& size, const ImU32 accent, const ImGuiWindowFlags flags) {
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, Metrics::CardRounding);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Metrics::CardPadding, Metrics::CardPadding - 2.0f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImGui::ColorConvertU32ToFloat4(ShownInResult() ? IM_COL32(0, 0, 0, 0) : accent ? Lerp(Palette::BoxBg, accent, 0.1f) : Palette::BoxBg));

        ImGuiChildFlags childFlags = ImGuiChildFlags_AlwaysUseWindowPadding;
        ImGuiWindowFlags windowFlags = flags;
        if (size.y == 0.0f) {
            childFlags |= ImGuiChildFlags_AutoResizeY;
            windowFlags |= ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        }
        return ImGui::BeginChild(id, size, childFlags, windowFlags);
    }

    void EndCard() {
        DrawRim();
        EndFittedChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(3);
    }

    bool BeginColumns(const char* id, const int count, const float minimumColumnWidth) {
        ColumnsFrame frame;
        frame.gap = std::round(FontSize() * 1.4f);
        const float available = ImGui::GetContentRegionAvail().x;
        frame.sideBySide = count > 1 && available >= minimumColumnWidth * static_cast<float>(count) + frame.gap * static_cast<float>(count - 1);
        frame.width = std::floor((available - frame.gap * static_cast<float>(count - 1)) / static_cast<float>((std::max)(count, 1)));
        ImGui::PushID(id);
        if (g_columnDepth < kMaxColumnDepth) g_columns[g_columnDepth] = frame;
        ++g_columnDepth;
        if (frame.sideBySide) BeginColumnChild(frame);
        return frame.sideBySide;
    }

    void NextColumn() {
        if (g_columnDepth == 0 || g_columnDepth > kMaxColumnDepth) return;
        ColumnsFrame& frame = g_columns[g_columnDepth - 1];
        if (!frame.sideBySide) return;
        EndColumnChild();
        ImGui::SameLine(0.0f, frame.gap);
        ++frame.index;
        BeginColumnChild(frame);
    }

    void EndColumns() {
        if (g_columnDepth == 0) return;
        if (g_columnDepth <= kMaxColumnDepth && g_columns[g_columnDepth - 1].sideBySide) EndColumnChild();
        --g_columnDepth;
        ImGui::PopID();
    }

    float PageRoom() {
        const ImGuiStyle& style = ImGui::GetStyle();
        return (std::max)(0.0f, std::floor(ImGui::GetWindowHeight() - style.WindowPadding.y - Metrics::PageBottomSpacing - style.ItemSpacing.y - ImGui::GetCursorPosY()));
    }

    StackedRows::StackedRows() {
        ++g_stackedRows;
    }

    StackedRows::~StackedRows() {
        --g_stackedRows;
    }

    Region::Region(const ImVec2 position, const float width) : m_window(ImGui::GetCurrentWindow()), m_position(position), m_indent(m_window->DC.Indent.x), m_contentRight(m_window->ContentRegionRect.Max.x), m_workRight(m_window->WorkRect.Max.x) {
        m_window->DC.Indent.x = position.x - m_window->Pos.x - m_window->DC.ColumnsOffset.x;
        m_window->ContentRegionRect.Max.x = position.x + width;
        m_window->WorkRect.Max.x = position.x + width;
        ImGui::SetCursorScreenPos(position);
    }

    Region::~Region() {
        m_window->DC.Indent.x = m_indent;
        m_window->ContentRegionRect.Max.x = m_contentRight;
        m_window->WorkRect.Max.x = m_workRight;
        ImGui::SetCursorScreenPos(m_position);
    }

    float Region::Bottom() const {
        return ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y;
    }

    void DrawShadow(ImDrawList* draw, const ImVec2& minimum, const ImVec2& maximum, const float rounding, const float strength) {
        // Stacked translucent shapes, each a little larger and lower, add up
        // to a shadow that is darkest near the edge and falls toward the
        // bottom.
        constexpr int layers = 6;
        for (int layer = layers; layer >= 1; --layer) {
            const float spread = static_cast<float>(layer) * 3.0f;
            const float alpha = strength * (1.0f - static_cast<float>(layer - 1) / layers) / layers;
            draw->AddRectFilled(ImVec2(minimum.x - spread, minimum.y - spread * 0.5f), ImVec2(maximum.x + spread, maximum.y + spread * 1.5f), ImGui::GetColorU32(IM_COL32(0, 0, 0, 255), alpha), rounding + spread);
        }
    }

    void PushHudStyle(const char* appearId, const float opacity, const ImVec2& padding) {
        const float appear = appearId ? OverlayMenuTheme::AppearAnimation(ImHashStr(appearId)) : 1.0f;
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::ColorConvertU32ToFloat4(UiColor::WithAlpha(Palette::WindowBg, static_cast<unsigned>(Clamp01(opacity) * 255.0f))));
        ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(IM_COL32(255, 255, 255, 26)));
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * appear);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Metrics::WindowRounding);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
    }

    void PopHudStyle() {
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(2);
    }

    // ---- Controls ------------------------------------------------------

    bool ToggleSwitch(const char* strId, bool* value) {
        if (!strId || !value) return false;

        ImGui::PushID(strId);
        const ImGuiID id = ImGui::GetID("##toggle");
        const ImVec2 position = ImGui::GetCursorScreenPos();
        const bool keyed = SwitchKeyed(*value);
        const bool pressed = ImGui::InvisibleButton("##toggle", ImVec2(SwitchWidth(), ImGui::GetFrameHeight())) || keyed;
        const bool hovered = ImGui::IsItemHovered();
        const bool held = ImGui::IsItemActive();
        if (ImGui::IsItemActivated() || keyed) PlaySwitchSound(value);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (pressed) *value = !*value;
        DrawSwitch(id, *value, position, hovered, held);
        ImGui::RenderNavCursor(ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()), id);
        ImGui::PopID();
        return pressed;
    }

    bool Button(const char* label, const ImVec2& size, const ButtonKind kind) {
        return DrawButton(label, size, false, kind);
    }

    bool SmallButton(const char* label) {
        return DrawButton(label, ImVec2(0.0f, 0.0f), true, ButtonKind::Secondary);
    }

    float ButtonWidth(const char* label, const ButtonKind kind) {
        if (!label) return 0.0f;
        return TextWidth(ButtonFont(kind), FontSize(), label, ImGui::FindRenderedTextEnd(label)) + ButtonPadding(FontSize(), false) * 2.0f;
    }

    ImVec2 SmallButtonSize(const char* label) {
        if (!label) return {};
        const float size = SmallSize();
        return ImVec2(TextWidth(ButtonFont(ButtonKind::Secondary), size, label, ImGui::FindRenderedTextEnd(label)) + ButtonPadding(size, true) * 2.0f, size + SmallButtonPaddingY() * 2.0f);
    }

    namespace {
        void DrawIconGlyph(ImDrawList* draw, const UiWidgets::Icon icon, const ImVec2 minimum, const ImVec2 maximum, const ImU32 glyph) {
            using UiWidgets::Icon;
            const float extent = maximum.x - minimum.x;
            const ImVec2 center((minimum.x + maximum.x) * 0.5f, (minimum.y + maximum.y) * 0.5f);
            switch (icon) {
                case Icon::Edit: {
                    const ImVec2 tip(center.x - extent * 0.22f, center.y + extent * 0.22f);
                    const ImVec2 bodyStart(center.x - extent * 0.11f, center.y + extent * 0.11f);
                    const ImVec2 bodyEnd(center.x + extent * 0.16f, center.y - extent * 0.16f);
                    const ImVec2 side(extent * 0.05f, extent * 0.05f);
                    draw->AddTriangleFilled(tip, ImVec2(bodyStart.x + side.x, bodyStart.y + side.y), ImVec2(bodyStart.x - side.x, bodyStart.y - side.y), glyph);
                    draw->AddQuadFilled(ImVec2(bodyStart.x + side.x, bodyStart.y + side.y), ImVec2(bodyEnd.x + side.x, bodyEnd.y + side.y), ImVec2(bodyEnd.x - side.x, bodyEnd.y - side.y), ImVec2(bodyStart.x - side.x, bodyStart.y - side.y), glyph);
                    break;
                }
                case Icon::Delete: {
                    const float left = center.x - extent * 0.15f;
                    const float right = center.x + extent * 0.15f;
                    const float top = center.y - extent * 0.11f;
                    const float bottom = center.y + extent * 0.22f;
                    draw->AddRect(ImVec2(left, top), ImVec2(right, bottom), glyph, 2.0f, 0, 1.6f);
                    draw->AddLine(ImVec2(center.x - extent * 0.22f, top - extent * 0.08f), ImVec2(center.x + extent * 0.22f, top - extent * 0.08f), glyph, 1.6f);
                    draw->AddLine(ImVec2(center.x - extent * 0.07f, top - extent * 0.15f), ImVec2(center.x + extent * 0.07f, top - extent * 0.15f), glyph, 1.6f);
                    break;
                }
                case Icon::Undo:
                case Icon::Redo: {
                    // An arrow that turns back on itself: left for undo, right for redo.
                    constexpr float quarterTurn = std::numbers::pi_v<float> * 0.5f;
                    const float forward = icon == Icon::Redo ? 1.0f : -1.0f;
                    const float bend = extent * 0.11f;
                    const float head = extent * 0.1f;
                    const ImVec2 tip(center.x + forward * extent * 0.2f, center.y - extent * 0.08f);
                    draw->PathLineTo(tip);
                    draw->PathArcTo(ImVec2(center.x - forward * extent * 0.08f, tip.y + bend), bend, -quarterTurn, -quarterTurn - forward * quarterTurn * 2.0f);
                    draw->PathLineTo(ImVec2(center.x + forward * extent * 0.06f, tip.y + bend * 2.0f));
                    draw->PathStroke(glyph, 0, 1.7f);
                    draw->PathLineTo(ImVec2(tip.x - forward * head, tip.y - head));
                    draw->PathLineTo(tip);
                    draw->PathLineTo(ImVec2(tip.x - forward * head, tip.y + head));
                    draw->PathStroke(glyph, 0, 1.7f);
                    break;
                }
                case Icon::Copy: {
                    // A sheet in front of another, of which only what sticks out is drawn.
                    constexpr float turn = std::numbers::pi_v<float>;
                    const float sheet = std::round(extent * 0.27f);
                    const float offset = std::round(extent * 0.1f);
                    const float corner = extent * 0.05f;
                    const ImVec2 back(std::floor(center.x - (sheet + offset) * 0.5f) + 0.5f, std::floor(center.y - (sheet + offset) * 0.5f) + 0.5f);
                    const ImVec2 front(back.x + offset, back.y + offset);
                    draw->AddRect(ImVec2(front.x - 0.5f, front.y - 0.5f), ImVec2(front.x + sheet + 0.5f, front.y + sheet + 0.5f), glyph, corner, 0, 1.6f);
                    draw->PathArcTo(ImVec2(back.x + corner, back.y + sheet - corner), corner, turn * 0.5f, turn);
                    draw->PathArcTo(ImVec2(back.x + corner, back.y + corner), corner, turn, turn * 1.5f);
                    draw->PathArcTo(ImVec2(back.x + sheet - corner, back.y + corner), corner, turn * 1.5f, turn * 2.0f);
                    draw->PathStroke(glyph, 0, 1.6f);
                    break;
                }
                case Icon::Check:
                    DrawCheck(draw, center, extent * 0.42f, glyph, 2.0f);
                    break;
                case Icon::Close:
                default: {
                    const float arm = extent * 0.15f;
                    draw->AddLine(ImVec2(center.x - arm, center.y - arm), ImVec2(center.x + arm, center.y + arm), glyph, 1.7f);
                    draw->AddLine(ImVec2(center.x - arm, center.y + arm), ImVec2(center.x + arm, center.y - arm), glyph, 1.7f);
                    break;
                }
            }
        }

    } // namespace

    void DrawIcon(ImDrawList* draw, const Icon icon, const ImVec2& center, const float size, const ImU32 color) {
        const ImVec2 half(size * 0.5f, size * 0.5f);
        DrawIconGlyph(draw, icon, center - half, center + half, color);
    }

    bool IconButton(const char* strId, const Icon icon, const char* tooltip, const ButtonKind kind) {
        if (!strId) return false;

        ImGui::PushID(strId);
        const float size = ImGui::GetFrameHeight();
        const ImVec2 position = ImGui::GetCursorScreenPos();
        const ImGuiID id = ImGui::GetID("##icon");
        const bool pressed = ImGui::InvisibleButton("##icon", ImVec2(size, size));
        const bool hovered = ImGui::IsItemHovered();
        const bool held = ImGui::IsItemActive();
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        ImVec2 minimum = position;
        ImVec2 maximum(position.x + size, position.y + size);
        PressBounds(id, held, minimum, maximum);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        // Icon buttons stay quiet until hovered, so a row of them reads calm.
        if (hovered || held) draw->AddRectFilled(minimum, maximum, Col(held ? Palette::Raised : Palette::FillHover), Metrics::ControlRounding);
        const ImU32 glyph = kind == ButtonKind::Danger ? Col(Palette::Danger) : (kind == ButtonKind::Primary ? AccentBrightColor() : Col(hovered || held ? Palette::Text : Palette::IconIdle));
        DrawIconGlyph(draw, icon, minimum, maximum, glyph);
        ImGui::RenderNavCursor(ImRect(position, ImVec2(position.x + size, position.y + size)), id);
        if (tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) Tooltip(tooltip);
        ImGui::PopID();
        return pressed;
    }

    namespace {
        struct Hold {
            ImVec2 minimum;
            ImVec2 maximum;
            float progress = 0.0f;
            bool pointedAt = false;
            bool done = false;
        };

        // A hold button without its icon or label. `idle` is its fill while nothing is on it.
        Hold HoldGround(const char* strId, const ImVec2& size, const float seconds, const char* tooltip, const ImU32 idle) {
            ImGui::PushID(strId);
            const ImVec2 position = ImGui::GetCursorScreenPos();
            const ImGuiID id = ImGui::GetID("##hold");
            ImGui::InvisibleButton("##hold", size);
            const bool hovered = ImGui::IsItemHovered();
            const bool held = ImGui::IsItemActive();
            if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

            // How far the hold has come, and whether this hold already fired, so it fires once until let go.
            ImGuiStorage* storage = ImGui::GetStateStorage();
            const ImGuiID progressKey = ImGui::GetID("##progress");
            const ImGuiID firedKey = ImGui::GetID("##fired");
            float progress = storage->GetFloat(progressKey, 0.0f);
            bool fired = storage->GetBool(firedKey, false);
            if (!held) fired = false;
            // Let go early, it empties four times as fast as it filled.
            const float step = OverlayMenuTheme::FrameDelta() / (std::max)(0.05f, seconds);
            progress = held && !fired ? (std::min)(1.0f, progress + step) : (std::max)(0.0f, progress - step * 4.0f);
            const bool done = held && !fired && progress >= 1.0f;
            if (done) {
                fired = true;
                progress = 0.0f;
                UiFeedback::Play(UiFeedback::Sound::Click);
            }
            storage->SetFloat(progressKey, progress);
            storage->SetBool(firedKey, fired);

            Hold hold{position, position + size, progress, hovered || held, done};
            PressBounds(id, held, hold.minimum, hold.maximum);
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const bool resting = !hold.pointedAt && progress <= 0.0f;
            draw->AddRectFilled(hold.minimum, hold.maximum, resting ? idle : Col(Lerp(Palette::FillHover, Palette::Danger, 0.18f)), Metrics::ControlRounding);
            // The danger colour rises from the foot of the button as it is held.
            if (progress > 0.0f) {
                const float top = hold.maximum.y - (hold.maximum.y - hold.minimum.y) * progress;
                draw->PushClipRect(ImVec2(hold.minimum.x, top), hold.maximum, true);
                draw->AddRectFilled(hold.minimum, hold.maximum, Col(Palette::Danger), Metrics::ControlRounding);
                draw->PopClipRect();
            }
            ImGui::RenderNavCursor(ImRect(position, position + size), id);
            if (tooltip && hovered) Tooltip(tooltip);
            ImGui::PopID();
            return hold;
        }
    } // namespace

    bool HoldButton(const char* strId, const Icon icon, const float seconds, const char* tooltip) {
        if (!strId) return false;
        const float size = ImGui::GetFrameHeight();
        const Hold hold = HoldGround(strId, ImVec2(size, size), seconds, tooltip, 0);
        const ImU32 glyph = hold.progress > 0.5f ? Palette::Text : hold.pointedAt ? Palette::Danger : Palette::IconIdle;
        DrawIconGlyph(ImGui::GetWindowDrawList(), icon, hold.minimum, hold.maximum, Col(glyph));
        return hold.done;
    }

    bool HoldButton(const char* label, const float seconds, const char* tooltip) {
        if (!label) return false;
        const Hold hold = HoldGround(label, ImVec2(ButtonWidth(label), ImGui::GetFrameHeight()), seconds, tooltip, Col(Palette::Fill));
        const ImVec2 textSize(TextWidth(ImGui::GetFont(), FontSize(), label), FontSize());
        ImGui::GetWindowDrawList()->AddText(Floor((hold.minimum + hold.maximum - textSize) * 0.5f), Col(Palette::Text), label);
        return hold.done;
    }

    bool HotkeyButton(const char* strId, int& value, const float width, const HotkeyKind kind) {
        if (!strId) return false;

        BeginHotkeyFrame();
        ImGui::PushID(strId);
        const bool listening = g_activeHotkeyBinding == &value;
        const std::string text = listening ? "Press a key..." : InputBinding::Name(value);
        // Alt-tabbing away ends the recording, or it would take a key typed elsewhere.
        if (listening && ImGui::GetIO().AppFocusLost) g_activeHotkeyBinding = nullptr;

        const ImVec2 size((std::max)(1.0f, width), ImGui::GetFrameHeight());
        const ImVec2 position = ImGui::GetCursorScreenPos();
        const ImGuiID id = ImGui::GetID("##keycap");
        const bool pressed = ImGui::InvisibleButton("##keycap", size);
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (pressed) {
            g_activeHotkeyBinding = &value;
            g_waitingForHotkeyRelease = true;
            g_loneModifier = 0;
        }

        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImU32 faceColor = listening ? Lerp(Palette::Fill, AccentRaw(), 0.25f) : (hovered ? Palette::FillHover : Palette::Fill);
        const ImRect face = DrawKeycap(draw, position, ImVec2(position.x + size.x, position.y + size.y), faceColor, active ? 2.0f : 0.0f);
        if (listening) DrawListeningRing(draw, face, Metrics::ControlRounding);

        // A long combination is written smaller to fit.
        const float margin = (std::min)(8.0f, size.x * 0.1f);
        ImFont* font = OverlayMenuTheme::StrongFont();
        const float fit = (face.GetWidth() - margin * 2.0f) / (std::max)(1.0f, TextWidth(font, FontSize(), text.c_str()));
        const float textSize = fit < 1.0f ? std::floor(FontSize() * (std::max)(fit, 0.75f)) : FontSize();
        const float textWidth = TextWidth(font, textSize, text.c_str());
        const bool shared = SharesKey(value);
        const ImU32 textColor = listening ? AccentBrightColor() : Col(value == InputBinding::Unbound ? Palette::TextMuted : shared ? Palette::Warning : Palette::Text);
        if (shared && hovered) Tooltip("Another action uses this key too");
        draw->PushClipRect(face.Min, face.Max, true);
        draw->AddText(font, textSize, Floor(ImVec2((std::max)(face.Min.x + margin, (face.Min.x + face.Max.x - textWidth) * 0.5f), (face.Min.y + face.Max.y - textSize) * 0.5f)), textColor, text.c_str());
        draw->PopClipRect();
        ImGui::RenderNavCursor(ImRect(position, ImVec2(position.x + size.x, position.y + size.y)), id);

        bool changed = false;
        if (g_activeHotkeyBinding == &value) {
            g_hotkeyListeningThisFrame = true;
            if (g_waitingForHotkeyRelease) {
                g_waitingForHotkeyRelease = IsAnyBindingInputDown();
            } else {
                const ImVec2 mouse = ImGui::GetIO().MousePos;
                const bool click = InputBinding::IsKeyDown(VK_LBUTTON);
                int code = 0;
                if (click && g_captureButtons.remove.Contains(mouse)) {
                    code = VK_LBUTTON;
                    value = InputBinding::Unbound;
                    changed = true;
                } else if (click && g_captureButtons.cancel.Contains(mouse)) {
                    code = VK_LBUTTON;
                } else {
                    // Escape cancels; every other input becomes the key.
                    code = PressedBinding(kind);
                    if (code != 0 && code != VK_ESCAPE) {
                        value = code;
                        changed = true;
                    }
                }
                if (code != 0) {
                    // Held until released, so the input does not also reach
                    // the game or the menu.
                    g_recentlyBoundCode = InputBinding::KeyOf(code);
                    g_activeHotkeyBinding = nullptr;
                    if (changed) UiFeedback::Play(UiFeedback::Sound::Confirm);
                }
            }
        }
        if (g_activeHotkeyBinding == &value) DrawCaptureSheet(g_hotkeyAction, value, kind);

        ImGui::PopID();
        return changed;
    }

    bool IsHotkeyRebinding() {
        if (!ImGui::GetCurrentContext()) return false;
        BeginHotkeyFrame();

        bool waitingForBoundRelease = false;
        if (g_recentlyBoundCode != 0) {
            if (InputBinding::IsKeyDown(g_recentlyBoundCode)) {
                waitingForBoundRelease = true;
            } else {
                g_recentlyBoundCode = 0;
            }
        }
        return g_hotkeyListeningThisFrame || waitingForBoundRelease;
    }

    bool TextField(const char* strId, const char* hint, char* buffer, const std::size_t size, const ImGuiInputTextFlags flags, const float width) {
        if (!strId || !buffer || size == 0) return false;
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::ColorConvertU32ToFloat4(Palette::Fill));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImGui::ColorConvertU32ToFloat4(Palette::FillHover));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImGui::ColorConvertU32ToFloat4(Palette::Fill));
        ImGui::PushStyleColor(ImGuiCol_TextDisabled, ImGui::ColorConvertU32ToFloat4(Palette::TextFaint));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::SetNextItemWidth(width);
        const bool changed = hint ? ImGui::InputTextWithHint(strId, hint, buffer, size, flags) : ImGui::InputText(strId, buffer, size, flags);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(4);
        // A focus ring outside the field, with a gap, marks where typing goes.
        if (ImGui::IsItemActive()) {
            const ImVec2 minimum = ImGui::GetItemRectMin();
            const ImVec2 maximum = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddRect(ImVec2(minimum.x - 2.0f, minimum.y - 2.0f), ImVec2(maximum.x + 2.0f, maximum.y + 2.0f), ImGui::GetColorU32(ImGuiCol_SliderGrab, 0.85f), ImGui::GetStyle().FrameRounding + 2.0f, 0, 2.0f);
        }
        return changed;
    }

    bool SearchField(const char* strId, const char* hint, char* buffer, const std::size_t size, float width) {
        if (!strId || !buffer || size == 0) return false;

        ImGui::PushID(strId);
        const ImGuiStyle& style = ImGui::GetStyle();
        const float fontSize = FontSize();
        const float spacing = style.ItemSpacing.x * 0.5f;
        if (width < 0.0f) {
            width = ImGui::GetContentRegionAvail().x;
        } else if (width == 0.0f) {
            width = ImGui::CalcItemWidth();
        }
        const bool hasQuery = buffer[0] != '\0';
        const float clearWidth = hasQuery ? ImGui::GetFrameHeight() + spacing : 0.0f;

        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(fontSize * 1.85f, style.FramePadding.y));
        bool changed = TextField("##field", hint, buffer, size, 0, (std::max)(fontSize * 4.0f, width - clearWidth));
        ImGui::PopStyleVar();
        const bool active = ImGui::IsItemActive();
        const ImVec2 fieldMinimum = ImGui::GetItemRectMin();
        const ImVec2 fieldMaximum = ImGui::GetItemRectMax();

        const ImU32 glyph = active ? AccentBrightColor() : Col(Palette::TextMuted);
        const ImVec2 center(fieldMinimum.x + fontSize * 0.95f, (fieldMinimum.y + fieldMaximum.y) * 0.5f);
        const float radius = fontSize * 0.3f;
        const ImVec2 lens(center.x - fontSize * 0.07f, center.y - fontSize * 0.07f);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddCircle(lens, radius, glyph, 16, 1.6f);
        draw->AddLine(ImVec2(lens.x + radius * 0.72f, lens.y + radius * 0.72f), ImVec2(center.x + fontSize * 0.36f, center.y + fontSize * 0.36f), glyph, 1.8f);

        if (hasQuery) {
            ImGui::SameLine(0.0f, spacing);
            if (IconButton("##clear", Icon::Close, "Clear search")) {
                buffer[0] = '\0';
                changed = true;
            }
        }
        ImGui::PopID();
        return changed;
    }

    float SegmentedWidth(const Segment* segments, const int count) {
        const float fontSize = FontSize();
        const float padding = std::round(fontSize * 0.95f);
        float widest = 0.0f;
        for (int index = 0; index < count; ++index) {
            widest = (std::max)(widest, SegmentContentWidth(segments[index], fontSize, SmallSize(), fontSize * 0.4f) + padding * 2.0f);
        }
        return std::round(widest * static_cast<float>(count)) + 4.0f;
    }

    bool Segmented(const char* strId, const Segment* segments, const int count, int* selected, float width, float height) {
        if (!strId || !segments || count <= 0 || !selected) return false;

        ImGui::PushID(strId);
        const float fontSize = FontSize();
        const float badgeSize = SmallSize();
        const float gap = fontSize * 0.4f;
        if (height <= 0.0f) height = ImGui::GetFrameHeight();
        if (width < 0.0f) {
            width = ImGui::GetContentRegionAvail().x;
        } else if (width == 0.0f) {
            width = SegmentedWidth(segments, count);
        }
        width = (std::max)(width, static_cast<float>(count) + 4.0f);
        constexpr float inset = 2.0f;
        const float segmentWidth = (width - inset * 2.0f) / static_cast<float>(count);
        constexpr float rounding = Metrics::ControlRounding + 1.0f;

        const ImVec2 minimum = Floor(ImGui::GetCursorScreenPos());
        const ImVec2 maximum(minimum.x + width, minimum.y + height);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(minimum, maximum, Col(Palette::Fill), rounding);

        // The chosen segment is a raised neutral thumb that slides between
        // positions; a row of accent fills would compete with the page's
        // real calls to action.
        const bool valid = *selected >= 0 && *selected < count;
        const float slide = OverlayMenuTheme::SlideAnimation(ImGui::GetID("##slide"), valid ? static_cast<float>(*selected) : 0.0f, 20.0f);
        // Thin dividers sit between neighbouring segments the thumb is not on.
        for (int index = 1; index < count; ++index) {
            const float distance = (std::min)(std::fabs(slide - static_cast<float>(index)), std::fabs(slide - static_cast<float>(index - 1)));
            const float visibility = valid ? Clamp01(distance * 2.0f - 0.2f) : 1.0f;
            if (visibility <= 0.0f) continue;
            const float x = std::floor(minimum.x + inset + segmentWidth * static_cast<float>(index)) + 0.5f;
            draw->AddLine(ImVec2(x, minimum.y + height * 0.28f), ImVec2(x, maximum.y - height * 0.28f), ImGui::GetColorU32(Palette::BorderStrong, visibility * 0.7f), 1.0f);
        }
        if (valid) {
            const ImVec2 thumbMinimum(minimum.x + inset + slide * segmentWidth, minimum.y + inset);
            const ImVec2 thumbMaximum(thumbMinimum.x + segmentWidth, maximum.y - inset);
            draw->AddRectFilled(ImVec2(thumbMinimum.x, thumbMinimum.y + 1.0f), ImVec2(thumbMaximum.x, thumbMaximum.y + 1.0f), Col(IM_COL32(0, 0, 0, 60)), rounding - inset);
            draw->AddRectFilled(thumbMinimum, thumbMaximum, Col(Palette::Raised), rounding - inset);
        }

        bool changed = false;
        for (int index = 0; index < count; ++index) {
            const Segment& segment = segments[index];
            const bool isSelected = index == *selected;
            const ImVec2 segmentMinimum(minimum.x + inset + segmentWidth * static_cast<float>(index), minimum.y);
            const ImVec2 segmentMaximum(segmentMinimum.x + segmentWidth, maximum.y);
            ImGui::SetCursorScreenPos(segmentMinimum);
            ImGui::PushID(index);
            const ImGuiID segmentId = ImGui::GetID("##segment");
            const bool pressed = ImGui::InvisibleButton("##segment", ImVec2(segmentWidth, height));
            const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
            if (hovered && segment.enabled && !isSelected) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (segment.tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) Tooltip(segment.tooltip);
            if (pressed && segment.enabled && !isSelected) {
                *selected = index;
                changed = true;
                UiFeedback::Play(UiFeedback::Sound::Click);
            }

            const float covered = valid ? Clamp01(1.0f - std::fabs(slide - static_cast<float>(index))) : 0.0f;
            ImU32 labelColor = Lerp(hovered && segment.enabled ? Palette::Text : Palette::TextMuted, Palette::Text, covered);
            if (!segment.enabled) labelColor = ScaleAlpha(Palette::TextMuted, 0.5f);
            ImFont* font = covered > 0.5f ? OverlayMenuTheme::StrongFont() : ImGui::GetFont();
            const float content = SegmentContentWidth(segment, fontSize, badgeSize, gap);
            const float textX = std::floor((std::max)(segmentMinimum.x + 4.0f, segmentMinimum.x + (segmentWidth - content) * 0.5f));
            const float centerY = segmentMinimum.y + height * 0.5f;
            draw->PushClipRect(ImVec2(segmentMinimum.x + 2.0f, segmentMinimum.y), ImVec2(segmentMaximum.x - 2.0f, segmentMaximum.y), true);
            if (segment.label) draw->AddText(font, fontSize, ImVec2(textX, std::floor(centerY - fontSize * 0.5f)), Col(labelColor), segment.label);
            if (segment.badge) {
                const float badgeX = textX + (segment.label ? TextWidth(OverlayMenuTheme::StrongFont(), fontSize, segment.label) + gap : 0.0f);
                draw->AddText(ImGui::GetFont(), badgeSize, ImVec2(badgeX, std::floor(centerY - badgeSize * 0.5f)), ImGui::GetColorU32(labelColor, 0.7f), segment.badge);
            }
            draw->PopClipRect();
            ImGui::RenderNavCursor(ImRect(segmentMinimum, segmentMaximum), segmentId);
            ImGui::PopID();
        }
        // In a search result an arrow moves to the next choice that can be taken.
        const int key = ResultKey(MenuSearch::ControlChoices);
        if (key == MenuSearch::KeyBack || key == MenuSearch::KeyForward) {
            const int step = key == MenuSearch::KeyForward ? 1 : -1;
            int next = *selected + step;
            while (next >= 0 && next < count && !segments[next].enabled)
                next += step;
            if (next >= 0 && next < count) {
                *selected = next;
                changed = true;
                UiFeedback::Play(UiFeedback::Sound::Click);
            }
        }
        ImGui::SetCursorScreenPos(minimum);
        ImGui::Dummy(ImVec2(width, height));
        ImGui::PopID();
        return changed;
    }

    bool Segmented(const char* strId, const char* const* labels, const int count, int* selected, const float width, const float height) {
        if (!labels) return false;
        Segment segments[kMaxSegments];
        return Segmented(strId, segments, ToSegments(labels, count, segments), selected, width, height);
    }

    bool ChoiceTile(const char* strId, const char* label, const bool selected, const ImVec2& size, const TileIconFn icon, const int iconValue) {
        return Tile(strId, label, selected, size, icon, iconValue, false);
    }

    bool ActionTile(const char* strId, const char* label, const bool selected, const ImVec2& size) {
        return Tile(strId, label, selected, size, nullptr, 0, true);
    }

    namespace {
        // Returns whether the card was clicked, selected or not.
        bool Card(const char* strId, const char* title, const char* detail, const char* description, const bool selected, const ImVec2& size, const TileIconFn icon, const int iconValue, const bool soundWhenSelected) {
            if (!strId || !title) return false;

            const float padding = std::round(FontSize() * 0.8f);
            const float iconSize = std::round(FontSize() * 0.6f);
            const float iconHeight = icon ? std::round(iconSize * 2.0f) : 0.0f;
            const float iconGap = icon ? std::round(FontSize() * 0.5f) : 0.0f;
            const float detailGap = detail ? std::round(FontSize() * 0.15f) : 0.0f;
            const float contentHeight = iconHeight + iconGap + FontSize() + (detail ? detailGap + SmallSize() : 0.0f);
            const ImVec2 cardSize(size.x, size.y > 0.0f ? size.y : contentHeight + padding * 2.0f);

            ImGui::PushID(strId);
            const ImVec2 position = ImGui::GetCursorScreenPos();
            const ImGuiID id = ImGui::GetID("##card");
            const bool clicked = ImGui::InvisibleButton("##card", cardSize);
            const bool hovered = ImGui::IsItemHovered();
            if (ImGui::IsItemActivated() && (soundWhenSelected || !selected)) UiFeedback::Play(UiFeedback::Sound::Click);
            if (hovered) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                Tooltip(description);
            }

            ImVec2 minimum = position;
            ImVec2 maximum(position.x + cardSize.x, position.y + cardSize.y);
            PressBounds(id, ImGui::IsItemActive(), minimum, maximum);
            ImDrawList* draw = ImGui::GetWindowDrawList();
            constexpr float rounding = Metrics::ControlRounding + 1.0f;
            const ImU32 background = selected ? Lerp(Palette::Fill, AccentRaw(), 0.22f) : (hovered ? Palette::FillHover : Palette::Fill);
            draw->AddRectFilled(minimum, maximum, Col(background), rounding);
            if (selected) draw->AddRect(ImVec2(minimum.x + 1.0f, minimum.y + 1.0f), ImVec2(maximum.x - 1.0f, maximum.y - 1.0f), AccentColor(), rounding - 1.0f, 0, 2.0f);

            const float centerX = (minimum.x + maximum.x) * 0.5f;
            float y = std::round((minimum.y + maximum.y - contentHeight) * 0.5f);
            draw->PushClipRect(minimum, maximum, true);
            if (icon) {
                icon(draw, ImVec2(centerX, y + iconHeight * 0.5f), iconSize, selected ? AccentBrightColor() : Col(hovered ? Palette::Text : Palette::IconIdle), iconValue);
                y += iconHeight + iconGap;
            }
            ImFont* titleFont = OverlayMenuTheme::StrongFont();
            draw->AddText(titleFont, FontSize(), Floor(ImVec2(centerX - TextWidth(titleFont, FontSize(), title) * 0.5f, y)), selected ? AccentBrightColor() : Col(Palette::Text), title);
            if (detail) {
                y += FontSize() + detailGap;
                draw->AddText(ImGui::GetFont(), SmallSize(), Floor(ImVec2(centerX - TextWidth(ImGui::GetFont(), SmallSize(), detail) * 0.5f, y)), Col(Palette::TextMuted), detail);
            }
            draw->PopClipRect();
            ImGui::RenderNavCursor(ImRect(position, ImVec2(position.x + cardSize.x, position.y + cardSize.y)), id);
            ImGui::PopID();
            return clicked;
        }
    } // namespace

    bool ChoiceCard(const char* strId, const char* title, const char* detail, const char* description, const bool selected, const ImVec2& size, const TileIconFn icon, const int iconValue) {
        return Card(strId, title, detail, description, selected, size, icon, iconValue, false) && !selected;
    }

    bool ToggleCard(const char* strId, const char* title, const char* detail, bool* value, const ImVec2& size, const TileIconFn icon, const int iconValue) {
        if (!value || !Card(strId, title, detail, nullptr, *value, size, icon, iconValue, true)) return false;
        *value = !*value;
        return true;
    }

    // ---- Rows ----------------------------------------------------------

    bool SwitchRow(const char* label, bool* value, const char* help) {
        if (!label || !value) return false;
        ImGui::PushID(label);
        const ImVec2 control = LayoutRow(LabelWithInfo(label, help), 0.0f, SwitchWidth(), ImGui::GetFrameHeight(), false);
        // The whole row toggles the switch.
        const ImGuiID id = ImGui::GetID("##row");
        bool hovered = false;
        bool held = false;
        const bool keyed = SwitchKeyed(*value);
        const bool pressed = RowBehavior(id, &hovered, &held) || keyed;
        if (ImGui::IsItemActivated() || keyed) PlaySwitchSound(value);
        if (pressed) *value = !*value;
        DrawSwitch(id, *value, control, hovered, held);
        ImGui::RenderNavCursor(ImRect(g_row.origin, ImVec2(g_row.origin.x + g_row.width, g_row.origin.y + g_row.height)), id);
        SubmitRowInfo();
        ImGui::PopID();
        return pressed;
    }

    bool ButtonRow(const char* label, const char* buttonLabel, const char* help, const bool enabled) {
        if (!label || !buttonLabel) return false;
        ImGui::PushID(label);
        LayoutRow(LabelWithInfo(label, help), 0.0f, ButtonWidth(buttonLabel), ImGui::GetFrameHeight(), false);
        if (!enabled) ImGui::BeginDisabled();
        const bool pressed = Button(buttonLabel);
        if (!enabled) ImGui::EndDisabled();
        FinishRow();
        ImGui::PopID();
        return pressed;
    }

    namespace {
        // `writeText(value, buffer, size)` writes the text shown for a value.
        template<typename WriteText>
        bool DrawSliderRow(const char* strId, const char* label, float* value, const float minimum, const float maximum, const WriteText& writeText, const char* help) {
            ImGui::PushID(strId);
            char valueText[64];
            char edgeText[64];
            writeText(*value, valueText, sizeof(valueText));
            float valueWidth = ImGui::CalcTextSize(valueText).x;
            writeText(minimum, edgeText, sizeof(edgeText));
            valueWidth = (std::max)(valueWidth, ImGui::CalcTextSize(edgeText).x);
            writeText(maximum, edgeText, sizeof(edgeText));
            // Values get one width unless they need more, so the tracks of a
            // list end together.
            valueWidth = std::ceil((std::max)({valueWidth, ImGui::CalcTextSize(edgeText).x, std::round(FontSize() * 3.8f)}));

            const float valueGap = std::round(FontSize() * 0.8f);
            const float column = ControlColumn(FontSize() * 8.0f + valueGap + valueWidth);
            const bool stacked = column <= 0.0f;
            const float sliderWidth = (stacked ? ImGui::GetContentRegionAvail().x : column) - valueGap - valueWidth;
            const float knobRadius = std::round(FontSize() * 0.6f);
            const float sliderHeight = (std::max)(knobRadius * 2.0f + 4.0f, FontSize());
            const ImVec2 position = LayoutRow(LabelWithInfo(label, help), 0.0f, sliderWidth + valueGap + valueWidth, sliderHeight, stacked);

            ImGui::SetNextItemWidth(sliderWidth);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, (sliderHeight - FontSize()) * 0.5f));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, knobRadius * 2.0f);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_SliderGrab, IM_COL32(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_SliderGrabActive, IM_COL32(0, 0, 0, 0));
            const float previous = *value;
            ImGui::SliderFloat("##slider", value, minimum, maximum, "", ImGuiSliderFlags_NoInput);
            const bool hovered = ImGui::IsItemHovered();
            const bool active = ImGui::IsItemActive();
            ImGui::PopStyleColor(5);
            ImGui::PopStyleVar(3);

            // ImGui keeps 2 px between the frame and the grab's travel.
            const float startX = position.x + 2.0f + knobRadius;
            const float endX = position.x + sliderWidth - 2.0f - knobRadius;
            if (active && GImGui->ActiveIdSource == ImGuiInputSource_Mouse) FollowSliderDrag(ImGui::GetItemID(), value, minimum, maximum, endX - startX);
            // In a search result an arrow moves the value a fiftieth of its range.
            const int key = ResultKey(MenuSearch::ControlSlider);
            if (key == MenuSearch::KeyBack || key == MenuSearch::KeyForward) *value = std::clamp(*value + (maximum - minimum) * (key == MenuSearch::KeyForward ? 0.02f : -0.02f), minimum, maximum);
            const bool changed = *value != previous;
            if (ImGui::IsItemActivated() || changed) UiFeedback::Play(UiFeedback::Sound::Slider);
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

            const float centerY = std::floor(position.y + sliderHeight * 0.5f);
            const float amount = Clamp01(maximum > minimum ? (*value - minimum) / (maximum - minimum) : 0.0f);
            const float knobX = std::round(startX + (endX - startX) * amount);
            ImDrawList* draw = ImGui::GetWindowDrawList();
            constexpr float rail = 4.0f;
            draw->AddRectFilled(ImVec2(position.x + 2.0f, centerY - rail * 0.5f), ImVec2(position.x + sliderWidth - 2.0f, centerY + rail * 0.5f), Col(Palette::TrackOff), rail * 0.5f);
            draw->AddRectFilled(ImVec2(position.x + 2.0f, centerY - rail * 0.5f), ImVec2(knobX, centerY + rail * 0.5f), AccentColor(), rail * 0.5f);
            // The knob keeps its size; holding it deepens its shadow, as if it
            // were lifted under the pointer.
            draw->AddCircleFilled(ImVec2(knobX, centerY + 1.0f), knobRadius + (active ? 1.5f : 0.5f), Col(active ? IM_COL32(0, 0, 0, 110) : Palette::KnobShadow), 28);
            draw->AddCircleFilled(ImVec2(knobX, centerY), knobRadius, Col(hovered || active ? IM_COL32(255, 255, 255, 255) : Palette::Knob), 28);

            writeText(*value, valueText, sizeof(valueText));
            const float textWidth = ImGui::CalcTextSize(valueText).x;
            draw->AddText(ImGui::GetFont(), FontSize(), Floor(ImVec2(position.x + sliderWidth + valueGap + valueWidth - textWidth, centerY - FontSize() * 0.5f)), Col(active ? Palette::Text : Palette::TextMuted), valueText);
            FinishRow();
            ImGui::PopID();
            return changed;
        }
    } // namespace

    bool SliderRow(const char* strId, const char* label, float* value, const float minimum, const float maximum, const char* valueFormat, const char* help) {
        if (!strId || !label || !value || !valueFormat) return false;
        const auto writeText = [valueFormat](const float shown, char* buffer, const std::size_t size) { std::snprintf(buffer, size, valueFormat, shown); };
        return DrawSliderRow(strId, label, value, minimum, maximum, writeText, help);
    }

    bool SliderRow(const char* strId, const char* label, float* value, const float minimum, const float maximum, const SliderTextFn valueText, const char* help) {
        if (!strId || !label || !value || !valueText) return false;
        return DrawSliderRow(strId, label, value, minimum, maximum, valueText, help);
    }

    void PercentText(const float value, char* buffer, const std::size_t size) {
        std::snprintf(buffer, size, "%.0f%%", value * 100.0f);
    }

    bool SegmentedRow(const char* strId, const char* label, const Segment* segments, const int count, int* selected, const char* help) {
        if (!label || !segments || count <= 0) return false;
        ImGui::PushID(strId);
        const float natural = SegmentedWidth(segments, count);
        const float available = ImGui::GetContentRegionAvail().x;
        const float column = ControlColumn(natural);
        const bool stacked = column <= 0.0f;
        float width = column;
        if (stacked) {
            width = (std::max)(natural, g_stackedRows ? available : available * 0.6f);
            if (SectionFrame* section = CurrentSection()) {
                section->stackedWidest = (std::max)(section->stackedWidest, width);
                width = (std::max)(width, section->stackedWidth);
            }
            width = (std::min)(available, width);
        }
        LayoutRow(LabelWithInfo(label, help), 0.0f, width, ImGui::GetFrameHeight(), stacked);
        const bool changed = Segmented(strId, segments, count, selected, width);
        FinishRow();
        ImGui::PopID();
        return changed;
    }

    bool SegmentedRow(const char* strId, const char* label, const char* const* labels, const int count, int* selected, const char* help) {
        if (!labels) return false;
        Segment segments[kMaxSegments];
        return SegmentedRow(strId, label, segments, ToSegments(labels, count, segments), selected, help);
    }

    bool KeybindRow(const char* label, const char* strId, int& value, const char* help, const HotkeyKind kind) {
        if (!label || !strId) return false;
        ImGui::PushID(strId);
        const float column = ControlColumn(kHotkeyButtonWidth);
        const float width = column > 0.0f ? column : g_stackedRows ? ImGui::GetContentRegionAvail().x : kHotkeyButtonWidth;
        const RowText text = LabelWithInfo(label, help);
        const ImVec2 control = LayoutRow(text, 0.0f, width, ImGui::GetFrameHeight(), column <= 0.0f, true);
        const KeySlot slot{label, &value};
        g_hotkeyUse = MapRow(&slot, 1, help, kind);
        DrawLabelBlock(text, g_row.textPosition, g_row.textWidth);
        ImGui::SetCursorScreenPos(control);
        g_hotkeyAction = label;
        const bool changed = HotkeyButton(strId, value, width, kind);
        g_hotkeyAction = nullptr;
        g_hotkeyUse = -1;
        FinishRow();
        ImGui::PopID();
        return changed;
    }

    bool KeybindsRow(const char* label, const char* strId, const KeySlot* slots, const int count, const HotkeyKind kind) {
        if (!label || !strId || !slots || count <= 0) return false;
        ImGui::PushID(strId);
        const float gap = std::round(FontSize() * 0.4f);
        const float capWidth = std::round(FontSize() * 2.7f);
        const float width = (capWidth + gap) * static_cast<float>(count) - gap;
        const RowText text = LabelWithInfo(label, nullptr);
        const ImVec2 control = LayoutRow(text, 0.0f, width, ImGui::GetFrameHeight(), width > ImGui::GetContentRegionAvail().x * 0.7f, true);
        const int firstUse = MapRow(slots, count, nullptr, kind);
        DrawLabelBlock(text, g_row.textPosition, g_row.textWidth);
        bool changed = false;
        for (int index = 0; index < count; ++index) {
            const auto& [action, value] = slots[index];
            ImGui::PushID(index);
            ImGui::SetCursorScreenPos(ImVec2(control.x + (capWidth + gap) * static_cast<float>(index), control.y));
            g_hotkeyAction = action;
            g_hotkeyUse = firstUse < 0 ? -1 : firstUse + index;
            changed = HotkeyButton("key", *value, capWidth, kind) || changed;
            if (ImGui::IsItemHovered()) Tooltip((std::string(action) + ": " + InputBinding::Name(*value)).c_str());
            ImGui::PopID();
        }
        g_hotkeyAction = nullptr;
        g_hotkeyUse = -1;
        FinishRow();
        ImGui::PopID();
        return changed;
    }

    bool ColorRow(const char* strId, const char* label, float* color, const bool alpha, const char* help) {
        if (!strId || !label || !color) return false;

        ImGui::PushID(strId);
        const float height = ImGui::GetFrameHeight();
        const ImVec2 size(std::round(height * 1.6f), height);
        const ImVec2 position = LayoutRow(LabelWithInfo(label, help), 0.0f, size.x, size.y, false);
        const ImGuiID id = ImGui::GetID("##swatch");
        const bool pressed = ImGui::InvisibleButton("##swatch", size);
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        // A colour well: the colour inset in a rounded frame of control fill.
        ImVec2 minimum = position;
        ImVec2 maximum(position.x + size.x, position.y + size.y);
        PressBounds(id, active, minimum, maximum);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        constexpr float rounding = Metrics::ControlRounding;
        draw->AddRectFilled(minimum, maximum, Col(hovered || active ? Palette::FillHover : Palette::Fill), rounding);
        const ImU32 value = ImGui::ColorConvertFloat4ToU32(ImVec4(color[0], color[1], color[2], alpha ? color[3] : 1.0f));
        const ImVec2 swatchMinimum(minimum.x + 3.0f, minimum.y + 3.0f);
        const ImVec2 swatchMaximum(maximum.x - 3.0f, maximum.y - 3.0f);
        // The checkerboard shows the colour's own transparency only; a menu
        // fading in or out must not bring it up behind an opaque colour.
        if ((value & IM_COL32_A_MASK) == IM_COL32_A_MASK) {
            draw->AddRectFilled(swatchMinimum, swatchMaximum, Col(value), rounding - 2.0f);
        } else {
            ImGui::RenderColorRectWithAlphaCheckerboard(draw, swatchMinimum, swatchMaximum, value, (swatchMaximum.y - swatchMinimum.y) * 0.5f, ImVec2(0.0f, 0.0f), rounding - 2.0f);
        }
        ImGui::RenderNavCursor(ImRect(position, ImVec2(position.x + size.x, position.y + size.y)), id);
        if (pressed) ImGui::OpenPopup("##picker");

        bool changed = false;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 12.0f));
        if (ImGui::BeginPopup("##picker")) {
            ImGuiColorEditFlags flags = ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_PickerHueBar;
            if (alpha) flags |= ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf;
            ImGui::SetNextItemWidth(FontSize() * 13.0f);
            changed = alpha ? ImGui::ColorPicker4("##picker", color, flags) : ImGui::ColorPicker3("##picker", color, flags);
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
        FinishRow();
        ImGui::PopID();
        return changed;
    }

    void ValueRow(const char* label, const char* value, const char* help, const ImU32 valueColor) {
        if (!label) return;
        const char* text = value ? value : "";
        const float available = ImGui::GetContentRegionAvail().x;
        const float valueWidth = std::ceil((std::min)(ImGui::CalcTextSize(text).x, available * 0.55f));
        const ImVec2 position = LayoutRow(LabelWithInfo(label, help), 0.0f, valueWidth, FontSize(), false);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect(position, ImVec2(position.x + valueWidth, position.y + FontSize() + 2.0f), true);
        draw->AddText(ImGui::GetFont(), FontSize(), position, Col(valueColor ? valueColor : Palette::TextMuted), text);
        draw->PopClipRect();
        FinishRow();
    }

    bool ActionRow(const char* label, const char* help, const ButtonKind kind) {
        if (!label) return false;
        ImGui::PushID(label);
        const ImU32 color = kind == ButtonKind::Danger ? Palette::Danger : (kind == ButtonKind::Primary ? ImGui::ColorConvertFloat4ToU32(ImGui::GetStyleColorVec4(ImGuiCol_CheckMark)) : Palette::Text);
        const RowText text{label, nullptr, color, OverlayMenuTheme::StrongFont(), help};
        LayoutRow(text, 0.0f, 0.0f, 0.0f, false, true);
        const ImGuiID id = ImGui::GetID("##action");
        bool hovered = false;
        bool held = false;
        const bool pressed = RowBehavior(id, &hovered, &held);
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        RowHighlight(hovered, held);
        DrawLabelBlock(text, g_row.textPosition, g_row.textWidth);
        ImGui::RenderNavCursor(ImRect(g_row.origin, ImVec2(g_row.origin.x + g_row.width, g_row.origin.y + g_row.height)), id);
        SubmitRowInfo();
        ImGui::PopID();
        return pressed;
    }

    void BeginRow(const char* label, const char* help, const float controlWidth, float controlHeight, const ImU32 dot, const char* detail) {
        if (controlHeight <= 0.0f) controlHeight = ImGui::GetFrameHeight();
        const float radius = std::round(FontSize() * 0.3f);
        const ImVec2 control = LayoutRow({label, detail, Palette::Text, nullptr, help}, dot ? radius * 2.0f : 0.0f, controlWidth, controlHeight, false);
        if (dot) ImGui::GetWindowDrawList()->AddCircleFilled(g_row.leading, radius, Col(dot), 20);
        ImGui::SetCursorScreenPos(control);
    }

    void EndRow() {
        FinishRow();
    }

    // ---- Shares --------------------------------------------------------

    namespace {
        constexpr float kTau = 2.0f * std::numbers::pi_v<float>;
        constexpr float kTop = -0.25f * kTau;

        float ShareTotal(const RingShare* shares, const int count) {
            float total = 0.0f;
            for (int index = 0; index < count; ++index)
                total += (std::max)(0.0f, shares[index].amount);
            return total;
        }

        constexpr float kShareGap = 3.0f;
        constexpr float kShareRounding = 6.0f;

        struct RingPart {
            float inner = 0.0f;
            float outer = 0.0f;
            float from = 0.0f;
            float to = 0.0f;
            // Its ends are straight edges `inset` beside the radius at `from` and `to`, with rounded corners.
            float inset = 0.0f;
            float rounding = 0.0f;
            // The angle at which `color` gives way to `endColor`.
            float joint = 0.0f;
            ImU32 color = 0;
            ImU32 endColor = 0;
        };

        // A strip of sections across the ring. A stroke's ends would be cut square, and ImGui's concave fill covers
        // some pixels of such a shape several times, which shows as lines in a colour that is not opaque.
        void FillRingPart(ImDrawList* draw, const ImVec2& center, const RingPart& part) {
            constexpr int CornerSteps = 4;
            constexpr float StepLength = 6.0f;
            constexpr float HalfPixel = 0.5f;
            if (((part.color | part.endColor) & IM_COL32_A_MASK) == 0) return;

            const auto toward = [](const ImVec2& from, const float angle, const float distance) { return ImVec2(from.x + std::cos(angle) * distance, from.y + std::sin(angle) * distance); };
            const float outerCorner = part.outer - part.rounding;
            const float innerCorner = part.inner + part.rounding;
            const float outerTurn = std::asin((std::min)(1.0f, (part.inset + part.rounding) / outerCorner));
            const float innerTurn = std::asin((std::min)(1.0f, (part.inset + part.rounding) / innerCorner));
            const float outerFrom = part.from + outerTurn;
            const float outerTo = part.to - outerTurn;
            const float innerFrom = part.from + innerTurn;
            const float innerTo = part.to - innerTurn;
            const auto outerJoint = [&](const float side) { return std::clamp(part.joint + side * HalfPixel / part.outer, outerFrom, outerTo); };
            const auto innerJoint = [&](const float side) { return std::clamp(part.joint + side * HalfPixel / part.inner, innerFrom, innerTo); };
            const auto stepsOver = [&](const float angle) { return 1 + static_cast<int>(angle * part.outer / StepLength); };
            const int stepsBefore = stepsOver(outerJoint(-1.0f) - outerFrom);
            const int stepsAfter = stepsOver(outerTo - outerJoint(1.0f));

            const int sections = 2 * CornerSteps + stepsBefore + 1 + stepsAfter + 1;
            draw->PrimReserve((sections - 1) * 18 + 12, sections * 4);
            const unsigned int first = draw->_VtxCurrentIdx;
            const auto quad = [&](const unsigned int a, const unsigned int b, const unsigned int c, const unsigned int d) {
                for (const unsigned int corner : {a, b, c, a, c, d})
                    draw->PrimWriteIdx(static_cast<ImDrawIdx>(first + corner));
            };
            for (int section = 0; section < sections; ++section) {
                const auto at = static_cast<unsigned int>(section) * 4;
                if (section == 0 || section == sections - 1) quad(at, at + 1, at + 2, at + 3);
                if (section == 0) continue;
                for (unsigned int edge = 0; edge < 3; ++edge)
                    quad(at - 4 + edge, at - 3 + edge, at + 1 + edge, at + edge);
            }

            // An edge's points lie on both sides of it, along the angle it faces: clear outside, in colour inside.
            const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
            const auto section = [&](const ImVec2& outerPoint, const float outerFacing, const ImVec2& innerPoint, const float innerFacing, const ImU32 color) {
                draw->PrimWriteVtx(toward(outerPoint, outerFacing, HalfPixel), uv, color & ~IM_COL32_A_MASK);
                draw->PrimWriteVtx(toward(outerPoint, outerFacing, -HalfPixel), uv, color);
                draw->PrimWriteVtx(toward(innerPoint, innerFacing, -HalfPixel), uv, color);
                draw->PrimWriteVtx(toward(innerPoint, innerFacing, HalfPixel), uv, color & ~IM_COL32_A_MASK);
            };
            // `side` is -1 at the part's start and 1 at its end, `step` counts from the arc to the end's edge.
            const auto corner = [&](const float side, const int step, const ImU32 color) {
                const float done = static_cast<float>(step) / static_cast<float>(CornerSteps);
                const float edgeFacing = (side < 0.0f ? part.from : part.to) + side * 0.25f * kTau;
                const float outerAngle = side < 0.0f ? outerFrom : outerTo;
                const float innerAngle = side < 0.0f ? innerFrom : innerTo;
                const float outerFacing = ImLerp(outerAngle, edgeFacing, done);
                const float innerFacing = ImLerp(innerAngle + side * 0.5f * kTau, edgeFacing, done);
                section(toward(toward(center, outerAngle, outerCorner), outerFacing, part.rounding), outerFacing, toward(toward(center, innerAngle, innerCorner), innerFacing, part.rounding), innerFacing, color);
            };
            const auto arc = [&](const float outerStart, const float outerEnd, const float innerStart, const float innerEnd, const int steps, const ImU32 color) {
                for (int step = 0; step <= steps; ++step) {
                    const float done = static_cast<float>(step) / static_cast<float>(steps);
                    const float outerAngle = ImLerp(outerStart, outerEnd, done);
                    const float innerAngle = ImLerp(innerStart, innerEnd, done);
                    section(toward(center, outerAngle, part.outer), outerAngle, toward(center, innerAngle, part.inner), innerAngle + 0.5f * kTau, color);
                }
            };
            for (int step = CornerSteps; step > 0; --step)
                corner(-1.0f, step, part.color);
            arc(outerFrom, outerJoint(-1.0f), innerFrom, innerJoint(-1.0f), stepsBefore, part.color);
            arc(outerJoint(1.0f), outerTo, innerJoint(1.0f), innerTo, stepsAfter, part.endColor);
            for (int step = 1; step <= CornerSteps; ++step)
                corner(1.0f, step, part.endColor);
        }
    } // namespace

    void DrawRingShares(ImDrawList* draw, const ImVec2& center, const float radius, const float thickness, const RingShare* shares, const int count, const int lit) {
        const float total = ShareTotal(shares, count);
        if (total <= 0.0f) return;
        // An arc all the way round would show a seam where it meets itself.
        if (count == 1 && shares[0].unsure <= 0.0f) {
            draw->AddCircle(center, radius, Col(shares[0].color), 0, thickness);
            return;
        }
        const float inner = radius - thickness * 0.5f;
        const float outer = radius + thickness * 0.5f;
        float from = kTop;
        for (int index = 0; index < count; ++index) {
            const RingShare& share = shares[index];
            if (share.amount <= 0.0f) continue;
            const float to = from + share.amount / total * kTau;
            // The thinnest share still shows, and gives up its gap and corners for that.
            const float end = (std::max)(to, from + 2.0f / inner);
            const float halfWidth = inner * std::sin((std::min)(end - from, 0.5f * kTau) * 0.5f);
            const float inset = (std::min)(kShareGap * 0.5f, halfWidth - 0.75f);
            const float rounding = (std::min)({kShareRounding, thickness * 0.5f, halfWidth - inset});
            const float strength = lit >= 0 && lit != index ? 0.3f : 1.0f;
            const ImU32 color = ImGui::GetColorU32(share.color, strength);
            const ImU32 faint = ImGui::GetColorU32(share.color, strength * 0.4f);

            // Too close to an end for a joint of its own, the share is wholly the one or the other.
            const float joint = to - share.unsure / total * kTau;
            const float corner = (inset + rounding) / inner;
            const bool sure = share.unsure <= 0.0f || joint >= end - corner;
            const bool unsure = !sure && joint <= from + corner;
            FillRingPart(draw, center, {inner, outer, from, end, inset, rounding, joint, unsure ? faint : color, sure ? color : faint});
            from = to;
        }
    }

    int RingShareAt(const ImVec2& point, const ImVec2& center, const float radius, const float thickness, const RingShare* shares, const int count) {
        const float total = ShareTotal(shares, count);
        const ImVec2 offset(point.x - center.x, point.y - center.y);
        if (total <= 0.0f || std::fabs(std::hypot(offset.x, offset.y) - radius) > thickness * 0.5f + 2.0f) return -1;
        float angle = std::atan2(offset.y, offset.x) - kTop;
        if (angle < 0.0f) angle += kTau;
        for (int index = 0; index < count; ++index) {
            angle -= (std::max)(0.0f, shares[index].amount) / total * kTau;
            if (angle <= 0.0f) return index;
        }
        return count - 1;
    }

    // ---- Scrolling -----------------------------------------------------

    void ScrollAffordance(const float bottomInset, const ImU32 background) {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const float scrollMax = window->ScrollMax.y;
        if (scrollMax <= 1.0f) return;

        const float scrollY = window->Scroll.y;
        const ImVec2 position = window->Pos;
        const ImVec2 size = window->Size;
        const ImRect visible = window->OuterRectClipped;

        // The bar can be dragged, and a click beside it jumps there.
        const float trackTop = position.y + 8.0f;
        const float trackBottom = position.y + size.y - (std::max)(8.0f, bottomInset);
        const float trackHeight = (std::max)(1.0f, trackBottom - trackTop);
        const auto [thumbTop, thumbHeight] = ScrollThumbIn(window, trackTop, trackHeight, (std::max)(1.0f, size.y - bottomInset));
        const float travel = trackHeight - thumbHeight;
        const float right = position.x + size.x - 5.0f;

        const ImGuiID id = window->GetID("##scrollIndicator");
        const ImRect hit(ImVec2(right - 12.0f, trackTop), ImVec2(right + 4.0f, trackBottom));
        bool hovered = false;
        bool held = false;
        // Submitted outside the layout, so it never grows the content.
        ImGui::PushClipRect(visible.Min, visible.Max, false);
        if (ImGui::ItemAdd(hit, id, nullptr, ImGuiItemFlags_NoNav)) {
            ImGui::ButtonBehavior(hit, id, &hovered, &held, ImGuiButtonFlags_PressedOnClick);
            if (ImGui::IsItemActivated()) {
                const float mouseY = ImGui::GetIO().MousePos.y;
                g_scrollGrab = mouseY >= thumbTop && mouseY <= thumbTop + thumbHeight ? mouseY - thumbTop : thumbHeight * 0.5f;
            }
            if (held && travel > 0.0f) ImGui::SetScrollY(Clamp01((ImGui::GetIO().MousePos.y - g_scrollGrab - trackTop) / travel) * scrollMax);
        }
        ImGui::PopClipRect();

        // The fades and the bar draw in a child submitted last, so they lie
        // over the lists and cards in this window. It covers the visible
        // area and takes no input, and the content size is restored after
        // it so the page does not grow.
        const ImVec2 contentMax = window->DC.CursorMaxPos;
        const ImVec2 idealMax = window->DC.IdealMaxPos;
        ImGui::SetCursorScreenPos(position);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::BeginChild("##scrollEdges", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings);
        ImGui::PopStyleVar();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->PushClipRect(visible.Min, visible.Max, false);

        // Each fade grows with the distance left to scroll, so it disappears
        // smoothly at the very top and bottom.
        const ImU32 color = background ? background : Palette::ContentBg;
        const float top = (std::min)(scrollY, 24.0f);
        if (top > 0.5f) {
            const ImU32 edge = Col(color);
            draw->AddRectFilledMultiColor(position, ImVec2(position.x + size.x, position.y + top), edge, edge, edge & ~IM_COL32_A_MASK, edge & ~IM_COL32_A_MASK);
        }
        const float remaining = scrollMax - scrollY;
        if (remaining > 0.5f) {
            // Under floating chrome the content fades out above it and is
            // covered beneath it, following the window's rounded corners.
            const ImU32 edge = ImGui::GetColorU32(color, Clamp01(remaining / 32.0f));
            const float bottom = position.y + size.y;
            const float solid = std::round(bottomInset * 0.55f);
            const float fade = bottomInset > 0.0f ? bottomInset - solid + 28.0f : (std::min)(remaining, 32.0f);
            draw->AddRectFilledMultiColor(ImVec2(position.x, bottom - solid - fade), ImVec2(position.x + size.x, bottom - solid), edge & ~IM_COL32_A_MASK, edge & ~IM_COL32_A_MASK, edge, edge);
            // Only a corner that reaches the menu's own rounded corner is rounded; elsewhere a round corner would
            // let the rows show through it.
            const ImGuiWindow* menu = window->RootWindow;
            const float radius = Metrics::WindowRounding;
            const bool atMenuFoot = bottom > menu->Pos.y + menu->Size.y - radius;
            ImDrawFlags corners = ImDrawFlags_RoundCornersNone;
            if (atMenuFoot && position.x < menu->Pos.x + radius) corners |= ImDrawFlags_RoundCornersBottomLeft;
            if (atMenuFoot && position.x + size.x > menu->Pos.x + menu->Size.x - radius) corners |= ImDrawFlags_RoundCornersBottomRight;
            if (solid > 0.0f) draw->AddRectFilled(ImVec2(position.x, bottom - solid), ImVec2(position.x + size.x, bottom), edge, corners != ImDrawFlags_RoundCornersNone ? radius : 0.0f, corners);
        }

        // It widens under the pointer.
        const float barWidth = OverlayMenuTheme::SmoothAnimation(id, hovered || held ? 8.0f : 5.0f, 18.0f);
        const float opacity = ScrollBarOpacity(window, hovered || held);
        if (hovered || held) draw->AddRectFilled(ImVec2(right - barWidth, trackTop), ImVec2(right, trackBottom), ImGui::GetColorU32(IM_COL32_WHITE, 0.06f * opacity), barWidth * 0.5f);
        draw->AddRectFilled(ImVec2(right - barWidth, thumbTop), ImVec2(right, thumbTop + thumbHeight), ImGui::GetColorU32(IM_COL32_WHITE, (held ? 0.55f : (hovered ? 0.42f : 0.28f)) * opacity), barWidth * 0.5f);
        draw->PopClipRect();
        ImGui::EndChild();
        window->DC.CursorMaxPos = contentMax;
        window->DC.IdealMaxPos = idealMax;
    }

    void RowScrollAffordance(const float headerHeight, const int firstVertex) {
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const float scrollMax = window->ScrollMax.y;
        if (scrollMax <= 1.0f) return;

        const float font = ImGui::GetFontSize();
        const float top = window->Pos.y + headerHeight;
        const float bottom = window->Pos.y + window->Size.y;
        // Each fade grows with the distance left to scroll. A row at the top is
        // being read, so little of it fades.
        const float above = (std::min)(window->Scroll.y, font * 2.0f);
        const float below = (std::min)(scrollMax - window->Scroll.y, font * 4.0f);
        ImDrawList* draw = window->DrawList;
        for (int index = firstVertex; index < draw->VtxBuffer.Size; ++index) {
            ImDrawVert& vertex = draw->VtxBuffer[index];
            float strength = 1.0f;
            if (above > 0.0f) strength = (vertex.pos.y - top) / above;
            if (below > 0.0f) strength = (std::min)(strength, (bottom - vertex.pos.y) / below);
            if (strength < 1.0f) vertex.col = ScaleAlpha(vertex.col, Clamp01(strength));
        }

        const float opacity = ScrollBarOpacity(window, false);
        const float inset = std::round(font * 0.2f);
        const float trackHeight = (std::max)(1.0f, bottom - top - inset * 2.0f);
        const auto [thumbTop, thumbHeight] = ScrollThumbIn(window, top + inset, trackHeight, bottom - top);
        const float right = window->Pos.x + window->Size.x - inset;
        draw->PushClipRect(window->Pos, ImVec2(window->Pos.x + window->Size.x, bottom), false);
        draw->AddRectFilled(ImVec2(right - inset, thumbTop), ImVec2(right, thumbTop + thumbHeight), ImGui::GetColorU32(IM_COL32_WHITE, 0.5f * opacity), inset * 0.5f);
        draw->PopClipRect();
    }

    void PrepareSmoothScroll(const char* childId, const float rowHeight) {
        SmoothScroll& scroll = g_smoothScrolls[ImGui::GetID(childId)];
        g_preparedScroll = &scroll;
        ImGuiWindow* window = scroll.window;
        if (!window) return;

        if (window->ScrollTarget.y < FLT_MAX) {
            const ImGuiContext& context = *GImGui;
            const bool wheel = context.WheelingWindow == window && context.WheelingWindowScrolledFrame == context.FrameCount;
            if (!wheel) {
                // Other scroll requests, such as keyboard navigation, land at
                // once and end any glide.
                scroll.gliding = false;
                return;
            }
            // Ticks add up from where the glide is heading, not from where
            // the content is drawn this frame.
            if (!scroll.gliding) {
                scroll.presented = window->Scroll.y;
                scroll.target = window->Scroll.y;
                scroll.velocity = 0.0f;
            }
            const float moved = window->ScrollTarget.y - window->Scroll.y;
            if (rowHeight > 0.0f) {
                // The small steps of a touchpad add up to a row.
                scroll.pending += moved;
                const float rows = std::round(scroll.pending / rowHeight);
                if (rows != 0.0f) {
                    scroll.pending = 0.0f;
                    scroll.target = (std::round(scroll.target / rowHeight) + rows) * rowHeight;
                }
            } else {
                scroll.target += moved;
            }
            scroll.target = std::clamp(scroll.target, 0.0f, window->ScrollMax.y);
            window->ScrollTarget.y = FLT_MAX;
            scroll.gliding = true;
        }
        if (!scroll.gliding) return;

        scroll.target = std::clamp(scroll.target, 0.0f, window->ScrollMax.y);
        if (OverlayMenuTheme::ReduceMotion()) {
            scroll.presented = scroll.target;
            scroll.velocity = 0.0f;
        } else {
            OverlayMenuTheme::Spring(scroll.presented, scroll.velocity, scroll.target, 0.2f);
        }
        if (std::fabs(scroll.presented - scroll.target) < 0.5f && std::fabs(scroll.velocity) < 8.0f) {
            scroll.presented = scroll.target;
            scroll.velocity = 0.0f;
            scroll.gliding = false;
        }
        ImGui::SetNextWindowScroll(ImVec2(-1.0f, scroll.presented));
    }

    void FinishSmoothScroll() {
        SmoothScroll* scroll = g_preparedScroll;
        g_preparedScroll = nullptr;
        if (!scroll) return;
        scroll->window = ImGui::GetCurrentWindow();
        // Something else moved the content, such as a page change: the glide
        // gives way.
        if (scroll->gliding && std::fabs(scroll->window->Scroll.y - scroll->presented) > 1.5f) scroll->gliding = false;
    }
} // namespace UiWidgets
