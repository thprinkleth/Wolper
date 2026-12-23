#pragma once

#include <cstddef>

#include "ext/imgui/imgui.h"

// Every menu page is built from these pieces; docs/overlay-ui.md describes
// how they fit together. A page is a PageHeader, which stands in the menu's
// toolbar, and under it what the page is about, on one grid: large dials for
// the few settings that matter most and groups of small rings for the rest.
namespace UiWidgets {
    enum class Tone {
        Neutral,
        Accent,
        Success,
        Warning,
        Danger,
        Info,
    };

    enum class ButtonKind {
        Secondary,
        Primary,
        Danger,
    };

    enum class Icon {
        Edit,
        Delete,
        Close,
        Undo,
        Redo,
    };

    enum class HotkeyKind {
        Feature,
        MenuToggle,
    };

    ImU32 ToneColor(Tone tone);

    // Every page opens with a PageHeader. It stands in the menu's toolbar, so
    // it stays while the page scrolls: the product's master switch as a ring
    // where it has one, the title, and the page's views as words, or as a
    // menu where they don't fit. Returns true when the switch was flipped or
    // another view chosen. `help` shows over the switch.
    bool PageHeader(const char* title, bool* enabled = nullptr, const char* help = nullptr, bool canToggle = true);
    bool PageHeader(const char* title, const char* const* views, int viewCount, int* view, bool* enabled = nullptr, const char* help = nullptr, bool canToggle = true);
    // A line sets a group of views apart, such as those of one match from
    // those of all. A view with nothing to show yet greys out.
    struct HeaderView {
        const char* label = nullptr;
        bool startsGroup = false;
        bool enabled = true;
    };
    bool PageHeader(const char* title, const HeaderView* views, int viewCount, int* view, bool* enabled = nullptr, const char* help = nullptr, bool canToggle = true);
    // Where the header starts in the toolbar, from the menu window's left
    // edge. The menu sets it in its own window before it draws a page.
    void SetToolbarLeft(float left);

    // ---- The page's grid ------------------------------------------------
    // How tall content that starts here can be for the page to end above the
    // dock without scrolling.
    float PageRoom();
    // The columns a page of this width has, at most `most`.
    struct Grid {
        int columns = 1;
        float column = 0.0f;
        float gap = 0.0f;
        // The width of `count` columns side by side.
        float Span(int count) const {
            return column * static_cast<float>(count) + gap * static_cast<float>(count - 1);
        }
    };
    // A column is at least `narrowest` wide, or as wide as settings with long
    // names need for zero.
    Grid PageGrid(int most = 4, float narrowest = 0.0f);
    // Lays out what comes between them in `width` from `position` on, as if
    // the page were that narrow. EndRegion puts the cursor back where it was
    // and returns the content's bottom edge on screen.
    void BeginRegion(const ImVec2& position, float width);
    float EndRegion();
    // Between them every BeginRings group goes whole into the grid's column
    // that is shortest so far, so groups of different lengths leave no holes.
    // Groups other modules draw in the same window find their place too.
    void BeginGroups(int most = 4, float narrowest = 0.0f);
    void EndGroups();

    // Between them controls take `color` in the accent's place and the titles
    // of ring groups take it too, on a page or in a group whose colour says
    // something, such as the profile it is set to.
    void PushAccent(ImU32 color);
    void PopAccent();

    // The menu's search reads every page's settings and opens the page and
    // view a chosen one is on, which it knows from PageHeader. True while a
    // page is drawn out of sight only for that, when it can leave out
    // everything but its settings.
    bool ReadingForSearch();
    // True while a chosen result is in the group with this title, for a page
    // that shows one group of several at a time to open that one. Such a page
    // draws all of them while it is read.
    bool SearchWants(const char* section);
    // Puts back a view that was shown only to be read. ProductUiSupport calls
    // it as a page ends.
    void EndSearchRead();

    // Small title over a group of controls that are not rings.
    void SubHeader(const char* text);
    // The same title on a line as tall as a small button. With `actionsWidth`
    // it leaves the cursor where small buttons that wide end the line.
    void TitleLine(const char* text, float actionsWidth = 0.0f);
    float TitleLineHeight();
    // Wrapped secondary text.
    void Caption(const char* text);
    // A small "?" that shows `description` on hover, for text-only lines that
    // have no row to carry an explanation.
    void HelpMarker(const char* description);
    // Put the content of a custom tooltip between BeginTooltip and EndTooltip.
    void Tooltip(const char* text);
    // Formats a tooltip with a short coloured note line underneath into
    // `buffer`, for Tooltip and everything that takes a `help` text.
    const char* FormatTooltipNote(char* buffer, std::size_t size, const char* text, Tone tone, const char* note);
    void BeginTooltip();
    void EndTooltip();

