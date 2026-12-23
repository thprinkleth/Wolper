#include "UiWidgets.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <span>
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

    // Width of the column for a control that needs `natural` pixels, or 0
    // when the row is too narrow and the control goes under its label.
    float ControlColumn(const float natural) {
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

    // How long the page goes to a chosen result.
    constexpr double kSearchScrollSeconds = 0.4;

    // Reports the row while its page is read, or where its control is while
    // a result shows it. Brings the row into view and lights it for a moment
    // while it is the result that was chosen.
    void SearchRow(const RowText& text, const ImVec2 control, const ImVec2 controlSize) {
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
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const ImRect bounds(g_row.origin, ImVec2(g_row.origin.x + g_row.width, g_row.origin.y + g_row.height));
        // A page that just opened takes a few frames to reach its height, so
        // the row is asked for until it has.
        if (since < kSearchScrollSeconds) {
            ImGuiWindow* scrolling = window;
            while ((scrolling->Flags & ImGuiWindowFlags_ChildWindow) && scrolling->ParentWindow && ((scrolling->Flags & ImGuiWindowFlags_NoScrollWithMouse) || scrolling->ScrollMax.y <= 0.0f))
                scrolling = scrolling->ParentWindow;
            ImGui::ScrollToRectEx(scrolling, bounds, ImGuiScrollFlags_KeepVisibleCenterY);
        }
        const float lit = Clamp01(static_cast<float>((LitSeconds - since) / 0.6));
        const bool inSection = CurrentSection() != nullptr;
        const float left = inSection ? window->Pos.x + 5.0f : bounds.Min.x - 6.0f;
        const float right = inSection ? window->Pos.x + window->Size.x - 5.0f : bounds.Max.x + 6.0f;
        window->DrawList->AddRectFilled(ImVec2(left, bounds.Min.y + 3.0f), ImVec2(right, bounds.Max.y - 3.0f), ScaleAlpha(Col(Lerp(Palette::BoxBg, AccentRaw(), 0.3f)), lit), Metrics::ControlRounding);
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

    // Hover and press fill for clickable rows, inset so it never touches the
    // list's rounded corners.
    void RowHighlight(const bool hovered, const bool held) {
        if (!hovered && !held) return;
        ImGuiWindow* window = ImGui::GetCurrentWindow();
        const bool inSection = CurrentSection() != nullptr;
        const float left = inSection ? window->Pos.x + 5.0f : g_row.origin.x - 6.0f;
        const float right = inSection ? window->Pos.x + window->Size.x - 5.0f : g_row.origin.x + g_row.width + 6.0f;
        window->DrawList->AddRectFilled(ImVec2(left, g_row.origin.y + 3.0f), ImVec2(right, g_row.origin.y + g_row.height - 3.0f), Col(held ? Palette::FillHover : Palette::BoxHover), Metrics::ControlRounding);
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
        if (above > 0.0f) ImGui::Dummy(ImVec2(0.0f, above));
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
    int g_recentlyBoundCode = 0;
    int g_hotkeyFrame = -1;
    bool g_hotkeyListeningThisFrame = false;

    void BeginHotkeyFrame() {
        const int frame = ImGui::GetFrameCount();
        if (g_hotkeyFrame == frame) return;
        g_hotkeyFrame = frame;
        g_hotkeyListeningThisFrame = false;
    }

    bool IsAnyBindingInputDown() {
        for (int candidate = 1; candidate <= 0xFF; ++candidate) {
            if (candidate != InputBinding::Unbound && InputBinding::IsDown(candidate)) return true;
        }
        for (int candidate = InputBinding::GamepadFirst; candidate <= InputBinding::GamepadLast; ++candidate) {
            if (InputBinding::IsDown(candidate)) return true;
        }
        return false;
    }

    // The first input that is down and can be bound, or 0.
    int PressedBindingCode(const UiWidgets::HotkeyKind kind) {
        for (int candidate = 1; candidate <= 0xFF; ++candidate) {
            if (candidate == VK_SHIFT || candidate == VK_CONTROL || candidate == VK_MENU) continue;
            if (kind == UiWidgets::HotkeyKind::MenuToggle && !InputBinding::IsValidMenuCode(candidate)) continue;
            if (InputBinding::IsDown(candidate)) return candidate;
        }
        for (int candidate = InputBinding::GamepadFirst; candidate <= InputBinding::GamepadLast; ++candidate) {
            if (InputBinding::IsDown(candidate)) return candidate;
        }
        return 0;
    }

    constexpr float kKeycapDepth = 3.0f;

    // A keycap: a face over a darker lower edge. `sink` lowers the face onto
    // the edge while the key is pressed. Returns the face.
    ImRect DrawKeycap(ImDrawList* draw, const ImVec2 minimum, const ImVec2 maximum, const ImU32 face, const float sink) {
        constexpr float rounding = Metrics::ControlRounding;
        draw->AddRectFilled(ImVec2(minimum.x, minimum.y + kKeycapDepth), maximum, Col(Palette::KeyEdge), rounding);
        const ImRect faceRect(ImVec2(minimum.x, minimum.y + sink), ImVec2(maximum.x, maximum.y - kKeycapDepth + sink));
        draw->AddRectFilled(faceRect.Min, faceRect.Max, Col(face), rounding);
        return faceRect;
    }

    // A ring that breathes around something waiting for input, the kind of
    // live state that earns motion.
    void DrawListeningRing(ImDrawList* draw, const ImRect& around, const float rounding) {
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 5.0f);
        draw->AddRect(ImVec2(around.Min.x - 2.0f, around.Min.y - 2.0f), ImVec2(around.Max.x + 2.0f, around.Max.y + 2.0f), ImGui::GetColorU32(ImGuiCol_SliderGrab, 0.45f + 0.55f * pulse), rounding + 2.0f, 0, 2.0f);
    }

    // Label of the KeybindRow being drawn, which the capture sheet names.
    const char* g_hotkeyAction = nullptr;

    // The sheet's buttons from the previous frame. They are hit-tested
    // against raw input like the capture itself, so a click on them acts
    // before it could be recorded as the left mouse button.
    struct CaptureSheetButtons {
        ImRect cancel;
        ImRect remove;
    };
    CaptureSheetButtons g_captureButtons;

    void CenteredText(ImDrawList* draw, ImFont* font, const float size, const float centerX, const float y, const ImU32 color, const char* text) {
        draw->AddText(font, size, ImVec2(std::floor(centerX - TextWidth(font, size, text) * 0.5f), y), color, text);
    }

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
            constexpr const char* title = "Press a key";
            const char* hint = kind == UiWidgets::HotkeyKind::MenuToggle ? "Controller buttons work too. Esc cancels." : "Mouse and controller buttons work too. Esc cancels.";
            const std::string current = InputBinding::Name(value);
            const bool canRemove = kind == UiWidgets::HotkeyKind::Feature && value != InputBinding::Unbound;

            const float keyHeight = std::round(fontSize * 2.4f);
            const float keyWidth = std::round((std::max)(fontSize * 6.0f, TextWidth(strong, fontSize, current.c_str()) + fontSize * 2.0f));
            float contentWidth = (std::max)({fontSize * 17.0f, keyWidth, TextWidth(strong, titleSize, title), TextWidth(ImGui::GetFont(), SmallSize(), hint)});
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
            CenteredText(draw, strong, fontSize, centerX, std::floor((face.Min.y + face.Max.y - fontSize) * 0.5f), Col(value == InputBinding::Unbound ? Palette::TextFaint : Palette::TextMuted), current.c_str());
            y += keyHeight + titleGap;

            CenteredText(draw, strong, titleSize, centerX, y, Col(Palette::Text), title);
            y += titleSize;
            if (action) {
                CenteredText(draw, ImGui::GetFont(), fontSize, centerX, y + 4.0f, Col(Palette::TextMuted), action);
                y += actionHeight;
            }
            y += hintGap;
            CenteredText(draw, ImGui::GetFont(), SmallSize(), centerX, y, Col(Palette::TextFaint), hint);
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
        ImGui::EndChild();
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
        bool gliding = false;
    };

    std::unordered_map<ImGuiID, SmoothScroll> g_smoothScrolls;
    SmoothScroll* g_preparedScroll = nullptr;
    // Where the scroll bar was grabbed, measured from its top.
    float g_scrollGrab = 0.0f;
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
            std::span<const HeaderView> list;
            int* selected = nullptr;
        };

        constexpr int kMostHeaderViews = 16;

        // How far a line that sets a group of views apart stands from them.
        float HeaderGroupGap() {
            return std::round(FontSize() * 0.65f);
        }

        void DrawChevronDown(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color) {
            const ImVec2 points[] = {
                ImVec2(center.x - size * 0.5f, center.y - size * 0.25f),
                ImVec2(center.x, center.y + size * 0.25f),
                ImVec2(center.x + size * 0.5f, center.y - size * 0.25f),
            };
            draw->AddPolyline(points, 3, color, ImDrawFlags_None, 1.6f);
        }

        // The pop-up list of views under the header, with a check on the
        // chosen one.
        bool ViewMenu(const HeaderViews& views, const ImVec2& anchor) {
            ImGui::SetNextWindowPos(anchor);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 4.0f));
            const bool open = ImGui::BeginPopup("##viewMenu");
            ImGui::PopStyleVar();
            if (!open) return false;

            // The rows touch, so every point in the menu picks a view.
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
            const float rowHeight = ImGui::GetFrameHeight() + 6.0f;
            const float checkColumn = std::round(FontSize() * 1.6f);
            float labelWidth = 0.0f;
            for (const HeaderView& view : views.list)
                labelWidth = (std::max)(labelWidth, TextWidth(OverlayMenuTheme::StrongFont(), FontSize(), view.label));
            const float rowWidth = std::ceil(checkColumn + labelWidth + FontSize() * 1.5f);

            bool changed = false;
            ImDrawList* draw = ImGui::GetWindowDrawList();
            for (int index = 0; index < static_cast<int>(views.list.size()); ++index) {
                const HeaderView& view = views.list[index];
                if (view.startsGroup) {
                    const ImVec2 at = ImGui::GetCursorScreenPos();
                    draw->AddLine(ImVec2(at.x + 6.0f, at.y + 4.5f), ImVec2(at.x + rowWidth - 6.0f, at.y + 4.5f), Col(Palette::Border), 1.0f);
                    ImGui::Dummy(ImVec2(rowWidth, 9.0f));
                }
                ImGui::PushID(index);
                ImGui::BeginDisabled(!view.enabled);
                const ImVec2 position = ImGui::GetCursorScreenPos();
                const bool pressed = ImGui::InvisibleButton("##view", ImVec2(rowWidth, rowHeight));
                const bool hovered = ImGui::IsItemHovered();
                if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
                const bool chosen = *views.selected == index;
                if (hovered) draw->AddRectFilled(position, ImVec2(position.x + rowWidth, position.y + rowHeight), Col(Palette::FillHover), Metrics::ControlRounding);
                if (chosen) DrawCheck(draw, ImVec2(position.x + checkColumn * 0.55f, position.y + rowHeight * 0.5f), FontSize() * 0.7f, AccentBrightColor(), 2.0f);
                ImFont* font = chosen ? OverlayMenuTheme::StrongFont() : ImGui::GetFont();
                draw->AddText(font, FontSize(), Floor(ImVec2(position.x + checkColumn, position.y + (rowHeight - FontSize()) * 0.5f)), Col(Palette::Text), view.label);
                if (pressed) {
                    changed = !chosen;
                    *views.selected = index;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::PopStyleVar();
            ImGui::EndPopup();
            return changed;
        }

        float RingDiameter();
        void DrawSmallSwitch(ImDrawList* draw, const ImVec2& center, float on, bool hovered);

        ImGuiID ToolbarLeftKey(const ImGuiWindow* menu) {
            return ImHashStr("##toolbarLeft", 0, menu->ID);
        }

        // The views as words. They touch, so every point between them picks
        // one. Only measures them without `draw`. Returns their width.
        float ViewWords(const HeaderViews& views, const float height, const bool draw, bool* changed) {
            const float fontSize = FontSize();
            const float padding = std::round(fontSize * 0.65f);
            ImFont* strong = OverlayMenuTheme::StrongFont();
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            float x = 0.0f;
            for (int index = 0; index < static_cast<int>(views.list.size()); ++index) {
                const HeaderView& view = views.list[index];
                if (view.startsGroup) {
                    const float gap = HeaderGroupGap();
                    const float line = std::floor(origin.x + x + gap) + 0.5f;
                    if (draw) ImGui::GetWindowDrawList()->AddLine(ImVec2(line, origin.y + std::round(height * 0.3f)), ImVec2(line, origin.y + std::round(height * 0.78f)), Col(Palette::Border), 1.0f);
                    x += gap * 2.0f;
                }
                const float width = std::ceil(TextWidth(strong, fontSize, view.label)) + padding * 2.0f;
                if (draw) {
                    ImGui::PushID(index);
                    ImGui::BeginDisabled(!view.enabled);
                    ImGui::SetCursorScreenPos(ImVec2(origin.x + x, origin.y));
                    const ImGuiID id = ImGui::GetID("##view");
                    const bool pressed = ImGui::InvisibleButton("##view", ImVec2(width, height));
                    const bool hovered = ImGui::IsItemHovered();
                    const bool chosen = index == *views.selected;
                    if (hovered && !chosen) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    if (pressed && !chosen) {
                        *views.selected = index;
                        *changed = true;
                        UiFeedback::Play(UiFeedback::Sound::Click);
                    }
                    // A little low, so the words stand on the title's line.
                    ImGui::GetWindowDrawList()->AddText(chosen ? strong : ImGui::GetFont(), fontSize, ImVec2(origin.x + x + padding, std::floor(origin.y + (height - fontSize) * 0.5f + fontSize * 0.12f)), Col(chosen || hovered ? Palette::Text : Palette::TextMuted), view.label);
                    ImGui::RenderNavCursor(ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()), id);
                    ImGui::EndDisabled();
                    ImGui::PopID();
                }
                x += width;
            }
            return x;
        }

        // The chosen view alone, which opens a menu of all of them.
        void ViewButton(const HeaderViews& views, const float height, bool* changed) {
            const float fontSize = FontSize();
            const float padding = std::round(fontSize * 0.65f);
            const float chevron = std::round(fontSize * 0.55f);
            const char* view = *views.selected >= 0 && *views.selected < static_cast<int>(views.list.size()) ? views.list[*views.selected].label : "";
            ImFont* strong = OverlayMenuTheme::StrongFont();
            const float textWidth = std::ceil(TextWidth(strong, fontSize, view));
            const ImVec2 position = ImGui::GetCursorScreenPos();
            const ImVec2 size(padding * 2.0f + textWidth + std::round(fontSize * 0.5f) + chevron, height);
            const bool pressed = ImGui::InvisibleButton("##views", size);
            const bool hovered = ImGui::IsItemHovered();
            if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImDrawList* draw = ImGui::GetWindowDrawList();
            if (hovered || ImGui::IsPopupOpen("##viewMenu")) draw->AddRectFilled(position, position + size, Col(Palette::Fill), Metrics::ControlRounding);
            draw->AddText(strong, fontSize, ImVec2(position.x + padding, std::floor(position.y + (height - fontSize) * 0.5f + fontSize * 0.12f)), Col(Palette::Text), view);
            DrawChevronDown(draw, ImVec2(position.x + size.x - padding - chevron * 0.5f, position.y + height * 0.5f + 2.0f), chevron, Col(Palette::TextMuted));
            if (pressed) ImGui::OpenPopup("##viewMenu");
            if (ViewMenu(views, ImVec2(position.x, position.y + size.y + 6.0f))) *changed = true;
        }

        // The title, which is also the name beside the product's master
        // switch where it has one. Returns true when that was flipped.
        bool HeaderTitle(const char* title, bool* enabled, const char* help, const bool canToggle, const float height) {
            ImFont* strong = OverlayMenuTheme::StrongFont();
            ImGui::PushFont(nullptr, std::round(FontSize() * 1.35f));
            const float size = FontSize();
            const float indent = enabled ? RingIndent() : 0.0f;
            const ImVec2 position = ImGui::GetCursorScreenPos();
            const ImVec2 bounds(indent + std::ceil(TextWidth(strong, size, title)), height);
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const ImVec2 text(position.x + indent, std::floor(position.y + (height - size) * 0.5f));
            bool pressed = false;
            bool shown = true;
            if (enabled) {
                ImGui::BeginDisabled(!canToggle);
                const ImGuiID id = ImGui::GetID("##enabled");
                if (ImGui::InvisibleButton("##enabled", bounds)) {
                    PlaySwitchSound(enabled);
                    *enabled = !*enabled;
                    pressed = true;
                }
                const bool hovered = ImGui::IsItemHovered();
                if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                DrawSmallSwitch(draw, ImVec2(position.x + RingDiameter() * 0.5f, text.y + std::round(size * 0.55f)), OverlayMenuTheme::SmoothAnimation(id, *enabled ? 1.0f : 0.0f, 22.0f), hovered);
                ImGui::RenderNavCursor(ImRect(position, position + bounds), id);
                shown = *enabled || hovered;
            } else {
                ImGui::Dummy(bounds);
            }
            draw->AddText(strong, size, text, Col(shown ? Palette::Text : Palette::TextMuted), title);
            ImGui::PopFont();
            if (enabled) {
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) {
                    const std::string action = std::string(*enabled ? "Turn off " : "Turn on ") + title;
                    Tooltip(help && *help ? help : action.c_str());
                }
            }
            ImGui::SameLine(0.0f, std::round(FontSize() * 0.65f));
            return pressed;
        }

        // The header stands in the toolbar, the menu window's band above the
        // page, between the brand and the menu's buttons.
        bool DrawPageHeader(const char* title, bool* enabled, const char* help, const bool canToggle, const HeaderViews& views) {
            if (!title) return false;
            const char* names[kMostHeaderViews];
            std::ranges::transform(views.list, names, &HeaderView::label);
            const bool searchedView = FollowSearchViews(names, static_cast<int>(views.list.size()), views.selected);
            ImGuiWindow* page = ImGui::GetCurrentWindow();
            ImGuiWindow* menu = page->ParentWindow;
            // A page read for the search has no toolbar above it.
            if (ReadingForSearch() || !menu) return searchedView;

            const float height = std::round(FontSize() * 2.0f);
            // A menu of an older module doesn't say where its brand ends.
            const float left = menu->Pos.x + menu->StateStorage.GetFloat(ToolbarLeftKey(menu), FontSize() * 11.0f);
            const ImVec2 position(std::floor(left), std::floor(menu->Pos.y + (Metrics::ToolbarHeight - height) * 0.5f));
            const ImVec2 size((std::max)(1.0f, menu->Pos.x + menu->Size.x - Metrics::ToolbarButtonsWidth - position.x), height);
            const ImVec2 cursor = ImGui::GetCursorScreenPos();
            const ImVec2 contentMax = page->DC.CursorMaxPos;
            const ImVec2 idealMax = page->DC.IdealMaxPos;
            // The child lies outside the page, so the page's clip is widened to it.
            ImGui::PushClipRect(position, position + size, false);
            ImGui::SetCursorScreenPos(position);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            ImGui::BeginChild("##pageHeader", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings);
            ImGui::PopStyleVar();
            const bool toggled = HeaderTitle(title, enabled, help, canToggle, height);
            bool viewChanged = false;
            if (!views.list.empty()) {
                if (ViewWords(views, height, false, nullptr) <= ImGui::GetContentRegionAvail().x)
                    ViewWords(views, height, true, &viewChanged);
                else
                    ViewButton(views, height, &viewChanged);
            }
            ImGui::EndChild();
            ImGui::PopClipRect();
            ImGui::SetCursorScreenPos(cursor);
            page->DC.CursorMaxPos = contentMax;
            page->DC.IdealMaxPos = idealMax;
            if (viewChanged) ImGui::SetScrollY(0.0f);
            return toggled || viewChanged || searchedView;
        }
    } // namespace

    void SetToolbarLeft(const float left) {
        ImGuiWindow* menu = ImGui::GetCurrentWindow();
        menu->StateStorage.SetFloat(ToolbarLeftKey(menu), left);
    }

    bool SearchViews(const char* const* names, const int count, int* view) {
        return FollowSearchViews(names, count, view);
    }

    bool ReadingForSearch() {
        const MenuSearch::Link* link = SearchLink();
        return link && link->reading;
    }

    bool SearchWants(const char* section) {
        const MenuSearch::Link* link = SearchLink();
        return link && !link->reading && link->wantedRow && link->wantedPage == link->page && link->wantedSection == MenuSearch::SectionKey(section) && ImGui::GetTime() - link->wantedAt < kSearchScrollSeconds;
    }

    void EndSearchRead() {
        if (!g_readView.view) return;
        *g_readView.view = g_readView.shown;
        g_readView = {};
    }

    bool PageHeader(const char* title, bool* enabled, const char* help, const bool canToggle) {
        return DrawPageHeader(title, enabled, help, canToggle, {});
    }

    bool PageHeader(const char* title, const char* const* views, const int viewCount, int* view, bool* enabled, const char* help, const bool canToggle) {
        HeaderView list[kMostHeaderViews];
        const int count = views ? (std::min)(viewCount, kMostHeaderViews) : 0;
        for (int index = 0; index < count; ++index)
            list[index].label = views[index];
        return PageHeader(title, list, count, view, enabled, help, canToggle);
    }

    bool PageHeader(const char* title, const HeaderView* views, const int viewCount, int* view, bool* enabled, const char* help, const bool canToggle) {
        if (!views || viewCount <= 0 || !view) return PageHeader(title, enabled, help, canToggle);
        return DrawPageHeader(title, enabled, help, canToggle, {std::span(views, static_cast<std::size_t>((std::min)(viewCount, kMostHeaderViews))), view});
    }

    bool PageHeader(const char* title, const char*, bool* enabled, const char* help, const bool canToggle) {
        return PageHeader(title, enabled, help, canToggle);
    }

    bool PageHeader(const char* title, const char*, const char* const* views, const int viewCount, int* view) {
        return PageHeader(title, views, viewCount, view);
    }

    // ---- The page's grid -------------------------------------------------

    float PageRoom() {
        const ImGuiWindow* page = ImGui::GetCurrentWindow();
        return (std::max)(0.0f, std::floor(page->Size.y - page->WindowPadding.y - Metrics::PageBottomSpacing - ImGui::GetStyle().ItemSpacing.y - ImGui::GetCursorPosY()));
    }

    Grid PageGrid(const int most, float narrowest) {
        if (narrowest <= 0.0f) narrowest = FontSize() * 18.5f;
        const float available = ImGui::GetContentRegionAvail().x;
        Grid grid;
        grid.gap = std::round(FontSize() * 1.4f);
        grid.columns = std::clamp(static_cast<int>((available + grid.gap) / (narrowest + grid.gap)), 1, (std::max)(1, most));
        grid.column = std::floor((available - grid.gap * static_cast<float>(grid.columns - 1)) / static_cast<float>(grid.columns));
        return grid;
    }

    namespace {
        // Where the current window starts its lines and ends its content.
        struct LineSpan {
            float indent = 0.0f;
            float contentRight = 0.0f;
            float workRight = 0.0f;
        };

        LineSpan CurrentLineSpan() {
            const ImGuiWindow* window = ImGui::GetCurrentWindow();
            return {window->DC.Indent.x, window->ContentRegionRect.Max.x, window->WorkRect.Max.x};
        }

        void SetLineSpan(const LineSpan& span) {
            ImGuiWindow* window = ImGui::GetCurrentWindow();
            window->DC.Indent.x = span.indent;
            window->ContentRegionRect.Max.x = span.contentRight;
            window->WorkRect.Max.x = span.workRight;
        }

        // Both edges on screen.
        void SetLineSpan(const float left, const float right) {
            const ImGuiWindow* window = ImGui::GetCurrentWindow();
            SetLineSpan({left - window->Pos.x - window->DC.ColumnsOffset.x, right, right});
        }

        struct Region {
            LineSpan outside;
            ImVec2 cursor;
        };

        constexpr int kMostRegions = 8;
        Region g_regions[kMostRegions];
        int g_regionDepth = 0;
    } // namespace

    void BeginRegion(const ImVec2& position, const float width) {
        IM_ASSERT(g_regionDepth < kMostRegions);
        g_regions[g_regionDepth++] = {CurrentLineSpan(), ImGui::GetCursorScreenPos()};
        SetLineSpan(position.x, position.x + width);
        ImGui::SetCursorScreenPos(position);
    }

    float EndRegion() {
        const Region& region = g_regions[--g_regionDepth];
        const float bottom = ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y;
        SetLineSpan(region.outside);
        ImGui::SetCursorScreenPos(region.cursor);
        return bottom;
    }

    namespace {
        constexpr int kMostGroupColumns = 6;

        // The columns groups stand in, kept in the storage of the window they
        // are in while they are open: the groups of one page can come from
        // several modules.
        struct GroupColumns {
            std::uint32_t structSize = sizeof(GroupColumns);
            int count = 0;
            int current = -1;
            float left = 0.0f;
            float width = 0.0f;
            float gap = 0.0f;
            float top = 0.0f;
            // Where the next group of each column starts, on screen.
            float next[kMostGroupColumns] = {};
            LineSpan outside;
        };

        GroupColumns g_groupColumns;

        ImGuiID GroupColumnsKey() {
            return ImHashStr("##groupColumns");
        }

        GroupColumns* OpenGroupColumns() {
            auto* columns = static_cast<GroupColumns*>(ImGui::GetCurrentWindow()->StateStorage.GetVoidPtr(GroupColumnsKey()));
            return columns && columns->structSize >= sizeof(GroupColumns) ? columns : nullptr;
        }

        // From one group to the next under it.
        float GroupDistance() {
            return std::round(FontSize() * 1.3f);
        }

        // Ends the group being drawn, however it was drawn.
        void CloseGroup(GroupColumns& columns) {
            if (columns.current < 0) return;
            const float bottom = ImGui::GetCursorScreenPos().y - ImGui::GetStyle().ItemSpacing.y;
            if (bottom > columns.next[columns.current]) columns.next[columns.current] = bottom + GroupDistance();
        }

        // Moves to the column that is shortest so far.
        void NextGroup() {
            GroupColumns* columns = OpenGroupColumns();
            if (!columns) return;
            CloseGroup(*columns);
            columns->current = static_cast<int>(std::min_element(columns->next, columns->next + columns->count) - columns->next);
            const float left = columns->left + (columns->width + columns->gap) * static_cast<float>(columns->current);
            SetLineSpan(left, left + columns->width);
            ImGui::SetCursorScreenPos(ImVec2(left, columns->next[columns->current]));
        }
    } // namespace

    void BeginGroups(const int most, const float narrowest) {
        const Grid grid = PageGrid((std::min)(most, kMostGroupColumns), narrowest);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        g_groupColumns = {};
        g_groupColumns.count = grid.columns;
        g_groupColumns.left = origin.x;
        g_groupColumns.width = grid.column;
        g_groupColumns.gap = grid.gap;
        g_groupColumns.top = origin.y;
        std::fill_n(g_groupColumns.next, grid.columns, origin.y);
        g_groupColumns.outside = CurrentLineSpan();
        ImGui::GetCurrentWindow()->StateStorage.SetVoidPtr(GroupColumnsKey(), &g_groupColumns);
    }

    void EndGroups() {
        GroupColumns* columns = OpenGroupColumns();
        if (!columns) return;
        CloseGroup(*columns);
        SetLineSpan(columns->outside);
        // The last groups need no distance to a next one.
        const float bottom = *std::max_element(columns->next, columns->next + columns->count) - GroupDistance();
        ImGui::SetCursorScreenPos(ImVec2(columns->left, (std::max)(columns->top, bottom)));
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
        ImGui::GetCurrentWindow()->StateStorage.SetVoidPtr(GroupColumnsKey(), nullptr);
    }

    void BeginSection(const char* title, const char* info) {
        NextGroup();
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
        ImGui::EndChild();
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

    float TitleLineHeight() {
        return SmallSize() + SmallButtonPaddingY() * 2.0f;
    }

    void TitleLine(const char* text, const float actionsWidth) {
        if (!text) return;
        const float size = SmallSize();
        const float height = TitleLineHeight();
        const float width = (std::max)(1.0f, ImGui::GetContentRegionAvail().x);
        const ImVec2 position = Floor(ImGui::GetCursorScreenPos());
        const float right = position.x + width - (actionsWidth > 0.0f ? actionsWidth + size : 0.0f);
        ImGui::PushFont(OverlayMenuTheme::StrongFont(), size);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(Palette::TextMuted));
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2(position.x, position.y + std::floor((height - size) * 0.5f)), ImVec2(right, position.y + height), right, text, nullptr, nullptr);
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(width, height));
        if (actionsWidth > 0.0f) ImGui::SetCursorScreenPos(ImVec2(position.x + width - actionsWidth, position.y));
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

    namespace {
        void TooltipNote(const Tone tone, const char* note) {
            ImGui::Dummy(ImVec2(0.0f, 1.0f));
            ImGui::PushFont(OverlayMenuTheme::StrongFont(), SmallSize());
            ImGui::PushStyleColor(ImGuiCol_Text, tone == Tone::Neutral ? Col(Palette::TextMuted) : Col(ToneColor(tone)));
            ImGui::TextUnformatted(note);
            ImGui::PopStyleColor();
            ImGui::PopFont();
        }

        // Inside a tooltip: `text` with the note FormatTooltipNote put into it.
        void TooltipText(const char* text) {
            const char* separator = std::strchr(text, kTooltipNoteSeparator);
            if (!separator || !separator[1] || !separator[2]) {
                ImGui::TextUnformatted(text);
                return;
            }
            if (separator > text) ImGui::TextUnformatted(text, separator);
            TooltipNote(ToneFromCode(separator[1]), separator + 2);
        }
    } // namespace

    void Tooltip(const char* text) {
        if (!text || !*text) return;
        BeginTooltip();
        ImGui::PushTextWrapPos(FontSize() * 24.0f);
        TooltipText(text);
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
        const float iconRadius = std::round(FontSize() * 0.55f);
        const float textX = iconRadius * 2.0f + std::round(FontSize() * 0.6f);
        const float textWidth = (std::max)(1.0f, (std::min)(width - textX, FontSize() * 46.0f));
        const bool hasTitle = title && *title;
        const bool hasBody = body && *body;
        ImFont* titleFont = OverlayMenuTheme::StrongFont();
        const float titleHeight = hasTitle ? WrappedHeight(titleFont, FontSize(), title, textWidth) : 0.0f;
        const float bodyHeight = hasBody ? WrappedHeight(ImGui::GetFont(), SmallSize(), body, textWidth) : 0.0f;
        const float gap = hasTitle && hasBody ? 3.0f : 0.0f;
        const float height = (std::max)(iconRadius * 2.0f, titleHeight + gap + bodyHeight);

        const ImVec2 origin = Floor(ImGui::GetCursorScreenPos());
        ImDrawList* draw = ImGui::GetWindowDrawList();
        DrawToneIcon(draw, ImVec2(origin.x + iconRadius, origin.y + std::round((hasTitle ? FontSize() : SmallSize()) * 0.55f)), iconRadius, tone);
        float y = origin.y;
        if (hasTitle) {
            draw->AddText(titleFont, FontSize(), ImVec2(origin.x + textX, y), Col(Palette::Text), title, nullptr, textWidth);
            y += titleHeight + gap;
        }
        if (hasBody) draw->AddText(ImGui::GetFont(), SmallSize(), ImVec2(origin.x + textX, y), Col(Palette::TextMuted), body, nullptr, textWidth);
        ImGui::Dummy(ImVec2(width, height));
    }

    bool EmptyState(const char* title, const char* body, const char* action, const ImVec2& size) {
        const float width = size.x > 0.0f ? size.x : ImGui::GetContentRegionAvail().x;
        const float room = size.y > 0.0f ? size.y : PageRoom();
        const float wrap = (std::max)(1.0f, (std::min)(width, FontSize() * 26.0f));
        const float gap = std::round(FontSize() * 0.4f);
        const float actionGap = std::round(FontSize() * 1.1f);
        ImFont* strong = OverlayMenuTheme::StrongFont();
        const float titleSize = std::round(FontSize() * 1.2f);

        // The text's lines are centred one by one.
        const auto lines = [&](ImFont* font, const float textSize, const char* text, float y, const ImU32 color, const float centerX, const bool draw) {
            const char* end = text + std::strlen(text);
            for (const char* at = text; at < end;) {
                const char* stop = font->CalcWordWrapPosition(textSize, at, end, wrap);
                if (stop == at) stop = at + 1;
                if (draw) ImGui::GetWindowDrawList()->AddText(font, textSize, ImVec2(std::floor(centerX - TextWidth(font, textSize, at, stop) * 0.5f), y), color, at, stop);
                y += std::round(textSize * 1.25f);
                at = stop;
                while (at < end && (*at == ' ' || *at == '\n'))
                    ++at;
            }
            return y;
        };
        const bool hasBody = body && *body;
        float height = lines(strong, titleSize, title, 0.0f, 0, 0.0f, false);
        if (hasBody) height = lines(ImGui::GetFont(), FontSize(), body, height + gap, 0, 0.0f, false);
        if (action) height += actionGap + ImGui::GetFrameHeight();

        const ImVec2 origin = Floor(ImGui::GetCursorScreenPos());
        const float centerX = std::floor(origin.x + width * 0.5f);
        // A little above the middle, where the eye looks for it.
        float y = std::floor(origin.y + (std::max)(0.0f, (room - height) * 0.42f));
        y = lines(strong, titleSize, title, y, Col(Palette::Text), centerX, true);
        if (hasBody) y = lines(ImGui::GetFont(), FontSize(), body, y + gap, Col(Palette::TextMuted), centerX, true);
        bool pressed = false;
        if (action) {
            ImGui::SetCursorScreenPos(ImVec2(std::floor(centerX - ButtonWidth(action, ButtonKind::Primary) * 0.5f), y + actionGap));
            pressed = Button(action, ImVec2(0.0f, 0.0f), ButtonKind::Primary);
        }
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(width, (std::max)(room, height)));
        return pressed;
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
        ImGui::EndChild();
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

    float SmallButtonWidth(const char* label) {
        if (!label) return 0.0f;
        return TextWidth(ButtonFont(ButtonKind::Secondary), SmallSize(), label, ImGui::FindRenderedTextEnd(label)) + ButtonPadding(SmallSize(), true) * 2.0f;
    }

    float ButtonWidth(const char* label, const ButtonKind kind) {
        if (!label) return 0.0f;
        return TextWidth(ButtonFont(kind), FontSize(), label, ImGui::FindRenderedTextEnd(label)) + ButtonPadding(FontSize(), false) * 2.0f;
    }

    bool CopyButton(const char* label) {
        constexpr double kCopiedSeconds = 1.5;
        static ImGuiID copied = 0;
        static double copiedAt = 0.0;
        const ImGuiID id = ImGui::GetID(label);
        const bool said = copied == id && ImGui::GetTime() < copiedAt + kCopiedSeconds;
        char text[64];
        std::snprintf(text, sizeof(text), "%s###%08X", said ? "Copied" : label, id);
        if (!DrawButton(text, ImVec2(CopyButtonWidth(label), 0.0f), true, ButtonKind::Secondary)) return false;
        copied = id;
        copiedAt = ImGui::GetTime();
        return true;
    }

    float CopyButtonWidth(const char* label) {
        return (std::max)(SmallButtonWidth(label), SmallButtonWidth("Copied"));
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

    bool HoldButton(const char* strId, const Icon icon, const float seconds, const char* tooltip) {
        if (!strId) return false;

        ImGui::PushID(strId);
        const float size = ImGui::GetFrameHeight();
        const ImVec2 position = ImGui::GetCursorScreenPos();
        const ImGuiID id = ImGui::GetID("##hold");
        ImGui::InvisibleButton("##hold", ImVec2(size, size));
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

        ImVec2 minimum = position;
        ImVec2 maximum(position.x + size, position.y + size);
        PressBounds(id, held, minimum, maximum);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (hovered || held || progress > 0.0f) draw->AddRectFilled(minimum, maximum, Col(Lerp(Palette::FillHover, Palette::Danger, 0.18f)), Metrics::ControlRounding);
        // The danger colour rises from the foot of the button as it is held.
        if (progress > 0.0f) {
            const float top = maximum.y - (maximum.y - minimum.y) * progress;
            draw->PushClipRect(ImVec2(minimum.x, top), maximum, true);
            draw->AddRectFilled(minimum, maximum, Col(Palette::Danger), Metrics::ControlRounding);
            draw->PopClipRect();
        }
        const ImU32 glyph = progress > 0.5f ? Col(Palette::Text) : Col(hovered || held ? Palette::Danger : Palette::IconIdle);
        DrawIconGlyph(draw, icon, minimum, maximum, glyph);
        ImGui::RenderNavCursor(ImRect(position, ImVec2(position.x + size, position.y + size)), id);
        if (tooltip && hovered) Tooltip(tooltip);
        ImGui::PopID();
        return done;
    }

    bool HotkeyButton(const char* strId, int& value, const float width, const HotkeyKind kind) {
        if (!strId) return false;

        BeginHotkeyFrame();
        ImGui::PushID(strId);
        const bool listening = g_activeHotkeyBinding == &value;
        const std::string text = listening ? "Press a key..." : InputBinding::Name(value);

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
        }

        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImU32 faceColor = listening ? Lerp(Palette::Fill, AccentRaw(), 0.25f) : (hovered ? Palette::FillHover : Palette::Fill);
        const ImRect face = DrawKeycap(draw, position, ImVec2(position.x + size.x, position.y + size.y), faceColor, active ? 2.0f : 0.0f);
        if (listening) DrawListeningRing(draw, face, Metrics::ControlRounding);

        ImFont* font = OverlayMenuTheme::StrongFont();
        const float textWidth = TextWidth(font, FontSize(), text.c_str());
        const ImU32 textColor = listening ? AccentBrightColor() : Col(value == InputBinding::Unbound ? Palette::TextMuted : Palette::Text);
        draw->PushClipRect(face.Min, face.Max, true);
        draw->AddText(font, FontSize(), Floor(ImVec2((std::max)(face.Min.x + 8.0f, (face.Min.x + face.Max.x - textWidth) * 0.5f), (face.Min.y + face.Max.y - FontSize()) * 0.5f)), textColor, text.c_str());
        draw->PopClipRect();
        ImGui::RenderNavCursor(ImRect(position, ImVec2(position.x + size.x, position.y + size.y)), id);

        bool changed = false;
        if (g_activeHotkeyBinding == &value) {
            g_hotkeyListeningThisFrame = true;
            if (g_waitingForHotkeyRelease) {
                g_waitingForHotkeyRelease = IsAnyBindingInputDown();
            } else {
                const ImVec2 mouse = ImGui::GetIO().MousePos;
                const bool click = InputBinding::IsDown(VK_LBUTTON);
                int code = 0;
                if (click && g_captureButtons.remove.Contains(mouse)) {
                    code = VK_LBUTTON;
                    value = InputBinding::Unbound;
                    changed = true;
                } else if (click && g_captureButtons.cancel.Contains(mouse)) {
                    code = VK_LBUTTON;
                } else {
                    // Escape cancels; every other input becomes the key.
                    code = PressedBindingCode(kind);
                    if (code != 0 && code != VK_ESCAPE) {
                        value = code;
                        changed = true;
                    }
                }
                if (code != 0) {
                    // Held until released, so the input does not also reach
                    // the game or the menu.
                    g_recentlyBoundCode = code;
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
            if (InputBinding::IsDown(g_recentlyBoundCode)) {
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

    bool SegmentedRow(const char* strId, const char* label, const Segment* segments, const int count, int* selected, const char* help) {
        if (!label || !segments || count <= 0) return false;
        ImGui::PushID(strId);
        const float natural = SegmentedWidth(segments, count);
        const float available = ImGui::GetContentRegionAvail().x;
        const float column = ControlColumn(natural);
        const bool stacked = column <= 0.0f;
        float width = column;
        if (stacked) {
            width = (std::max)(natural, available * 0.6f);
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
        const float width = column > 0.0f ? column : kHotkeyButtonWidth;
        LayoutRow(LabelWithInfo(label, help), 0.0f, width, ImGui::GetFrameHeight(), column <= 0.0f);
        g_hotkeyAction = label;
        const bool changed = HotkeyButton(strId, value, width, kind);
        g_hotkeyAction = nullptr;
        FinishRow();
        ImGui::PopID();
        return changed;
    }

    namespace {
        // The pop-up "##picker" of the current ID, for a colour of three
        // numbers or, with `alpha`, four.
        bool ColorPopup(float* color, const bool alpha) {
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
            return changed;
        }

        ImU32 ColorValue(const float* color, const bool alpha) {
            return ImGui::ColorConvertFloat4ToU32(ImVec4(color[0], color[1], color[2], alpha ? color[3] : 1.0f));
        }
    } // namespace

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
        const ImU32 value = ColorValue(color, alpha);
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
        const bool changed = ColorPopup(color, alpha);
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

    // ---- Rings ---------------------------------------------------------

    namespace {
        // Angles run clockwise from the right, as ImGui's paths do.
        constexpr float kTau = 2.0f * std::numbers::pi_v<float>;
        constexpr float kTop = -0.25f * kTau;
        // An amount's arc runs from the lower left over the top to the lower
        // right and leaves the quarter at the bottom open.
        constexpr float kAmountStart = 0.375f * kTau;
        constexpr float kAmountSweep = 0.75f * kTau;

        ImVec2 OnCircle(const ImVec2& center, const float radius, const float angle) {
            return ImVec2(center.x + radius * std::cos(angle), center.y + radius * std::sin(angle));
        }

        float Distance(const ImVec2& first, const ImVec2& second) {
            return std::hypot(first.x - second.x, first.y - second.y);
        }

        // An arc with round ends. They are half discs that only touch it, so a
        // fading ring has no darker ends.
        void DrawArc(ImDrawList* draw, const ImVec2& center, const float radius, const float thickness, const float from, const float to, const ImU32 color) {
            if (to <= from) return;
            draw->PathArcTo(center, radius, from, to);
            draw->PathStroke(color, ImDrawFlags_None, thickness);
            constexpr float half = kTau * 0.5f;
            draw->PathArcTo(OnCircle(center, radius, to), thickness * 0.5f, to, to + half, 8);
            draw->PathFillConvex(color);
            draw->PathArcTo(OnCircle(center, radius, from), thickness * 0.5f, from - half, from, 8);
            draw->PathFillConvex(color);
        }

        // A ring with a part for each option, `air` apart. `chosen` lies
        // between two parts while the light moves from one to the other.
        void DrawParts(ImDrawList* draw, const ImVec2& center, const float radius, const float thickness, const float air, const int count, const float chosen, const bool lit) {
            const float part = kTau / static_cast<float>((std::max)(count, 1));
            const float gap = (thickness + air) / radius;
            const auto drawPart = [&](const float index, const ImU32 color) { DrawArc(draw, center, radius, thickness, kTop + index * part + gap * 0.5f, kTop + (index + 1.0f) * part - gap * 0.5f, color); };
            for (int index = 0; index < count; ++index)
                drawPart(static_cast<float>(index), Col(Palette::BorderStrong));
            if (lit) drawPart(chosen, AccentColor());
        }

        void DrawAmount(ImDrawList* draw, const ImVec2& center, const float radius, const float thickness, const float amount) {
            DrawArc(draw, center, radius, thickness, kAmountStart, kAmountStart + kAmountSweep, Col(Palette::BorderStrong));
            if (amount > 0.0f) DrawArc(draw, center, radius, thickness, kAmountStart, kAmountStart + kAmountSweep * (std::max)(Clamp01(amount), 0.004f), AccentColor());
        }

        float AmountOf(const float value, const float minimum, const float maximum) {
            return Clamp01(maximum > minimum ? (value - minimum) / (maximum - minimum) : 0.0f);
        }

        // Where a choice's light is on its way to the chosen option.
        float ChosenPart(const ImGuiID id, const int selected) {
            return OverlayMenuTheme::SlideAnimation(ImHashStr("##chosen", 0, id), static_cast<float>((std::max)(selected, 0)), 18.0f);
        }

        // The options an arrow key moves to skip the ones that can't be taken.
        int NextChoice(const Segment* choices, const int count, const int selected, const int step) {
            int next = selected + step;
            while (next >= 0 && next < count && !choices[next].enabled)
                next += step;
            return next >= 0 && next < count ? next : selected;
        }

        // Text in the middle of a circle, wrapped to `width`.
        void CenteredLines(ImDrawList* draw, ImFont* font, const float size, const ImVec2& center, const float width, const ImU32 color, const char* text) {
            constexpr int kMostLines = 4;
            const char* starts[kMostLines] = {};
            const char* ends[kMostLines] = {};
            int count = 0;
            const char* end = text + std::strlen(text);
            for (const char* at = text; at < end && count < kMostLines;) {
                const char* stop = font->CalcWordWrapPosition(size, at, end, width);
                if (stop == at) stop = end;
                starts[count] = at;
                ends[count++] = stop;
                at = stop;
                while (at < end && *at == ' ')
                    ++at;
            }
            const float lineHeight = std::round(size * 1.12f);
            float y = std::floor(center.y - lineHeight * static_cast<float>(count) * 0.5f);
            for (int line = 0; line < count; ++line) {
                draw->AddText(font, size, ImVec2(std::floor(center.x - TextWidth(font, size, starts[line], ends[line]) * 0.5f), y), color, starts[line], ends[line]);
                y += lineHeight;
            }
        }

        // ---- Sheets a ring opens ----

        // A ring's options or its dial stand over the menu, which dims behind
        // them, around the ring they belong to. A click beside them or Escape
        // closes them.
        struct RingSheet {
            ImDrawList* draw = nullptr;
            ImVec2 center;
            float appear = 0.0f;
        };

        // What the page keeps lit this frame.
        struct {
            ImRect area;
            int frame = -1;
        } g_lit;

        // Dims everything but the lit area, and of that what the sheet itself
        // stands on.
        void DimBehind(const RingSheet& sheet, const ImRect& menu, const float reach) {
            const ImU32 color = ImGui::GetColorU32(Palette::WindowBg, 0.94f);
            ImRect lit = g_lit.area;
            lit.ClipWithFull(menu);
            if (g_lit.frame != ImGui::GetFrameCount() || lit.GetWidth() <= 0.0f || lit.GetHeight() <= 0.0f) {
                sheet.draw->AddRectFilled(menu.Min, menu.Max, color, Metrics::WindowRounding);
                return;
            }
            const auto clipped = [&](const ImVec2& minimum, const ImVec2& maximum, const auto& dim) {
                sheet.draw->PushClipRect(minimum, maximum);
                dim();
                sheet.draw->PopClipRect();
            };
            const auto whole = [&] { sheet.draw->AddRectFilled(menu.Min, menu.Max, color, Metrics::WindowRounding); };
            clipped(menu.Min, ImVec2(menu.Max.x, lit.Min.y), whole);
            clipped(ImVec2(menu.Min.x, lit.Max.y), menu.Max, whole);
            clipped(ImVec2(menu.Min.x, lit.Min.y), ImVec2(lit.Min.x, lit.Max.y), whole);
            clipped(ImVec2(lit.Max.x, lit.Min.y), ImVec2(menu.Max.x, lit.Max.y), whole);
            clipped(lit.Min, lit.Max, [&] { sheet.draw->AddCircleFilled(sheet.center, reach, color, 96); });
        }

        // `reach` is how far the sheet extends from its middle, which moves
        // in from the menu's edges to fit it.
        bool BeginRingSheet(const ImGuiID id, const ImVec2& ring, const float reach, RingSheet& sheet) {
            if (!ImGui::IsPopupOpen(id, ImGuiPopupFlags_None)) return false;
            // From a search result the ring's own root is the search.
            const ImGuiWindow* menu = ImGui::GetCurrentWindow()->RootWindow->RootWindowPopupTree;
            const ImVec2 minimum = menu->Pos;
            const ImVec2 maximum(menu->Pos.x + menu->Size.x, menu->Pos.y + menu->Size.y);
            const float appear = OverlayMenuTheme::AppearAnimation(ImHashStr("##ringSheet", 0, id), 18.0f);

            ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
            ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
            constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollWithMouse;
            const bool open = ImGui::BeginPopupEx(id, flags);
            ImGui::PopStyleVar(2);
            if (!open) return false;
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
                ImGui::CloseCurrentPopup();
                ImGui::EndPopup();
                return false;
            }

            const auto fit = [reach](const float at, const float low, const float high) { return high - low > reach * 2.0f ? std::clamp(at, low + reach, high - reach) : (low + high) * 0.5f; };
            sheet.draw = ImGui::GetWindowDrawList();
            sheet.center = Floor(ImVec2(fit(ring.x, minimum.x, maximum.x), fit(ring.y, minimum.y, maximum.y)));
            sheet.appear = appear;
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * appear);
            DimBehind(sheet, ImRect(minimum, maximum), reach);
            return true;
        }

        void EndRingSheet() {
            ImGui::PopStyleVar();
            ImGui::EndPopup();
        }

        // The options stand around the ring in the direction of their parts.
        // Returns true when another one was chosen.
        bool ChoiceSheet(const ImGuiID id, const char* label, const Segment* choices, const int count, int* selected, const ImVec2& ring) {
            const float fontSize = FontSize();
            const float option = std::round(fontSize * 2.8f);
            const float hub = std::round(fontSize * 3.9f);
            const float distance = std::round(fontSize * (count > 4 ? 9.6f : 8.7f));
            RingSheet sheet;
            if (!BeginRingSheet(id, ring, distance + option + fontSize, sheet)) return false;

            ImDrawList* draw = sheet.draw;
            const float thickness = fontSize * 0.28f;
            draw->AddCircleFilled(sheet.center, hub + thickness, Col(Palette::WindowBg), 64);
            DrawParts(draw, sheet.center, hub, thickness, fontSize * 0.35f, count, ChosenPart(id, *selected), *selected >= 0);
            CenteredLines(draw, ImGui::GetFont(), fontSize, sheet.center, hub * 1.45f, Col(Palette::Text), label);

            const int before = *selected;
            const float spread = OverlayMenuTheme::ReduceMotion() ? distance : distance * sheet.appear;
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            bool over = Distance(mouse, sheet.center) <= hub;
            for (int index = 0; index < count; ++index) {
                const Segment& choice = choices[index];
                const float angle = kTop + (static_cast<float>(index) + 0.5f) * kTau / static_cast<float>(count);
                const ImVec2 center = OnCircle(sheet.center, spread, angle);
                ImGui::SetCursorScreenPos(ImVec2(center.x - option, center.y - option));
                ImGui::PushID(index);
                const bool pressed = ImGui::InvisibleButton("##option", ImVec2(option * 2.0f, option * 2.0f));
                ImGui::PopID();
                const bool inside = Distance(mouse, center) <= option;
                const bool hovered = inside && ImGui::IsItemHovered();
                over = over || inside;
                const bool chosen = index == before;
                if (hovered && choice.enabled) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (hovered && choice.tooltip && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) Tooltip(choice.tooltip);
                draw->AddCircleFilled(center, option, chosen ? AccentColor() : Col(hovered && choice.enabled ? Palette::FillHover : Palette::Fill), 48);
                const ImU32 text = chosen ? OnAccentColor() : Col(choice.enabled ? Palette::Text : Palette::TextFaint);
                if (choice.label) CenteredLines(draw, chosen ? OverlayMenuTheme::StrongFont() : ImGui::GetFont(), fontSize, center, option * 1.7f, text, choice.label);
                if (!pressed || !inside || !choice.enabled) continue;
                *selected = index;
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) *selected = NextChoice(choices, count, before, -1);
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) *selected = NextChoice(choices, count, before, 1);
            if (*selected != before) UiFeedback::Play(UiFeedback::Sound::Click);
            const bool dismissed = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !over;
            if (dismissed || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) ImGui::CloseCurrentPopup();
            EndRingSheet();
            return *selected != before;
        }

        struct DialTurn {
            ImGuiID id = 0;
            bool onRing = false;
            float amount = 0.0f;
            // In screen pixels, as is the way that takes the amount from one
            // end to the other.
            ImVec2 pressedAt;
            float travel = 1.0f;
        };

        DialTurn g_dialTurn;

        // Turns the dial whose item was submitted last while it is held. On
        // the ring the pointer takes the arc's end along; inside it, dragging
        // up or right raises the amount and a click changes nothing.
        void TurnDial(const ImGuiID id, const ImVec2& center, const float radius, float* amount) {
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const bool activated = ImGui::IsItemActivated();
            const float distance = Distance(mouse, center);
            const float scale = ImGui::GetIO().DisplayFramebufferScale.x;
            ImVec2 pointer;
            const bool moved = UiScale::PointerMove(pointer);
            if (activated) g_dialTurn = {id, distance > radius * 0.72f, *amount, moved ? pointer : ImVec2(std::round(mouse.x * scale), std::round(mouse.y * scale)), FontSize() * 12.0f * scale};
            // The size's dial zooms the menu, itself included, under a
            // pointer that holds still.
            if (g_dialTurn.id != id || (!activated && !moved)) return;
            if (!g_dialTurn.onRing) {
                if (moved) *amount = Clamp01(g_dialTurn.amount + ((pointer.x - g_dialTurn.pressedAt.x) - (pointer.y - g_dialTurn.pressedAt.y)) / g_dialTurn.travel);
                return;
            }
            // Near the middle a small move would swing the arc right around.
            if (distance < radius * 0.25f) return;
            float angle = std::atan2(mouse.y - center.y, mouse.x - center.x) - kAmountStart;
            while (angle < 0.0f)
                angle += kTau;
            const float turned = angle <= kAmountSweep ? angle / kAmountSweep : angle < (kAmountSweep + kTau) * 0.5f ? 1.0f : 0.0f;
            // Crossing the open quarter keeps the end the arc is at.
            if (activated || std::fabs(turned - *amount) < 0.6f) *amount = turned;
        }

        bool AmountSheet(const ImGuiID id, const char* label, float* value, const float minimum, const float maximum, const SliderTextFn valueText, const ImVec2& ring) {
            const float fontSize = FontSize();
            const float radius = std::round(fontSize * 6.6f);
            const float thickness = std::round(fontSize * 0.62f);
            RingSheet sheet;
            if (!BeginRingSheet(id, ring, radius + fontSize * 1.5f, sheet)) return false;

            const float before = *value;
            float amount = AmountOf(before, minimum, maximum);
            const float reach = radius + thickness;
            ImGui::SetCursorScreenPos(ImVec2(sheet.center.x - reach, sheet.center.y - reach));
            ImGui::InvisibleButton("##dial", ImVec2(reach * 2.0f, reach * 2.0f));
            const bool over = Distance(ImGui::GetIO().MousePos, sheet.center) <= reach;
            if (ImGui::IsItemHovered() && over) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            const float held = amount;
            if (ImGui::IsItemActive()) TurnDial(id, sheet.center, radius, &amount);
            constexpr float kStep = 0.02f;
            float steps = ImGui::GetIO().MouseWheel;
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) || ImGui::IsKeyPressed(ImGuiKey_UpArrow)) steps += 1.0f;
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) || ImGui::IsKeyPressed(ImGuiKey_DownArrow)) steps -= 1.0f;
            if (steps != 0.0f) amount = Clamp01(amount + steps * kStep);
            if (amount != held) *value = minimum + (maximum - minimum) * amount;
            if (*value != before) UiFeedback::Play(UiFeedback::Sound::Slider);

            ImDrawList* draw = sheet.draw;
            draw->AddCircleFilled(sheet.center, reach, Col(Palette::WindowBg), 64);
            DrawAmount(draw, sheet.center, radius, thickness, amount);
            char text[64];
            valueText(*value, text, sizeof(text));
            ImFont* strong = OverlayMenuTheme::StrongFont();
            const float room = radius * 1.6f;
            const float size = std::floor((std::min)(fontSize * 2.0f, fontSize * room / (std::max)(1.0f, TextWidth(strong, fontSize, text))));
            CenteredText(draw, strong, size, sheet.center.x, std::floor(sheet.center.y - size * 0.72f), Col(Palette::Text), text);
            CenteredLines(draw, ImGui::GetFont(), SmallSize(), ImVec2(sheet.center.x, sheet.center.y + size * 0.42f + SmallSize()), radius * 1.4f, Col(Palette::TextMuted), label);

            const bool dismissed = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !over;
            if (dismissed || ImGui::IsKeyPressed(ImGuiKey_Enter, false)) ImGui::CloseCurrentPopup();
            EndRingSheet();
            return *value != before;
        }

        // ---- Small rings ----

        float RingDiameter() {
            return std::round(FontSize() * 0.53f) * 2.0f;
        }

        float RingRowHeight() {
            return std::round(FontSize() * 1.7f);
        }

        float RingGap() {
            return std::round(FontSize() * 0.53f);
        }

        constexpr float kRingThickness = 0.165f;

        void DrawSmallSwitch(ImDrawList* draw, const ImVec2& center, const float on, const bool hovered) {
            const float radius = RingDiameter() * 0.5f;
            const float line = (std::max)(1.5f, FontSize() * 0.12f);
            if (on < 1.0f) draw->AddCircle(center, radius - line * 0.5f - 0.5f, Col(hovered ? Palette::TextFaint : Palette::BorderStrong), 24, line);
            if (on > 0.0f) draw->AddCircleFilled(center, (radius - 0.5f) * (0.4f + 0.6f * on), ImGui::GetColorU32(ImGuiCol_SliderGrab, on), 24);
        }

        void DrawSmallChoice(ImDrawList* draw, const ImVec2& center, const int count, const float chosen, const bool lit) {
            const float thickness = FontSize() * kRingThickness;
            DrawParts(draw, center, (RingDiameter() - thickness) * 0.5f, thickness, FontSize() * 0.06f, count, chosen, lit);
        }

        void DrawSmallAmount(ImDrawList* draw, const ImVec2& center, const float amount) {
            const float thickness = FontSize() * kRingThickness;
            DrawAmount(draw, center, (RingDiameter() - thickness) * 0.5f, thickness, amount);
        }

        void RingTooltip(const char* help, const RingStatus* status) {
            const bool hasHelp = help && *help;
            const bool hasStatus = status && status->text && *status->text;
            if (!hasHelp && !hasStatus) return;
            BeginTooltip();
            ImGui::PushTextWrapPos(FontSize() * 24.0f);
            if (hasHelp) TooltipText(help);
            if (hasStatus) {
                if (hasHelp) ImGui::Dummy(ImVec2(0.0f, 2.0f));
                TooltipNote(status->tone, status->text);
                if (status->detail && *status->detail) {
                    ImGui::PushFont(nullptr, SmallSize());
                    ImGui::PushStyleColor(ImGuiCol_Text, Col(Palette::TextMuted));
                    ImGui::TextUnformatted(status->detail);
                    ImGui::PopStyleColor();
                    ImGui::PopFont();
                }
            }
            ImGui::PopTextWrapPos();
            EndTooltip();
        }

        // A small ring's row: the ring, its name, and the value it has, all
        // one hit target. A search result has the name already and shows the
        // ring with its value alone.
        struct RingRow {
            ImGuiID id = 0;
            ImVec2 center;
            ImVec2 label;
            ImVec2 value;
            float wrap = 0.0f;
            // Where a mark goes after the last word.
            ImVec2 end;
            bool named = true;
            bool pressed = false;
            bool hovered = false;
            bool held = false;
        };

        RingRow LayoutRing(const char* label, const char* value, const char* help) {
            RingRow row;
            row.named = !ShownInResult();
            const float fontSize = FontSize();
            const float lineHeight = RingRowHeight();
            const float valueGap = std::round(fontSize * 0.42f);
            const float indent = RingDiameter() + RingGap();
            const float width = (std::max)(1.0f, ImGui::GetContentRegionAvail().x);
            const float valueWidth = value && *value ? TextWidth(ImGui::GetFont(), fontSize, value) : 0.0f;
            const float labelWidth = row.named ? TextWidth(ImGui::GetFont(), fontSize, label) : 0.0f;
            const ImVec2 origin = Floor(ImGui::GetCursorScreenPos());
            row.wrap = (std::max)(1.0f, width - indent);

            // A name too long for its column wraps, and a value without room
            // beside it goes on a line of its own.
            float height = lineHeight;
            if (labelWidth > row.wrap) height += WrappedHeight(ImGui::GetFont(), fontSize, label, row.wrap) - fontSize;
            const float textTop = origin.y + std::floor((lineHeight - fontSize) * 0.5f);
            row.label = ImVec2(origin.x + indent, textTop);
            const float beside = labelWidth > 0.0f ? labelWidth + valueGap : 0.0f;
            const bool below = row.named && valueWidth > 0.0f && beside + valueWidth > row.wrap;
            row.value = below ? ImVec2(row.label.x, textTop + height - lineHeight + fontSize + 2.0f) : ImVec2(row.label.x + beside, textTop);
            if (below) height += fontSize + 2.0f;
            // Letters stand a little low in their line, and the ring with them.
            row.center = ImVec2(origin.x + RingDiameter() * 0.5f, textTop + std::round(fontSize * 0.55f));
            const float textEnd = valueWidth > 0.0f ? row.value.x + valueWidth : row.label.x + (std::min)(labelWidth, row.wrap);
            row.end = ImVec2(textEnd, (valueWidth > 0.0f ? row.value.y : textTop) + std::round(fontSize * 0.55f));

            g_row = {origin, width, height};
            RowText text;
            text.label = label;
            text.info = help;
            // Rings stand close, so a result shows no more of the line than the
            // ring and the text take, or the row above would show in it.
            const float lineInset = std::floor((lineHeight - fontSize * 1.2f) * 0.5f);
            SearchRow(text, ImVec2(origin.x, origin.y + lineInset), ImVec2(valueWidth > 0.0f ? indent + valueWidth : RingDiameter(), lineHeight - lineInset * 2.0f));
            row.id = ImGui::GetID("##ring");
            row.pressed = RowBehavior(row.id, &row.hovered, &row.held);
            return row;
        }

        // Draws the row's words over its ring, which the caller has drawn, and
        // its help while the pointer rests on it.
        void FinishRing(const RingRow& row, const char* label, const char* value, const bool on, const char* help, const RingStatus* status) {
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const float fontSize = FontSize();
            if (row.named) draw->AddText(ImGui::GetFont(), fontSize, row.label, Col(on || row.hovered ? Palette::Text : Palette::TextMuted), label, nullptr, row.wrap);
            if (value && *value) draw->AddText(ImGui::GetFont(), fontSize, row.value, AccentColor(), value);
            const ImVec2 mark(row.end.x + fontSize * 0.75f, row.end.y);
            if (status && row.named && (status->tone == Tone::Warning || status->tone == Tone::Danger)) {
                DrawToneIcon(draw, mark, std::round(fontSize * 0.4f), status->tone);
            } else if (status && row.named && status->pulse) {
                const float breathe = 0.35f + 0.65f * (0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 3.0f));
                draw->AddCircleFilled(mark, std::round(fontSize * 0.22f), ImGui::GetColorU32(ToneColor(status->tone), breathe), 16);
            }
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) RingTooltip(help, status);
            ImGui::RenderNavCursor(ImRect(g_row.origin, ImVec2(g_row.origin.x + g_row.width, g_row.origin.y + g_row.height)), row.id);
        }

        // Moves a choice for an arrow key a search result passed on.
        bool KeyedChoice(const Segment* choices, const int count, int* selected) {
            const int key = ResultKey(MenuSearch::ControlChoices);
            if (key != MenuSearch::KeyBack && key != MenuSearch::KeyForward) return false;
            const int next = NextChoice(choices, count, *selected, key == MenuSearch::KeyForward ? 1 : -1);
            if (next == *selected) return false;
            *selected = next;
            UiFeedback::Play(UiFeedback::Sound::Click);
            return true;
        }

        bool KeyedAmount(float* value, const float minimum, const float maximum) {
            const int key = ResultKey(MenuSearch::ControlSlider);
            if (key != MenuSearch::KeyBack && key != MenuSearch::KeyForward) return false;
            const float next = std::clamp(*value + (maximum - minimum) * (key == MenuSearch::KeyForward ? 0.02f : -0.02f), minimum, maximum);
            if (next == *value) return false;
            *value = next;
            UiFeedback::Play(UiFeedback::Sound::Slider);
            return true;
        }
    } // namespace

    void BeginRings(const char* title, const char* info) {
        NextGroup();
        ImGui::PushID(title);
        g_sectionTitle = title;
        if (title && *title) GroupTitle(title, 0.0f, info);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.0f));
    }

    void EndRings() {
        ImGui::PopStyleVar();
        g_sectionTitle = nullptr;
        ImGui::PopID();
        // Between groups in columns, the columns keep the distance.
        ImGui::Dummy(ImVec2(0.0f, OpenGroupColumns() ? 0.0f : (std::max)(0.0f, std::round(FontSize() * 0.9f) - ImGui::GetStyle().ItemSpacing.y)));
    }

    float RingIndent() {
        return RingDiameter() + RingGap();
    }

    void KeepLit(const ImVec2& minimum, const ImVec2& maximum) {
        g_lit = {ImRect(minimum, maximum), ImGui::GetFrameCount()};
        g_lit.area.ClipWithFull(ImGui::GetCurrentWindow()->ClipRect);
    }

    bool RingSwitch(const char* label, bool* value, const char* help, const RingStatus* status) {
        if (!label || !value) return false;
        ImGui::PushID(label);
        const RingRow row = LayoutRing(label, nullptr, help);
        const bool activated = ImGui::IsItemActivated();
        const bool keyed = SwitchKeyed(*value);
        const bool changed = row.pressed || keyed;
        if (activated || keyed) PlaySwitchSound(value);
        if (changed) *value = !*value;
        DrawSmallSwitch(ImGui::GetWindowDrawList(), row.center, OverlayMenuTheme::SmoothAnimation(row.id, *value ? 1.0f : 0.0f, 22.0f), row.hovered);
        FinishRing(row, label, nullptr, *value, help, status);
        ImGui::PopID();
        return changed;
    }

    bool RingChoice(const char* strId, const char* label, const Segment* choices, const int count, int* selected, const char* help, const RingStatus* status) {
        if (!strId || !label || !choices || count <= 0 || !selected) return false;
        ImGui::PushID(strId);
        const auto name = [&] { return *selected >= 0 && *selected < count ? choices[*selected].label : ""; };
        const RingRow row = LayoutRing(label, name(), help);
        bool changed = KeyedChoice(choices, count, selected);
        DrawSmallChoice(ImGui::GetWindowDrawList(), row.center, count, ChosenPart(row.id, *selected), *selected >= 0);
        FinishRing(row, label, name(), true, help, status);
        const ImGuiID sheet = ImGui::GetID("##choices");
        if (row.pressed) {
            UiFeedback::Play(UiFeedback::Sound::Click);
            ImGui::OpenPopupEx(sheet);
        }
        changed = ChoiceSheet(sheet, label, choices, count, selected, row.center) || changed;
        ImGui::PopID();
        return changed;
    }

    bool RingAmount(const char* strId, const char* label, float* value, const float minimum, const float maximum, const SliderTextFn valueText, const char* help, const RingStatus* status) {
        if (!strId || !label || !value || !valueText) return false;
        ImGui::PushID(strId);
        char text[64];
        valueText(*value, text, sizeof(text));
        const RingRow row = LayoutRing(label, text, help);
        bool changed = KeyedAmount(value, minimum, maximum);
        DrawSmallAmount(ImGui::GetWindowDrawList(), row.center, AmountOf(*value, minimum, maximum));
        FinishRing(row, label, text, true, help, status);
        const ImGuiID sheet = ImGui::GetID("##amount");
        if (row.pressed) {
            UiFeedback::Play(UiFeedback::Sound::Click);
            ImGui::OpenPopupEx(sheet);
        }
        changed = AmountSheet(sheet, label, value, minimum, maximum, valueText, row.center) || changed;
        ImGui::PopID();
        return changed;
    }

    bool RingButton(const char* strId, const char* label, const char* value, const int count, const int chosen, const char* help) {
        if (!strId || !label) return false;
        ImGui::PushID(strId);
        const RingRow row = LayoutRing(label, value, help);
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        DrawSmallChoice(ImGui::GetWindowDrawList(), row.center, count, ChosenPart(row.id, chosen), chosen >= 0);
        FinishRing(row, label, value, true, help, nullptr);
        ImGui::PopID();
        return row.pressed;
    }

    bool RingColor(const char* strId, const char* label, float* color, const bool alpha, const char* help) {
        if (!strId || !label || !color) return false;
        ImGui::PushID(strId);
        const RingRow row = LayoutRing(label, nullptr, help);
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float radius = RingDiameter() * 0.5f;
        draw->AddCircleFilled(row.center, radius - 1.5f, Col(ColorValue(color, alpha)), 24);
        draw->AddCircle(row.center, radius - 0.5f, Col(row.hovered ? Palette::Text : Palette::BorderStrong), 24, 1.0f);
        FinishRing(row, label, nullptr, true, help, nullptr);
        if (row.pressed) ImGui::OpenPopup("##picker");
        const bool changed = ColorPopup(color, alpha);
        ImGui::PopID();
        return changed;
    }

    bool RingKey(const char* strId, const char* label, int& value, const char* help, const HotkeyKind kind) {
        if (!strId || !label) return false;
        ImGui::PushID(strId);
        const bool named = !ShownInResult();
        const float capWidth = std::round(FontSize() * 6.2f);
        const float capHeight = ImGui::GetFrameHeight();
        const float between = std::round(FontSize() * 0.4f);
        const float indent = capWidth + std::round(FontSize() * 0.8f);
        const ImVec2 origin = Floor(ImGui::GetCursorScreenPos());
        const float width = (std::max)(1.0f, ImGui::GetContentRegionAvail().x);
        const float wrap = (std::max)(1.0f, width - indent);
        const float labelHeight = WrappedHeight(ImGui::GetFont(), FontSize(), label, wrap);
        const float height = (std::max)(capHeight, labelHeight) + between;

        g_row = {origin, width, height};
        RowText text;
        text.label = label;
        text.info = help;
        const ImVec2 cap(origin.x, origin.y + std::floor((height - capHeight) * 0.5f));
        SearchRow(text, cap, ImVec2(capWidth, capHeight));
        ImGui::SetCursorScreenPos(cap);
        g_hotkeyAction = label;
        const bool changed = HotkeyButton("##key", value, capWidth, kind);
        g_hotkeyAction = nullptr;
        // Level with the letters on the key, whose face ends above its edge.
        const float faceHeight = capHeight - kKeycapDepth;
        const float labelTop = labelHeight > capHeight ? origin.y : cap.y + std::floor((faceHeight - labelHeight) * 0.5f);
        if (named) ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), FontSize(), ImVec2(origin.x + indent, labelTop), Col(value == InputBinding::Unbound ? Palette::TextMuted : Palette::Text), label, nullptr, wrap);
        const ImRect bounds(origin, ImVec2(origin.x + width, origin.y + height));
        const bool pointed = ImGui::IsWindowHovered() && bounds.Contains(ImGui::GetIO().MousePos);
        if (help && *help && pointed) Tooltip(help);
        const float labelWidth = (std::min)(wrap, TextWidth(ImGui::GetFont(), FontSize(), label));
        KeyMap::Add(value, label, pointed, ImVec2(std::round(origin.x + indent + labelWidth + FontSize() * 0.7f), std::round(labelTop + FontSize() * 0.5f) + 1.0f));
        FinishRow();
        ImGui::PopID();
        return changed;
    }

    void RingFact(const char* label, const char* value, const char* help, const ImU32 valueColor) {
        if (!label) return;
        const char* text = value ? value : "";
        const float fontSize = FontSize();
        const float width = (std::max)(1.0f, ImGui::GetContentRegionAvail().x);
        const float labelWidth = (std::max)(std::round(fontSize * 6.6f), TextWidth(ImGui::GetFont(), fontSize, label) + std::round(fontSize * 0.42f));
        const bool below = labelWidth + TextWidth(ImGui::GetFont(), fontSize, text) > width;
        const ImVec2 origin = Floor(ImGui::GetCursorScreenPos());
        const float textTop = origin.y + std::floor((RingRowHeight() - fontSize) * 0.5f);
        const float valueHeight = below ? WrappedHeight(ImGui::GetFont(), fontSize, text, width) + 2.0f : 0.0f;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddText(ImGui::GetFont(), fontSize, ImVec2(origin.x, textTop), Col(Palette::TextMuted), label);
        draw->AddText(ImGui::GetFont(), fontSize, below ? ImVec2(origin.x, textTop + fontSize + 2.0f) : ImVec2(origin.x + labelWidth, textTop), Col(valueColor ? valueColor : Palette::Text), text, nullptr, below ? width : 0.0f);
        ImGui::Dummy(ImVec2(width, RingRowHeight() + valueHeight));
        if (help && *help && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) Tooltip(help);
    }

    // ---- Dials ----

    namespace {
        float DialRadius() {
            return std::round(FontSize() * 2.9f);
        }

        float DialThickness() {
            return FontSize() * 0.25f;
        }

        // The row dials are placed in while one is open.
        struct DialRow {
            bool open = false;
            ImVec2 origin;
            int perRow = 1;
            int count = 0;
            int placed = 0;
            float pitch = 0.0f;
        };

        DialRow g_dialRow;

        float DialHeight() {
            return DialRadius() * 2.0f + std::round(FontSize() * 0.5f) + FontSize() + std::round(FontSize() * 0.15f) + SmallSize();
        }

        float DialRowsHeight(const DialRow& row) {
            const int rows = (row.count + row.perRow - 1) / row.perRow;
            return DialHeight() * static_cast<float>(rows) + std::round(FontSize() * 0.8f) * static_cast<float>(rows - 1);
        }

        struct DialFace {
            ImGuiID id = 0;
            ImVec2 center;
            // Shrinks a little while pressed.
            float radius = 0.0f;
            bool pressed = false;
            bool hovered = false;
        };

        // The search finds a dial by `setting`, or not at all without one.
        DialFace LayoutDial(const char* setting, const char* help) {
            const ImVec2 size = DialSize();
            if (g_dialRow.open) {
                const int column = g_dialRow.placed % g_dialRow.perRow;
                const int line = g_dialRow.placed++ / g_dialRow.perRow;
                ImGui::SetCursorScreenPos(ImVec2(g_dialRow.origin.x + g_dialRow.pitch * static_cast<float>(column), g_dialRow.origin.y + (size.y + std::round(FontSize() * 0.8f)) * static_cast<float>(line)));
            }
            const ImVec2 origin = Floor(ImGui::GetCursorScreenPos());
            if (setting) {
                g_row = {origin, size.x, size.y};
                RowText text;
                text.label = setting;
                text.info = help;
                SearchRow(text, origin, size);
            }
            ImGui::SetCursorScreenPos(origin);
            DialFace face;
            face.id = ImGui::GetID("##dial");
            face.pressed = ImGui::InvisibleButton("##dial", size);
            face.hovered = ImGui::IsItemHovered();
            face.center = ImVec2(std::floor(origin.x + size.x * 0.5f), origin.y + DialRadius());
            face.radius = DialRadius() * OverlayMenuTheme::InteractionScale(face.id, ImGui::IsItemActive());
            if (face.hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            return face;
        }

        // The name and the value under a dial, and its help while the pointer
        // rests on it.
        void FinishDial(const DialFace& face, const char* label, const char* value, const bool on, const char* help) {
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const float y = face.center.y + DialRadius() + std::round(FontSize() * 0.5f);
            CenteredText(draw, ImGui::GetFont(), FontSize(), face.center.x, y, Col(on || face.hovered ? Palette::Text : Palette::TextMuted), label);
            if (value && *value) CenteredText(draw, ImGui::GetFont(), SmallSize(), face.center.x, y + FontSize() + std::round(FontSize() * 0.15f), Col(Palette::TextMuted), value);
            if (help && *help && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) Tooltip(help);
            ImGui::RenderNavCursor(ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()), face.id);
        }

        // The disc in a dial's middle, lit as far as `on`.
        void DrawDisc(const DialFace& face, const float share, const float on) {
            const ImU32 idle = face.hovered ? Palette::BoxHover : Palette::BoxBg;
            const ImU32 lit = face.hovered ? Lerp(AccentRaw(), IM_COL32(255, 255, 255, 255), 0.1f) : AccentRaw();
            ImGui::GetWindowDrawList()->AddCircleFilled(face.center, face.radius * share, Col(Lerp(idle, lit, on)), 64);
        }

        // A number as large as fits, and under it the unit a second line names.
        void DrawDialText(const DialFace& face, const char* text, const ImU32 color) {
            ImFont* strong = OverlayMenuTheme::StrongFont();
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const char* unit = std::strchr(text, '\n');
            const std::string number = unit ? std::string(text, unit) : std::string(text);
            const float room = face.radius * 1.36f;
            const float size = std::floor((std::min)(FontSize() * 1.25f, FontSize() * room / (std::max)(1.0f, TextWidth(strong, FontSize(), number.c_str()))));
            const float unitSize = std::round(FontSize() * 0.76f);
            const float height = unit ? size + unitSize : size;
            const float top = std::floor(face.center.y - height * 0.5f - 1.0f);
            CenteredText(draw, strong, size, face.center.x, top, color, number.c_str());
            if (unit) CenteredText(draw, ImGui::GetFont(), unitSize, face.center.x, top + size, ScaleAlpha(color, 0.75f), unit + 1);
        }

        constexpr float kSwitchDisc = 0.84f;
        constexpr float kRingedDisc = 0.77f;
        constexpr float kDialIcon = 0.72f;
    } // namespace

    ImVec2 DialSize() {
        return ImVec2(g_dialRow.open ? g_dialRow.pitch : std::round(FontSize() * 8.6f), DialHeight());
    }

    void BeginDials(const int count, const bool centered) {
        const float available = ImGui::GetContentRegionAvail().x;
        const float narrowest = std::round(FontSize() * 6.6f);
        DialRow& row = g_dialRow;
        row = {};
        row.open = true;
        row.origin = Floor(ImGui::GetCursorScreenPos());
        row.count = (std::max)(1, count);
        row.perRow = std::clamp(static_cast<int>(available / narrowest), 1, row.count);
        // A last row of one would look like a mistake.
        while (row.perRow > 2 && row.count > row.perRow && row.count % row.perRow == 1)
            --row.perRow;
        row.pitch = std::floor((std::min)(available / static_cast<float>(row.perRow), FontSize() * 8.6f));
        if (centered) row.origin.x += std::floor((available - row.pitch * static_cast<float>(row.perRow)) * 0.5f);
    }

    void EndDials() {
        const DialRow row = g_dialRow;
        g_dialRow = {};
        ImGui::SetCursorScreenPos(row.origin);
        ImGui::Dummy(ImVec2(row.pitch * static_cast<float>(row.perRow), DialRowsHeight(row)));
    }

    bool DialSwitch(const char* label, const TileIconFn icon, const int iconValue, bool* value, const char* help) {
        if (ShownInResult()) return RingSwitch(label, value, help);
        if (!label || !value) return false;
        ImGui::PushID(label);
        const DialFace face = LayoutDial(label, help);
        if (ImGui::IsItemActivated()) PlaySwitchSound(value);
        if (face.pressed) *value = !*value;
        const float on = OverlayMenuTheme::SmoothAnimation(face.id, *value ? 1.0f : 0.0f, 20.0f);
        DrawDisc(face, kSwitchDisc, on);
        if (icon) icon(ImGui::GetWindowDrawList(), face.center, std::round(FontSize() * kDialIcon), on > 0.5f ? OnAccentColor() : Col(Palette::TextFaint), iconValue);
        FinishDial(face, label, nullptr, *value, help);
        ImGui::PopID();
        return face.pressed;
    }

    bool DialChoice(const char* strId, const char* label, const TileIconFn icon, const Segment* choices, const int count, int* selected, const char* help) {
        if (ShownInResult()) return RingChoice(strId, label, choices, count, selected, help);
        if (!strId || !label || !choices || count <= 0 || !selected) return false;
        ImGui::PushID(strId);
        const DialFace face = LayoutDial(label, help);
        const float thickness = DialThickness();
        DrawDisc(face, kRingedDisc, 0.0f);
        DrawParts(ImGui::GetWindowDrawList(), face.center, face.radius - thickness * 0.5f, thickness, FontSize() * 0.36f, count, ChosenPart(face.id, *selected), *selected >= 0);
        const bool known = *selected >= 0 && *selected < count;
        if (icon && known) icon(ImGui::GetWindowDrawList(), face.center, std::round(FontSize() * kDialIcon), Col(Palette::Text), *selected);
        FinishDial(face, label, known ? choices[*selected].label : nullptr, true, help);
        const ImGuiID sheet = ImGui::GetID("##choices");
        if (face.pressed) {
            UiFeedback::Play(UiFeedback::Sound::Click);
            ImGui::OpenPopupEx(sheet);
        }
        const bool changed = ChoiceSheet(sheet, label, choices, count, selected, face.center);
        ImGui::PopID();
        return changed;
    }

    bool DialAmount(const char* strId, const char* label, float* value, const float minimum, const float maximum, const SliderTextFn valueText, const char* help) {
        if (ShownInResult()) return RingAmount(strId, label, value, minimum, maximum, valueText, help);
        if (!strId || !label || !value || !valueText) return false;
        ImGui::PushID(strId);
        DialFace face = LayoutDial(label, help);
        // Turning it is the feedback; a squash would move the ring from under
        // the pointer.
        face.radius = DialRadius();
        const float before = *value;
        const float held = AmountOf(before, minimum, maximum);
        float amount = held;
        if (ImGui::IsItemActive()) TurnDial(face.id, face.center, face.radius, &amount);
        if (amount != held) *value = minimum + (maximum - minimum) * amount;
        if (*value != before) UiFeedback::Play(UiFeedback::Sound::Slider);

        const float thickness = DialThickness();
        DrawDisc(face, kRingedDisc, 0.0f);
        DrawAmount(ImGui::GetWindowDrawList(), face.center, face.radius - thickness * 0.5f, thickness, amount);
        char text[64];
        valueText(*value, text, sizeof(text));
        DrawDialText(face, text, Col(Palette::Text));
        FinishDial(face, label, nullptr, true, ImGui::IsItemActive() ? nullptr : help);
        ImGui::PopID();
        return *value != before;
    }

    bool DialButton(const char* label, const TileIconFn icon, const int iconValue, const char* help, const bool enabled) {
        if (!label) return false;
        ImGui::PushID(label);
        if (!enabled) ImGui::BeginDisabled();
        const DialFace face = LayoutDial(label, help);
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        DrawDisc(face, kSwitchDisc, 0.0f);
        if (icon) icon(ImGui::GetWindowDrawList(), face.center, std::round(FontSize() * kDialIcon), Col(Palette::Text), iconValue);
        FinishDial(face, label, nullptr, true, help);
        if (!enabled) ImGui::EndDisabled();
        ImGui::PopID();
        return face.pressed;
    }

    bool DialOption(const char* strId, const char* title, const DialContent& content, const char* description, const bool selected) {
        if (!strId || !title) return false;
        ImGui::PushID(strId);
        const DialFace face = LayoutDial(nullptr, nullptr);
        if (ImGui::IsItemActivated() && !selected) UiFeedback::Play(UiFeedback::Sound::Click);

        const float thickness = DialThickness();
        const float on = OverlayMenuTheme::SmoothAnimation(face.id, selected ? 1.0f : 0.0f, 20.0f);
        const ImU32 color = on > 0.5f ? OnAccentColor() : Col(Palette::Text);
        if (content.color) {
            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->AddCircleFilled(face.center, face.radius * (kSwitchDisc + (kRingedDisc - kSwitchDisc) * on), Col(content.color), 64);
            if (on > 0.0f) draw->AddCircle(face.center, face.radius - thickness * 0.5f, ImGui::GetColorU32(content.color, on), 64, thickness);
        } else {
            DrawDisc(face, content.text ? kRingedDisc : kSwitchDisc, on);
        }
        if (content.text) {
            const float filled = OverlayMenuTheme::SlideAnimation(ImGui::GetID("##amount"), Clamp01(content.amount), 14.0f);
            DrawAmount(ImGui::GetWindowDrawList(), face.center, face.radius - thickness * 0.5f, thickness, filled);
            DrawDialText(face, content.text, color);
        } else if (content.icon) {
            content.icon(ImGui::GetWindowDrawList(), face.center, std::round(FontSize() * kDialIcon), color, content.iconValue);
        }
        FinishDial(face, title, content.detail, selected, description);
        ImGui::PopID();
        return face.pressed && !selected;
    }

    namespace {
        float RingWordGap() {
            return std::round(FontSize() * 1.35f);
        }

        float RingWordWidth(const char* label) {
            return RingIndent() + std::ceil(TextWidth(ImGui::GetFont(), FontSize(), label));
        }

        bool RingWord(const char* label, const bool on, const float height) {
            const ImVec2 origin = Floor(ImGui::GetCursorScreenPos());
            const ImGuiID id = ImGui::GetID("##word");
            const bool pressed = ImGui::InvisibleButton("##word", ImVec2(RingWordWidth(label), height));
            const bool hovered = ImGui::IsItemHovered();
            ImDrawList* draw = ImGui::GetWindowDrawList();
            const float textTop = origin.y + std::floor((height - FontSize()) * 0.5f);
            DrawSmallSwitch(draw, ImVec2(origin.x + RingDiameter() * 0.5f, textTop + std::round(FontSize() * 0.55f)), OverlayMenuTheme::SmoothAnimation(id, on ? 1.0f : 0.0f, 22.0f), hovered);
            draw->AddText(ImGui::GetFont(), FontSize(), ImVec2(origin.x + RingIndent(), textTop), Col(on || hovered ? Palette::Text : Palette::TextMuted), label);
            ImGui::RenderNavCursor(ImRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax()), id);
            return pressed;
        }
    } // namespace

    float RingWordsWidth(const char* const* labels, const int count) {
        float width = 0.0f;
        for (int index = 0; index < count; ++index)
            width += RingWordWidth(labels[index]) + (index > 0 ? RingWordGap() : 0.0f);
        return width;
    }

    bool RingWords(const char* strId, const char* const* labels, const int count, int* selected, const float height) {
        if (!strId || !labels || !selected) return false;
        ImGui::PushID(strId);
        bool changed = false;
        for (int index = 0; index < count; ++index) {
            if (index > 0) ImGui::SameLine(0.0f, RingWordGap());
            ImGui::PushID(index);
            const bool pressed = RingWord(labels[index], index == *selected, height > 0.0f ? height : RingRowHeight());
            if (ImGui::IsItemHovered() && index != *selected) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (pressed && index != *selected) {
                *selected = index;
                changed = true;
                UiFeedback::Play(UiFeedback::Sound::Click);
            }
            ImGui::PopID();
        }
        ImGui::PopID();
        return changed;
    }

    float WordSwitchWidth(const char* label) {
        return label ? RingWordWidth(label) : 0.0f;
    }

    bool WordSwitch(const char* label, bool* value, const char* help) {
        if (!label || !value) return false;
        ImGui::PushID(label);
        const bool pressed = RingWord(label, *value, ImGui::GetFrameHeight());
        const bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (hovered && help) Tooltip(help);
        if (!pressed) return false;
        *value = !*value;
        UiFeedback::Play(UiFeedback::Sound::Click);
        return true;
    }

    // ---- Shares ----

    namespace {
        float ShareTotal(const RingShare* shares, const int count) {
            float total = 0.0f;
            for (int index = 0; index < count; ++index)
                total += (std::max)(0.0f, shares[index].amount);
            return total;
        }
    } // namespace

    void DrawRingShares(ImDrawList* draw, const ImVec2& center, const float radius, const float thickness, const RingShare* shares, const int count, const int lit) {
        const float total = ShareTotal(shares, count);
        if (total <= 0.0f) return;
        const float gap = count > 1 ? 3.0f / radius : 0.0f;
        float from = kTop;
        for (int index = 0; index < count; ++index) {
            const float to = from + (std::max)(0.0f, shares[index].amount) / total * kTau;
            // The thinnest share still shows.
            draw->PathArcTo(center, radius, from + gap * 0.5f, (std::max)(from + gap * 0.5f + 0.01f, to - gap * 0.5f));
            draw->PathStroke(ImGui::GetColorU32(shares[index].color, lit >= 0 && lit != index ? 0.3f : 1.0f), ImDrawFlags_None, thickness);
            from = to;
        }
    }

    int RingShareAt(const ImVec2& point, const ImVec2& center, const float radius, const float thickness, const RingShare* shares, const int count) {
        const float total = ShareTotal(shares, count);
        if (total <= 0.0f || std::fabs(Distance(point, center) - radius) > thickness * 0.5f + 2.0f) return -1;
        float angle = std::atan2(point.y - center.y, point.x - center.x) - kTop;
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

        // The bar's length is the share of the content in view; it can be
        // dragged, and a click beside it jumps there.
        const float trackTop = position.y + 8.0f;
        const float trackBottom = position.y + size.y - (std::max)(8.0f, bottomInset);
        const float trackHeight = (std::max)(1.0f, trackBottom - trackTop);
        const float viewHeight = (std::max)(1.0f, size.y - bottomInset);
        const float thumbHeight = std::clamp(trackHeight * viewHeight / (viewHeight + scrollMax), (std::min)(32.0f, trackHeight), trackHeight);
        const float travel = trackHeight - thumbHeight;
        const float thumbTop = trackTop + travel * Clamp01(scrollY / scrollMax);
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

        // Always shown while there is more to see; it widens under the
        // pointer.
        const float barWidth = OverlayMenuTheme::SmoothAnimation(id, hovered || held ? 8.0f : 5.0f, 18.0f);
        if (hovered || held) draw->AddRectFilled(ImVec2(right - barWidth, trackTop), ImVec2(right, trackBottom), ImGui::GetColorU32(IM_COL32(255, 255, 255, 255), 0.06f), barWidth * 0.5f);
        draw->AddRectFilled(ImVec2(right - barWidth, thumbTop), ImVec2(right, thumbTop + thumbHeight), ImGui::GetColorU32(IM_COL32(255, 255, 255, 255), held ? 0.55f : (hovered ? 0.42f : 0.28f)), barWidth * 0.5f);
        draw->PopClipRect();
        ImGui::EndChild();
        window->DC.CursorMaxPos = contentMax;
        window->DC.IdealMaxPos = idealMax;
    }

    void PrepareSmoothScroll(const char* childId) {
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
            scroll.target = std::clamp(scroll.target + window->ScrollTarget.y - window->Scroll.y, 0.0f, window->ScrollMax.y);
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
