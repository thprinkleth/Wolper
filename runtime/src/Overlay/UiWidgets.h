#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "ext/imgui/imgui.h"

struct ImGuiWindow;

// Every menu page is built from these pieces; docs/overlay-ui.md describes
// how they fit together. A page is a PageHeader followed by sections: rounded
// lists of rows, each row a label, an optional "?" that explains it, and one
// control on the right.
namespace UiWidgets {
    inline constexpr float kHotkeyButtonWidth = 150.0f;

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
        Copy,
        Check,
    };

    // Where a key works, so that two actions on one key are only told apart where both would answer to it.
    enum class HotkeyKind {
        // In a match, with the menu closed.
        Feature,
        // Everywhere: it opens and closes the menu.
        MenuToggle,
        // On every page of the menu.
        Menu,
        // Only where the product shows something of its own, such as its page or an editor.
        Page,
    };

    ImU32 ToneColor(Tone tone);

    // Page scaffolding. Every product tab opens with a PageHeader: a large
    // title, a sentence about the page, and on the right either the product's
    // master switch or a choice between the page's views.
    bool PageHeader(const char* title, const char* subtitle, bool* enabled = nullptr, const char* enabledHelp = nullptr, bool canToggle = true);
    // Returns true when a different view is chosen. Once the header scrolls
    // away, the toolbar title names the view and opens a menu of the views;
    // a view chosen there keeps the page scrolled so the menu stays.
    bool PageHeader(const char* title, const char* subtitle, const char* const* views, int viewCount, int* view);
    // The menu's search reads every page's rows and opens the page and view a
    // chosen one is on. PageHeader tells it a page's views. A page that
    // switches views another way names them here before it draws them; true
    // when the view was changed for a chosen result.
    bool SearchViews(const char* const* names, int count, int* view);
    // True while a page is drawn out of sight only for the search to read
    // its rows, when a page can leave out everything but its settings.
    bool ReadingForSearch();
    // Puts back a view that was shown only to be read. ProductUiSupport calls
    // it as a page ends.
    void EndSearchRead();
    // How far the toolbar title has faded in at a page scroll.
    float ToolbarTitleReveal(float scroll);
    // True when the current page drew its own toolbar title this frame, so
    // the menu leaves out the page name. The menu calls it once per frame
    // after the page, and it clears the mark.
    bool TakeToolbarTitle();

    // A section is a rounded list. Rows inside it are separated by hairlines;
    // the optional title is the list's first line, with an optional "?" that
    // shows `info`, and the optional footer, for a note every player needs,
    // sits below the list. Titles are sentence case.
    void BeginSection(const char* title = nullptr, const char* info = nullptr);
    void EndSection(const char* footer = nullptr);
    // Free-form content inside a section, such as a picker or a preview, with
    // the row padding and dividers around it.
    void BeginBlock();
    void EndBlock();
    // A section title for content that is not a list.
    void SectionHeader(const char* text, const char* info = nullptr);
    // Small title for a group of controls inside a block or card.
    void SubHeader(const char* text);
    // Wrapped secondary text. Inside a section it becomes a row of its own.
    void Caption(const char* text);

    struct Fact {
        std::string text;
        ImU32 color = 0;
        bool strong = false;
    };
    // Facts beside each other on one line of text, `scale` times the body size. The room between them and a tone of
    // its own for each tell them apart, never a character. Empty ones are left out, and what runs past `width` is cut.
    void FactLine(const ImVec2& position, float width, const std::vector<Fact>& facts, float scale = 1.0f);
    float FactLineWidth(const std::vector<Fact>& facts, float scale = 1.0f);

    // A small "?" that shows `description` on hover, for text-only lines that
    // have no row to carry an explanation.
    void HelpMarker(const char* description);
    // Put the content of a custom tooltip between BeginTooltip and EndTooltip.
    void Tooltip(const char* text);
    // Formats a tooltip with a short coloured note line underneath into
    // `buffer` for Tooltip, SwitchRow, SegmentedRow, and similar helpers.
    const char* FormatTooltipNote(char* buffer, std::size_t size, const char* text, Tone tone, const char* note);
    void BeginTooltip();
    void EndTooltip();
    // Closes the pop-up opened last, a sheet excepted: those close themselves.
    // Returns whether there was one.
    bool ClosePopup();

    // A status: a tone dot, the text, and an optional muted detail. Inside a
    // section it is a row. Set `pulse` only while work is in progress.
    void StatusLine(Tone tone, const char* text, const char* detail = nullptr, bool pulse = false);
    // Banner for empty, locked, and warning states: a tone icon, a title, and
    // a wrapped body on a faintly tinted surface.
    void Notice(Tone tone, const char* title, const char* body);
    // Rounded surface in the list material for content that is not rows. A
    // zero height grows with the content; a non-zero accent tints it.
    bool BeginCard(const char* id, const ImVec2& size = ImVec2(0.0f, 0.0f), ImU32 accent = 0, ImGuiWindowFlags flags = 0);
    void EndCard();

    // Side-by-side columns when the page is wide enough for each to be at
    // least `minimumColumnWidth`, stacked otherwise. Returns true for columns.
    bool BeginColumns(const char* id, int count, float minimumColumnWidth);
    void NextColumn();
    void EndColumns();

    // How tall content that starts at the cursor can be for the page to end
    // above the dock without scrolling.
    float PageRoom();
    // Lays out what is drawn while it exists in `width` from `position` on,
    // as if the page were that narrow, and leaves the cursor at `position`.
    class Region {
    public:
        Region(ImVec2 position, float width);
        ~Region();
        Region(const Region&) = delete;
        Region& operator=(const Region&) = delete;

        // Where what is drawn so far ends on screen.
        float Bottom() const;

    private:
        ImGuiWindow* m_window;
        ImVec2 m_position;
        float m_indent;
        float m_contentRight;
        float m_workRight;
    };
    // While it exists, every slider, segmented control and key stands under its
    // label and fills the width, for settings in columns rather than in lists.
    class StackedRows {
    public:
        StackedRows();
        ~StackedRows();
        StackedRows(const StackedRows&) = delete;
        StackedRows& operator=(const StackedRows&) = delete;
    };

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

    bool ToggleSwitch(const char* strId, bool* value);
    bool Button(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f), ButtonKind kind = ButtonKind::Secondary);
    bool SmallButton(const char* label);
    // Width of a Button with this label at its natural size, for lining
    // buttons up against the right edge.
    float ButtonWidth(const char* label, ButtonKind kind = ButtonKind::Secondary);
    ImVec2 SmallButtonSize(const char* label);
    bool IconButton(const char* strId, Icon icon, const char* tooltip = nullptr, ButtonKind kind = ButtonKind::Secondary);
    // An icon button's glyph alone, as large as in a button `size` wide.
    void DrawIcon(ImDrawList* draw, Icon icon, const ImVec2& center, float size, ImU32 color);
    // A button for an action that can't be undone, in place of asking: it fires once held for `seconds`, filling
    // with the danger colour from its foot as it is held and emptying again if let go early. The one with a label is as
    // wide as a Button with it.
    bool HoldButton(const char* strId, Icon icon, float seconds, const char* tooltip = nullptr);
    bool HoldButton(const char* label, float seconds, const char* tooltip = nullptr);
    // A keycap that shows the bound key; click it, then press a key or a combination.
    bool HotkeyButton(const char* strId, int& value, float width = kHotkeyButtonWidth, HotkeyKind kind = HotkeyKind::Feature);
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
    // Tile among choices that starts an action instead of picking a value.
    bool ActionTile(const char* strId, const char* label, bool selected, const ImVec2& size);
    // A larger tile among a few exclusive choices: an optional icon above a
    // title and an optional `detail` line for data such as an estimate. The
    // `description` shows on hover. A zero height fits the content. Returns
    // true when chosen while not selected.
    bool ChoiceCard(const char* strId, const char* title, const char* detail, const char* description, bool selected, const ImVec2& size, TileIconFn icon = nullptr, int iconValue = 0);
    // A ChoiceCard that turns a setting on and off, shown selected while on.
    bool ToggleCard(const char* strId, const char* title, const char* detail, bool* value, const ImVec2& size, TileIconFn icon = nullptr, int iconValue = 0);

    // Rows: the label on the left, the control on the right. A `help` text
    // shows behind a "?" after the label; leave it out when the label says
    // enough. A switch row toggles from anywhere on the row but its "?".
    // After a row, IsItemActive and the like describe its control.
    bool SwitchRow(const char* label, bool* value, const char* help = nullptr);
    // A disabled button keeps its place and greys out.
    bool ButtonRow(const char* label, const char* buttonLabel, const char* help = nullptr, bool enabled = true);
    bool SliderRow(const char* strId, const char* label, float* value, float minimum, float maximum, const char* valueFormat, const char* help = nullptr);
    // Writes the text a slider shows for `value`.
    using SliderTextFn = void (*)(float value, char* buffer, std::size_t size);
    // Shows 0.5 as "50%".
    void PercentText(float value, char* buffer, std::size_t size);
    bool SliderRow(const char* strId, const char* label, float* value, float minimum, float maximum, SliderTextFn valueText, const char* help = nullptr);
    bool SegmentedRow(const char* strId, const char* label, const char* const* labels, int count, int* selected, const char* help = nullptr);
    bool SegmentedRow(const char* strId, const char* label, const Segment* segments, int count, int* selected, const char* help = nullptr);
    bool KeybindRow(const char* label, const char* strId, int& value, const char* help = nullptr, HotkeyKind kind = HotkeyKind::Feature);
    // A few alike actions with their keys side by side, such as the players of a team. Pointing at a key says what it does.
    struct KeySlot {
        const char* action = nullptr;
        int* value = nullptr;
    };
    bool KeybindsRow(const char* label, const char* strId, const KeySlot* slots, int count, HotkeyKind kind = HotkeyKind::Feature);
    bool ColorRow(const char* strId, const char* label, float* color, bool alpha, const char* help = nullptr);
    // Read-only row: a label and a muted value.
    void ValueRow(const char* label, const char* value, const char* help = nullptr, ImU32 valueColor = 0);
    // A row that is itself the button, with its label in the accent colour
    // (or the danger colour). Returns true when clicked.
    bool ActionRow(const char* label, const char* help = nullptr, ButtonKind kind = ButtonKind::Primary);
    // A row with a custom control: draws the label and its "?", then
    // leaves the cursor where a control of `controlWidth` by `controlHeight`
    // belongs. Draw exactly that control, then call EndRow. A `dot` colour
    // puts an identity dot before the label. A `detail` shows under the
    // label, for data such as an account name rather than an explanation.
    void BeginRow(const char* label, const char* help, float controlWidth, float controlHeight = 0.0f, ImU32 dot = 0, const char* detail = nullptr);
    void EndRow();

    // A whole as a ring split into parts, clockwise from the top. `radius` is
    // that of the ring's middle line; `lit` is the part that stands out, or
    // -1 for none.
    struct RingShare {
        float amount = 0.0f;
        ImU32 color = 0;
        // How much of the amount is not certain, drawn faint at the part's end.
        float unsure = 0.0f;
    };
    void DrawRingShares(ImDrawList* draw, const ImVec2& center, float radius, float thickness, const RingShare* shares, int count, int lit = -1);
    // The part of that ring under `point`, or -1.
    int RingShareAt(const ImVec2& point, const ImVec2& center, float radius, float thickness, const RingShare* shares, int count);

    // Shows what is left to scroll in the current scrolling window: fades at
    // the edges where more content waits, and a slim bar along its right edge
    // while the content moves or the pointer is there, which can be dragged.
    // Call it last in the window. `bottomInset` is the height of chrome
    // floating over the window's bottom, such as the dock; `background` is
    // the colour behind the window, the page by default.
    void ScrollAffordance(float bottomInset = 0.0f, ImU32 background = 0);
    // The same for rows on a see-through surface, where a painted fade would
    // show: the rows fade themselves, all that the window drew from
    // `firstVertex` on, below a header that stays. The bar can't be dragged.
    void RowScrollAffordance(float headerHeight = 0.0f, int firstVertex = 0);
    // Wheel scrolling in a child window glides to where the ticks add up
    // instead of jumping, and comes to rest on a whole row when `rowHeight`
    // is given. Call PrepareSmoothScroll with the child's id right before its
    // BeginChild and FinishSmoothScroll right after it. Other scroll changes,
    // such as SetScrollY, still land at once.
    void PrepareSmoothScroll(const char* childId, float rowHeight = 0.0f);
    void FinishSmoothScroll();
} // namespace UiWidgets