    // A status: a tone dot, the text, and an optional muted detail. Set
    // `pulse` only while work is in progress.
    void StatusLine(Tone tone, const char* text, const char* detail = nullptr, bool pulse = false);
    // A warning or a locked state above the content it is about: a tone icon,
    // a title and a wrapped body.
    void Notice(Tone tone, const char* title, const char* body);
    // What a page or a list says while it has nothing to show, in the middle
    // of `size`; zero takes the width and the page's height that are left.
    // Returns true when its button, where it has one, is clicked.
    bool EmptyState(const char* title, const char* body, const char* action = nullptr, const ImVec2& size = ImVec2(0.0f, 0.0f));

    // One material for every panel floating over the game: the window surface
    // at `opacity` with a hairline edge. Push before the panel's Begin and pop
    // after its End. With an `appearId` the panel fades in each time it shows
    // up after being hidden.
    void PushHudStyle(const char* appearId, float opacity, const ImVec2& padding);
    void PopHudStyle();
    // Soft shadow under a surface that floats over others, such as the menu
    // or a sheet. Draw it before the surface; `strength` is the darkest
    // opacity near the edge.
    void DrawShadow(ImDrawList* draw, const ImVec2& minimum, const ImVec2& maximum, float rounding, float strength);

    bool Button(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f), ButtonKind kind = ButtonKind::Secondary);
    bool SmallButton(const char* label);
    // Width of a button with this label at its natural size, for lining
    // buttons up against the right edge.
    float SmallButtonWidth(const char* label);
    float ButtonWidth(const char* label, ButtonKind kind = ButtonKind::Secondary);
    // A small button that says "Copied" for a moment once it was pressed.
    bool CopyButton(const char* label);
    float CopyButtonWidth(const char* label);
    bool IconButton(const char* strId, Icon icon, const char* tooltip = nullptr, ButtonKind kind = ButtonKind::Secondary);
    // An icon button's glyph alone, as large as in a button `size` wide.
    void DrawIcon(ImDrawList* draw, Icon icon, const ImVec2& center, float size, ImU32 color);
    // An icon button for an action that can't be undone, in place of asking: it fires once held for `seconds`,
    // filling with the danger colour from its foot as it is held and emptying again if let go early.
    bool HoldButton(const char* strId, Icon icon, float seconds, const char* tooltip = nullptr);
    bool IsHotkeyRebinding();

    bool TextField(const char* strId, const char* hint, char* buffer, std::size_t size, ImGuiInputTextFlags flags = 0, float width = -1.0f);
    // Text field with a magnifier glyph and an inline clear button.
    bool SearchField(const char* strId, const char* hint, char* buffer, std::size_t size, float width = -1.0f);

    struct Segment {
        const char* label = nullptr;
        const char* badge = nullptr;
        bool enabled = true;
        const char* tooltip = nullptr;
    };

    // Segmented choice between a few options. A negative width fills the
    // row, zero uses the natural width; an out-of-range selection highlights
    // nothing.
    bool Segmented(const char* strId, const Segment* segments, int count, int* selected, float width = -1.0f, float height = 0.0f);
    bool Segmented(const char* strId, const char* const* labels, int count, int* selected, float width = -1.0f, float height = 0.0f);
    // Natural width of a segmented control, for rows that place one themselves.
    float SegmentedWidth(const Segment* segments, int count);

    using TileIconFn = void (*)(ImDrawList* draw, ImVec2 center, float size, ImU32 color, int value);
    // Selectable tile. With an icon the label becomes the tooltip.
    bool ChoiceTile(const char* strId, const char* label, bool selected, const ImVec2& size, TileIconFn icon = nullptr, int iconValue = 0);

    // A name on the left with its `help` behind a "?", and on the right a
    // field or another control of `controlWidth`, for a sheet that asks for
    // something. Draw exactly that control between them. Settings on a page
    // are rings.
    void BeginRow(const char* label, const char* help, float controlWidth);
    void EndRow();

    // ---- Rings ---------------------------------------------------------
    // A setting as a ring whose shape says what it is: a disc filled while a
    // switch is on, a ring with a part for each choice, or an arc as long as
    // an amount. Small rings stand in columns with their name beside them;
    // dials, with an icon or a number, are for the few settings a page is
    // about. A choice opens its options around the ring, and a small amount
    // opens as a dial to turn. The help shows on hover.

    // What a setting is doing right now, for one that can fail or takes a
    // moment. It shows under the help, and a warning or work in progress as a
    // mark after the name as well.
    struct RingStatus {
        Tone tone = Tone::Neutral;
        const char* text = nullptr;
        const char* detail = nullptr;
        bool pulse = false;
    };

    // Writes the text an amount shows for `value`.
    using SliderTextFn = void (*)(float value, char* buffer, std::size_t size);

    // The small rings between them stand under `title`.
    void BeginRings(const char* title, const char* info = nullptr);
    void EndRings();
    bool RingSwitch(const char* label, bool* value, const char* help = nullptr, const RingStatus* status = nullptr);
    bool RingChoice(const char* strId, const char* label, const Segment* choices, int count, int* selected, const char* help = nullptr, const RingStatus* status = nullptr);
    bool RingAmount(const char* strId, const char* label, float* value, float minimum, float maximum, SliderTextFn valueText, const char* help = nullptr, const RingStatus* status = nullptr);
    // A choice with a picker of its own: `chosen` of `count` parts is lit, or
    // none for -1. Returns true when clicked, to open the picker.
    bool RingButton(const char* strId, const char* label, const char* value, int count, int chosen, const char* help = nullptr);
    // A disc in the colour itself, which opens a picker.
    bool RingColor(const char* strId, const char* label, float* color, bool alpha, const char* help = nullptr);
    // A key and what it does. The keycaps of a group are one width, so the
    // names after them line up.
    bool RingKey(const char* strId, const char* label, int& value, const char* help = nullptr, HotkeyKind kind = HotkeyKind::Feature);
    // Something to read among rings, not to set: a muted name and its value,
    // in one column with those of the facts around it as long as the name is
    // no longer than about 16 letters.
    void RingFact(const char* label, const char* value, const char* help = nullptr, ImU32 valueColor = 0);
    // How far in the rings that depend on the one above them stand.
    float RingIndent();
    // What a ring opens dims the page behind it. A picture of what the rings
    // change stays lit up to where that stands: name its place each frame
    // before drawing them.
    void KeepLit(const ImVec2& minimum, const ImVec2& maximum);

    // The dials between them stand side by side, spread over the width that
    // is left as far as they reach well, and in more rows where `count` of
    // them don't fit. They start at the left unless `centered`.
    void BeginDials(int count, bool centered = false);
    void EndDials();
    // The room one dial takes, which is the same for all of a row.
    ImVec2 DialSize();
    bool DialSwitch(const char* label, TileIconFn icon, int iconValue, bool* value, const char* help = nullptr);
    // `icon` draws the chosen option, named by its index.
    bool DialChoice(const char* strId, const char* label, TileIconFn icon, const Segment* choices, int count, int* selected, const char* help = nullptr);
    bool DialAmount(const char* strId, const char* label, float* value, float minimum, float maximum, SliderTextFn valueText, const char* help = nullptr);
    // Returns true when clicked. Keeps its place and greys out while disabled.
    bool DialButton(const char* label, TileIconFn icon, int iconValue, const char* help = nullptr, bool enabled = true);
    // What stands in a dial that is one of a few exclusive choices: a number
    // with its unit on a second line, or an icon where there is none, inside
    // an arc filled to `amount` from 0 to 1. A dial for a colour is a disc in
    // that colour instead. The detail goes under the title.
    struct DialContent {
        const char* text = nullptr;
        float amount = 0.0f;
        TileIconFn icon = nullptr;
        int iconValue = 0;
        const char* detail = nullptr;
        ImU32 color = 0;
    };
    // The description shows on hover. Returns true when chosen while not
    // selected.
    bool DialOption(const char* strId, const char* title, const DialContent& content, const char* description, bool selected);

    // A choice of one from a few words side by side, each with a small ring.
    // They are as tall as a ring's row unless `height` says otherwise.
    bool RingWords(const char* strId, const char* const* labels, int count, int* selected, float height = 0.0f);
    float RingWordsWidth(const char* const* labels, int count);
    // One such word that is on or off by itself, as tall as a button, for a
    // line of tools over a table. Settings on a page are RingSwitch.
    bool WordSwitch(const char* label, bool* value, const char* help = nullptr);
    float WordSwitchWidth(const char* label);

    // A whole as a ring split into parts, clockwise from the top. `lit` is
    // the part that stands out, or -1 for none.
    struct RingShare {
        float amount = 0.0f;
        ImU32 color = 0;
    };
    void DrawRingShares(ImDrawList* draw, const ImVec2& center, float radius, float thickness, const RingShare* shares, int count, int lit = -1);
    // The part of that ring under `point`, or -1.
    int RingShareAt(const ImVec2& point, const ImVec2& center, float radius, float thickness, const RingShare* shares, int count);

    // Shows what is left to scroll in the current scrolling window: a slim
    // bar along its right edge, which can be dragged, and fades at the edges
    // where more content waits. Call it last in the window. `bottomInset` is
    // the height of chrome floating over the window's bottom, such as the
    // dock; `background` is the colour behind the window, the page by
    // default.
    void ScrollAffordance(float bottomInset = 0.0f, ImU32 background = 0);
    // Wheel scrolling in a child window glides to where the ticks add up
    // instead of jumping. Call PrepareSmoothScroll with the child's id right
    // before its BeginChild and FinishSmoothScroll right after it. Other
    // scroll changes, such as SetScrollY, still land at once.
    void PrepareSmoothScroll(const char* childId);
    void FinishSmoothScroll();
} // namespace UiWidgets
