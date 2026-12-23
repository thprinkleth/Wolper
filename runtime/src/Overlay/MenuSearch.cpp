#include "MenuSearch.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "ext/imgui/imgui_internal.h"
#include "src/Overlay/OverlayMenuSections.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiColor.h"
#include "src/Overlay/UiFeedback.h"
#include "src/Overlay/UiWidgets.h"

namespace {
    using namespace OverlayMenuTheme;
    using UiColor::ScaleAlpha;

    constexpr int kMostPages = 32;
    constexpr int kMostResults = 8;
    // A chosen row stays wanted this long, which covers its page opening and
    // the light on the row fading.
    constexpr double kWantedSeconds = 2.5;

    // One thing a search can find: a row, or a page or one of its views.
    struct Entry {
        int page = 0;
        int view = -1;
        // 0 for a page or a view itself.
        ImGuiID row = 0;
        ImGuiID section = 0;
        std::string label;
        // Where it is, as the steps shown under it: page, view, section.
        std::vector<std::string> path;
        // What the words of a search are looked for in, lowered.
        std::string labelWords;
        std::string placeWords;
        std::string helpWords;
    };

    // The pages are read one view a frame while the search is open.
    struct Reading {
        bool active = false;
        OverlayMenuSections::Page pages[kMostPages];
        int pageCount = 0;
        int page = 0;
        int view = 0;
        std::string viewName;
        std::vector<Entry> entries;
    };

    // A result shows its row's control by drawing the row's page inside a
    // window the size of the control, scrolled to it. The control is then the
    // page's own, and whatever the page does when it changes happens.
    struct HostedControl {
        ImGuiID key = 0;
        // Where the control lies on its page and how large it is, as its row
        // said the frame before.
        ImVec2 scroll;
        ImVec2 size;
        // Whether the control stood where the result wants it that frame.
        bool placed = false;
        // Frames in a row its page drew no such row, or a row without a control.
        int misses = 0;
        // The MenuSearch::ResultControl its row said it has.
        int control = MenuSearch::ControlOther;
    };

    // A page is laid out this tall for a hosted control, so that nothing of it scrolls inside itself.
    constexpr float kHostedPageHeight = 20000.0f;
    // Room around a hosted control for what it draws past its edges, such as a knob's shadow.
    constexpr float kHostedMargin = 4.0f;
    constexpr int kMostMisses = 8;

    std::vector<Entry> g_entries;
    std::vector<HostedControl> g_hosted;
    Reading g_reading;
    MenuSearch::Link g_link{};
    ImVec2 g_pageSize;
    char g_query[64] = {};
    int g_chosen = 0;
    // The chosen result was chosen with the arrows or the pointer since the
    // field was last typed in. Space and the left and right arrows then go to
    // its control and not to the field.
    bool g_armed = false;
    // The control of the chosen result as of last frame.
    int g_chosenControl = MenuSearch::ControlOther;
    // The chosen result's label goes on with a space after what is typed,
    // as of last frame, so a space typed now is the label's.
    bool g_labelGoesOn = false;
    // A key struck within this long of typing in the field is text.
    constexpr double kTypingPause = 0.4;
    double g_typedAt = 0.0;
    // Frames left in which the character of a space taken for a switch is kept out of the field.
    int g_spaceTaken = 0;
    bool g_focusField = false;
    // A hosted control waited for a key when it was last drawn.
    bool g_waitingForKey = false;

    std::string Lowered(std::string_view text) {
        std::string lowered(text);
        std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return lowered;
    }

    bool SameEntry(const Entry& entry, const int page, const int view, const ImGuiID row, const std::string_view label) {
        return entry.page == page && entry.view == view && entry.row == row && entry.label == label;
    }

    void Add(const int view, const char* section, const char* label, const char* help, const ImGuiID row) {
        if (!g_reading.active || g_reading.page >= g_reading.pageCount || !label || !*label) return;
        const OverlayMenuSections::Page& page = g_reading.pages[g_reading.page];
        auto& entries = g_reading.entries;
        if (std::any_of(entries.begin(), entries.end(), [&](const Entry& entry) { return SameEntry(entry, page.id, view, row, label); })) return;

        Entry entry;
        entry.page = page.id;
        entry.view = view;
        entry.row = row;
        entry.section = MenuSearch::SectionKey(section);
        entry.label = label;
        // A page is found by its own name, so under it stands what it is.
        entry.path.emplace_back(!row && view < 0 ? "Page" : page.name ? page.name : "");
        if (row && view >= 0 && !g_reading.viewName.empty()) entry.path.push_back(g_reading.viewName);
        if (section && *section) entry.path.emplace_back(section);
        entry.labelWords = Lowered(label);
        for (const std::string& step : entry.path)
            entry.placeWords += Lowered(step) + ' ';
        entry.helpWords = help ? Lowered(help) : std::string{};
        entries.push_back(std::move(entry));
    }

    void __cdecl AddView(MenuSearch::Link*, const int view, const char* name) {
        if (g_link.shownRow) return;
        g_reading.viewName = name ? name : "";
        Add(view, nullptr, name, nullptr, 0);
    }

    void __cdecl AddRow(MenuSearch::Link*, const int view, const char* section, const char* label, const char* help) {
        if (g_link.shownRow) return;
        Add(view, section, label, help, MenuSearch::RowKey(section, label));
    }

    void StartReading() {
        g_reading = {};
        g_reading.active = true;
        g_reading.pageCount = OverlayMenuSections::Pages(g_reading.pages, kMostPages);
    }

    // ---- Matching ----------------------------------------------------------

    // Words players use for what a label says in another word.
    constexpr const char* kSameWords[][4] = {
        {"fps", "frame", "performance", nullptr},   {"key", "keybind", "hotkey", "shortcut"}, {"colour", "color", nullptr, nullptr}, {"sound", "volume", "audio", nullptr},      {"cursor", "mouse", "pointer", nullptr},
        {"opacity", "transparent", "see", nullptr}, {"size", "scale", "zoom", nullptr},       {"lag", "latency", "delay", nullptr},  {"replay", "record", "recording", nullptr}, {"death", "killcam", "kill", nullptr},
    };

    bool IsWordStart(const std::string& words, const std::size_t at) {
        return at == 0 || !std::isalnum(static_cast<unsigned char>(words[at - 1]));
    }

    // 2 where a word of `words` starts with the token, 1 where the token is
    // inside one, 0 where it is not there.
    int Found(const std::string& words, const std::string_view token) {
        int best = 0;
        for (std::size_t at = words.find(token); at != std::string::npos && best < 2; at = words.find(token, at + 1)) {
            best = IsWordStart(words, at) ? 2 : 1;
        }
        return best;
    }

    // Whether a word of `words` is the token but for one letter wrong, missing,
    // added, or two swapped.
    bool NearlyFound(const std::string& words, const std::string_view token) {
        if (token.size() < 4) return false;
        std::size_t start = 0;
        while (start < words.size()) {
            while (start < words.size() && !std::isalnum(static_cast<unsigned char>(words[start])))
                ++start;
            std::size_t end = start;
            while (end < words.size() && std::isalnum(static_cast<unsigned char>(words[end])))
                ++end;
            // Only the start of a longer word has to be near, as a search is typed from its start.
            const std::string_view word = std::string_view(words).substr(start, (std::min)(end - start, token.size() + 1));
            if (word.size() + 1 >= token.size()) {
                std::size_t same = 0;
                while (same < word.size() && same < token.size() && word[same] == token[same])
                    ++same;
                const std::string_view wordRest = word.substr(same), tokenRest = token.substr(same);
                const bool swapped = wordRest.size() >= 2 && tokenRest.size() >= 2 && wordRest[0] == tokenRest[1] && wordRest[1] == tokenRest[0] && wordRest.substr(2, tokenRest.size() - 2) == tokenRest.substr(2);
                const bool wrong = !wordRest.empty() && !tokenRest.empty() && wordRest.substr(1, tokenRest.size() - 1) == tokenRest.substr(1);
                const bool missing = !wordRest.empty() && wordRest.substr(1, tokenRest.size()) == tokenRest;
                const bool added = !tokenRest.empty() && wordRest.substr(0, tokenRest.size() - 1) == tokenRest.substr(1);
                if (same >= 2 && (swapped || wrong || missing || added)) return true;
            }
            start = end;
        }
        return false;
    }

    // How well one word of a search fits an entry: its label counts most, then
    // where it is, then its help. 0 where it does not fit.
    int WordScore(const Entry& entry, const std::string_view token) {
        if (const int found = Found(entry.labelWords, token)) return found == 2 ? 12 : 8;
        if (const int found = Found(entry.placeWords, token)) return found == 2 ? 6 : 4;
        if (const int found = Found(entry.helpWords, token)) return found == 2 ? 3 : 2;
        if (NearlyFound(entry.labelWords, token)) return 5;
        return 0;
    }

    int WordOrSameWordScore(const Entry& entry, const std::string_view token) {
        int best = WordScore(entry, token);
        for (const auto& group : kSameWords) {
            const bool inGroup = std::any_of(std::begin(group), std::end(group), [token](const char* word) { return word && std::string_view(word).starts_with(token) && token.size() >= 3; });
            if (!inGroup) continue;
            for (const char* word : group) {
                // Another word for it counts for a little less than the word itself.
                if (word && word != token) best = (std::max)(best, WordScore(entry, word) - 1);
            }
        }
        return best;
    }

    // Every word of the search has to fit. A setting comes before the page or
    // view it is on, and of two that fit alike the shorter label comes first.
    std::vector<const Entry*> Search(const std::string& query) {
        std::vector<std::string_view> tokens;
        for (std::size_t start = 0; start < query.size();) {
            const std::size_t end = (std::min)(query.find(' ', start), query.size());
            if (end > start) tokens.push_back(std::string_view(query).substr(start, end - start));
            start = end + 1;
        }
        std::vector<std::pair<int, const Entry*>> scored;
        if (tokens.empty()) return {};
        for (const Entry& entry : g_entries) {
            int score = entry.row ? 1 : 0;
            bool fits = true;
            for (const std::string_view token : tokens) {
                const int word = WordOrSameWordScore(entry, token);
                fits = fits && word > 0;
                score += word;
            }
            if (fits && entry.labelWords.starts_with(query)) score += 6;
            if (fits) scored.push_back({score, &entry});
        }
        std::stable_sort(scored.begin(), scored.end(), [](const auto& left, const auto& right) { return left.first != right.first ? left.first > right.first : left.second->label.size() < right.second->label.size(); });
        std::vector<const Entry*> results;
        for (std::size_t index = 0; index < scored.size() && index < kMostResults; ++index)
            results.push_back(scored[index].second);
        return results;
    }

    // ---- Drawing -----------------------------------------------------------

    void DrawLens(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color) {
        const float radius = size * 0.3f;
        const ImVec2 lens(center.x - size * 0.07f, center.y - size * 0.07f);
        draw->AddCircle(lens, radius, color, 20, 1.7f);
        draw->AddLine(ImVec2(lens.x + radius * 0.72f, lens.y + radius * 0.72f), ImVec2(center.x + size * 0.36f, center.y + size * 0.36f), color, 1.9f);
    }

    bool ToolbarButton(ImDrawList* draw, const ImVec2& position, const float size, const float alpha) {
        ImGui::SetCursorScreenPos(position);
        const ImGuiID id = ImGui::GetID("##search");
        const bool pressed = ImGui::InvisibleButton("##search", ImVec2(size, size));
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) UiWidgets::Tooltip("Find a setting on any page (Ctrl+F)");
        const ImVec2 center(position.x + size * 0.5f, position.y + size * 0.5f);
        const float radius = size * 0.5f * InteractionScale(id, active);
        draw->AddCircleFilled(center, radius, ScaleAlpha(active ? Palette::Raised : (hovered ? Palette::FillHover : Palette::Fill), alpha), 32);
        DrawLens(draw, center, size * 0.5f, ScaleAlpha(hovered ? Palette::Text : Palette::IconIdle, alpha));
        ImGui::RenderNavCursor(ImRect(position, ImVec2(position.x + size, position.y + size)), id);
        return pressed;
    }

    // The steps to an entry, each led to by a small arrow head.
    void DrawPath(ImDrawList* draw, const std::vector<std::string>& path, ImVec2 position, const float fontSize) {
        const float head = std::round(fontSize * 0.26f);
        const float gap = std::round(fontSize * 0.5f);
        for (std::size_t step = 0; step < path.size(); ++step) {
            if (step) {
                const ImVec2 tip(position.x + gap + head, std::round(position.y + fontSize * 0.56f));
                const ImVec2 points[3] = {ImVec2(tip.x - head, tip.y - head), tip, ImVec2(tip.x - head, tip.y + head)};
                draw->AddPolyline(points, 3, Palette::TextFaint, ImDrawFlags_None, 1.5f);
                position.x = tip.x + gap;
            }
            draw->AddText(ImGui::GetFont(), fontSize, position, Palette::TextMuted, path[step].c_str());
            position.x += ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, path[step].c_str()).x;
        }
    }

    HostedControl& HostedFor(const Entry& entry) {
        const int place[2] = {entry.page, entry.view};
        const ImGuiID key = ImHashData(place, sizeof(place), entry.row);
        const auto known = std::find_if(g_hosted.begin(), g_hosted.end(), [key](const HostedControl& hosted) { return hosted.key == key; });
        if (known != g_hosted.end()) return *known;
        g_hosted.push_back({key});
        return g_hosted.back();
    }

    // Takes what a window and the windows inside it drew this frame out of sight.
    void HideDrawing(const ImGuiWindow* host) {
        for (ImGuiWindow* window : GImGui->Windows) {
            if (!window->Active) continue;
            const ImGuiWindow* ancestor = window;
            while (ancestor && ancestor != host)
                ancestor = ancestor->ParentWindow;
            if (!ancestor) continue;
            for (ImDrawVert& vertex : window->DrawList->VtxBuffer)
                vertex.col &= ~IM_COL32_A_MASK;
        }
    }

    // Draws the entry's page in a window at `minimum`, scrolled to where the
    // entry's control was last frame, and takes from the row where it is now.
    // Until the control stands in the window, what the page draws is hidden.
    // The window keeps its place and clip meanwhile: a part of a page that is
    // clipped away lays out nothing, so the rows of a section only stand
    // where they belong once the section has come into the window, and the
    // control is reached a nesting at a time over a few frames.
    void HostControl(const Entry& entry, HostedControl& hosted, const ImVec2 minimum, const ImVec2 size, const bool visible, const int key) {
        const ImVec2 after = ImGui::GetCursorScreenPos();
        const int shownPage = g_link.page;
        g_link.page = entry.page;
        g_link.reading = true;
        g_link.readView = (std::max)(entry.view, 0);
        g_link.viewCount = 0;
        g_link.shownRow = entry.row;
        g_link.shownFound = false;
        // A key only reaches a control that can be seen changing.
        g_link.shownKey = visible ? key : MenuSearch::KeyNone;
        g_link.shownControl = MenuSearch::ControlOther;

        ImGui::SetCursorScreenPos(minimum);
        ImGui::SetNextWindowContentSize(ImVec2(g_pageSize.x, kHostedPageHeight));
        ImGui::SetNextWindowScroll(hosted.scroll);
        ImGui::PushID(static_cast<int>(hosted.key));
        constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings;
        // Room before the page's corner, where scrolling could not bring a control in from the edge.
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(kHostedMargin, kHostedMargin));
        ImGui::BeginChild("##control", size, ImGuiChildFlags_AlwaysUseWindowPadding, flags | (visible ? 0 : ImGuiWindowFlags_NoInputs));
        ImGui::PopStyleVar();
        g_waitingForKey = OverlayMenuSections::RenderSectionForResult(entry.page) || g_waitingForKey;
        if (!visible) HideDrawing(ImGui::GetCurrentWindow());
        ImGui::EndChild();
        ImGui::PopID();
        UiWidgets::EndSearchRead();
        g_link.shownRow = 0;
        g_link.shownKey = MenuSearch::KeyNone;
        g_link.reading = false;
        g_link.page = shownPage;
        ImGui::SetCursorScreenPos(after);
        hosted.control = g_link.shownControl;

        const bool found = g_link.shownFound && g_link.shownSize.x > 0.0f && g_link.shownSize.y > 0.0f;
        hosted.misses = found ? 0 : hosted.misses + 1;
        if (!found) {
            hosted.placed = false;
            hosted.size = ImVec2();
            return;
        }
        // A row not laid out yet brings its window's corner into this one, which lays it out the frame after.
        const bool laidOut = g_link.shownLaidOut;
        const float margin = laidOut ? kHostedMargin : 0.0f;
        const ImVec2 off(g_link.shownPosition.x - (minimum.x + margin), g_link.shownPosition.y - (minimum.y + margin));
        hosted.placed = laidOut && std::fabs(off.x) < 0.5f && std::fabs(off.y) < 0.5f && hosted.size.x == g_link.shownSize.x && hosted.size.y == g_link.shownSize.y;
        hosted.scroll = ImVec2((std::max)(0.0f, hosted.scroll.x + off.x), (std::max)(0.0f, hosted.scroll.y + off.y));
        if (laidOut) hosted.size = g_link.shownSize;
    }

    // One result: its page's icon, its label, the way to it under the label,
    // and at the right its control where it has one that fits. `key` goes to
    // that control. Returns true when chosen.
    bool ResultRow(const Entry& entry, const bool chosen, const int key, const float width, bool* hovered) {
        const float fontSize = ImGui::GetFontSize();
        const float smallSize = std::round(fontSize * 0.86f);
        const float height = std::round(fontSize + smallSize + 16.0f);
        const float icon = std::round(fontSize * 1.75f);
        const ImVec2 position = ImGui::GetCursorScreenPos();

        HostedControl* hosted = entry.row && g_pageSize.x > 0.0f ? &HostedFor(entry) : nullptr;
        const bool measured = hosted && hosted->size.x > 0.0f;
        const ImVec2 controlSize = measured ? ImVec2(hosted->size.x + kHostedMargin * 2.0f, hosted->size.y + kHostedMargin * 2.0f) : ImVec2(4.0f, 4.0f);
        // A control too wide to leave the label its room stays on its page.
        const bool fits = measured && controlSize.x <= width * 0.62f && controlSize.y <= height;
        const bool shows = fits && hosted->placed;
        const float taken = shows ? controlSize.x + 14.0f : 0.0f;
        // Before the row itself, which then is the last item and leaves the cursor under it.
        if (hosted && hosted->misses < kMostMisses && (!measured || fits)) {
            const ImVec2 minimum(std::floor(position.x + width - 6.0f - controlSize.x), std::floor(position.y + (height - controlSize.y) * 0.5f));
            HostControl(entry, *hosted, minimum, controlSize, shows, key);
        }
        if (chosen) g_chosenControl = hosted && shows ? hosted->control : MenuSearch::ControlOther;

        const bool pressed = ImGui::InvisibleButton("##result", ImVec2(width - taken, height));
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        // The pointer over the control is over the result as well.
        *hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows) && ImGui::IsMouseHoveringRect(position, ImVec2(position.x + width, position.y + height), false);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (chosen) draw->AddRectFilled(position, ImVec2(position.x + width, position.y + height), Palette::FillHover, Metrics::ControlRounding);
        // A bar marks the result the keys now act on.
        if (chosen && g_armed) draw->AddRectFilled(ImVec2(position.x, position.y + 8.0f), ImVec2(position.x + 3.0f, position.y + height - 8.0f), ImGui::GetColorU32(ImGuiCol_CheckMark), 1.5f);
        OverlayMenuSections::DrawPageIcon(draw, entry.page, ImVec2(position.x + 8.0f, position.y + std::round((height - icon) * 0.5f)), icon, ImGui::GetStyle().Alpha);
        const float textX = position.x + 8.0f + icon + 10.0f;
        draw->PushClipRect(position, ImVec2(position.x + width - 8.0f - taken, position.y + height), true);
        draw->AddText(StrongFont(), fontSize, ImVec2(textX, position.y + 7.0f), Palette::Text, entry.label.c_str());
        DrawPath(draw, entry.path, ImVec2(textX, position.y + 9.0f + fontSize), smallSize);
        draw->PopClipRect();
        return pressed;
    }

    void Note(const char* text) {
        const float fontSize = ImGui::GetFontSize();
        const ImVec2 position = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), std::round(fontSize * 0.86f), ImVec2(position.x + 10.0f, position.y + 6.0f), Palette::TextMuted, text);
        ImGui::Dummy(ImVec2(1.0f, std::round(fontSize * 0.86f) + 12.0f));
    }

    // The search field and what it found. Returns the chosen entry, if any.
    // The keys are the sheet's unless a control in it waits for one or has
    // opened something of its own.
    const Entry* SearchSheet(const bool ownsKeys) {
        if (std::exchange(g_focusField, false)) ImGui::SetKeyboardFocusHere();
        const float width = ImGui::GetContentRegionAvail().x;

        // Space and the left and right arrows go to the chosen result's
        // control once the result is marked or the typing has paused, and
        // the field then gets none of them. A space the result's own label
        // goes on with is typed all the same, unless the result is marked.
        const bool settled = g_armed || ImGui::GetTime() - g_typedAt > kTypingPause;
        const bool isSwitch = g_chosenControl == MenuSearch::ControlSwitch;
        const bool adjusts = isSwitch || g_chosenControl == MenuSearch::ControlChoices || g_chosenControl == MenuSearch::ControlSlider;
        int key = MenuSearch::KeyNone;
        if (ownsKeys && settled) {
            if (isSwitch && (g_armed || !g_labelGoesOn) && ImGui::IsKeyPressed(ImGuiKey_Space, false)) key = MenuSearch::KeyToggle;
            if (adjusts && ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) key = MenuSearch::KeyBack;
            if (adjusts && ImGui::IsKeyPressed(ImGuiKey_RightArrow)) key = MenuSearch::KeyForward;
        }
        // The space's character can come a frame after its key, and comes again while the key is held.
        if (key == MenuSearch::KeyToggle) g_spaceTaken = 2;
        if (g_spaceTaken > 0) {
            ImVector<ImWchar>& typed = ImGui::GetIO().InputQueueCharacters;
            typed.resize(static_cast<int>(std::remove(typed.begin(), typed.end(), static_cast<ImWchar>(' ')) - typed.begin()));
            if (!ImGui::IsKeyDown(ImGuiKey_Space)) --g_spaceTaken;
        }
        // An arrow that moves a control must not move the field's caret as well.
        ImGuiKeyData* arrow = key == MenuSearch::KeyBack ? ImGui::GetKeyData(ImGuiKey_LeftArrow) : key == MenuSearch::KeyForward ? ImGui::GetKeyData(ImGuiKey_RightArrow) : nullptr;
        if (arrow) arrow->Down = false;
        const bool edited = UiWidgets::SearchField("query", "Find a setting", g_query, sizeof(g_query), width);
        if (arrow) arrow->Down = true;
        if (edited) {
            g_chosen = 0;
            g_armed = false;
            g_typedAt = ImGui::GetTime();
            key = MenuSearch::KeyNone;
        }

        std::string query = Lowered(g_query);
        while (!query.empty() && query.back() == ' ')
            query.pop_back();
        const std::vector<const Entry*> results = Search(query);
        if (results.empty()) {
            g_armed = false;
            g_chosenControl = MenuSearch::ControlOther;
            g_labelGoesOn = false;
        }
        if (query.empty()) return nullptr;

        ImGui::Dummy(ImVec2(1.0f, 2.0f));
        if (results.empty()) {
            Note(g_reading.active ? "Reading the pages..." : "No setting found.");
            return nullptr;
        }

        const int count = static_cast<int>(results.size());
        const bool down = ownsKeys && ImGui::IsKeyPressed(ImGuiKey_DownArrow);
        const bool up = ownsKeys && ImGui::IsKeyPressed(ImGuiKey_UpArrow);
        if (down) g_chosen = (g_chosen + 1) % count;
        if (up) g_chosen = (g_chosen + count - 1) % count;
        // A key was meant for the result chosen before this frame.
        if (down || up) key = MenuSearch::KeyNone;
        if (down || up || key != MenuSearch::KeyNone) g_armed = true;
        g_chosen = std::clamp(g_chosen, 0, count - 1);
        const Entry* picked = ownsKeys && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) ? results[static_cast<std::size_t>(g_chosen)] : nullptr;

        // The pointer chooses a row only while it moves, so the arrow keys keep theirs.
        const ImVec2 moved = ImGui::GetIO().MouseDelta;
        const int chosen = g_chosen;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 2.0f));
        for (int index = 0; index < count; ++index) {
            ImGui::PushID(index);
            bool hovered = false;
            if (ResultRow(*results[static_cast<std::size_t>(index)], index == chosen, index == chosen ? key : MenuSearch::KeyNone, width, &hovered)) picked = results[static_cast<std::size_t>(index)];
            if (hovered && (moved.x != 0.0f || moved.y != 0.0f)) {
                g_chosen = index;
                g_armed = true;
            }
            ImGui::PopID();
        }
        ImGui::PopStyleVar();
        const std::string typed = Lowered(g_query);
        const std::string& label = results[static_cast<std::size_t>(std::clamp(g_chosen, 0, count - 1))]->labelWords;
        g_labelGoesOn = label.size() > typed.size() && label.starts_with(typed) && label[typed.size()] == ' ';
        // A control that was used gives the keyboard back to the field.
        if (ownsKeys && !ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) g_focusField = true;
        return picked;
    }
} // namespace

namespace MenuSearch {
    void BeginFrame() {
        g_link.structSize = sizeof(Link);
        g_link.addView = AddView;
        g_link.addRow = AddRow;
        if (g_link.wantedRow && ImGui::GetTime() - g_link.wantedAt > kWantedSeconds) g_link.wantedRow = 0;
        ImGui::GetCurrentWindow()->StateStorage.SetVoidPtr(LinkKey(), &g_link);
    }

    void SetPage(const int page) {
        g_link.page = page;
    }

    int Render(ImDrawList* drawList, const ImVec2& position, const float buttonSize, const ImVec2& anchor, const float alpha, const int noPage) {
        constexpr const char* kPopup = "##menuSearch";
        const bool shortcut = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_F);
        if (ToolbarButton(drawList, position, buttonSize, alpha) || shortcut) {
            g_query[0] = '\0';
            g_chosen = 0;
            g_armed = false;
            g_chosenControl = MenuSearch::ControlOther;
            g_labelGoesOn = false;
            g_typedAt = ImGui::GetTime();
            g_spaceTaken = 0;
            g_focusField = true;
            g_hosted.clear();
            StartReading();
            ImGui::OpenPopup(kPopup);
        }

        int page = noPage;
        const float width = (std::min)(std::round(ImGui::GetFontSize() * 40.0f), ImGui::GetWindowSize().x - 40.0f);
        ImGui::SetNextWindowPos(anchor, ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowSize(ImVec2(width, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
        if (ImGui::BeginPopup(kPopup, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            // The pages its results draw their controls from find the link here, a pop-up being its own root.
            ImGui::GetCurrentWindow()->StateStorage.SetVoidPtr(LinkKey(), &g_link);
            const bool ownsKeys = !std::exchange(g_waitingForKey, false) && GImGui->OpenPopupStack.Size <= GImGui->BeginPopupStack.Size;
            // One press of Escape closes it, where the field alone would only let go of the keyboard.
            if (ownsKeys && ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
            if (const Entry* picked = SearchSheet(ownsKeys)) {
                // A page or a view has no row to light, only itself to open.
                g_link.wantedPage = picked->page;
                g_link.wantedView = picked->view;
                g_link.wantedRow = picked->row ? picked->row : RowKey(nullptr, nullptr);
                g_link.wantedSection = picked->section;
                g_link.wantedAt = ImGui::GetTime();
                page = picked->page;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        } else {
            // Closed: the pages stop being read until it opens again.
            g_reading.active = false;
        }
        ImGui::PopStyleVar();
        return page;
    }

    void ReadPages(const ImVec2& position, const ImVec2& size) {
        g_pageSize = size;
        if (!g_reading.active) return;
        if (g_reading.page >= g_reading.pageCount) {
            g_entries = std::move(g_reading.entries);
            g_reading = {};
            return;
        }

        const OverlayMenuSections::Page& page = g_reading.pages[g_reading.page];
        // The page itself can be searched for.
        if (g_reading.view == 0) {
            g_reading.viewName.clear();
            Add(-1, nullptr, page.name, nullptr, 0);
        }

        const int shownPage = g_link.page;
        g_link.page = page.id;
        g_link.reading = true;
        g_link.readView = g_reading.view;
        g_link.viewCount = 0;
        ImGui::SetCursorScreenPos(position);
        // Under an empty clip the page lays out and draws nothing.
        ImGui::PushClipRect(position, position, false);
        ImGui::PushID(page.id);
        ImGui::BeginChild("##searchRead", size, ImGuiChildFlags_None, ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoSavedSettings);
        OverlayMenuSections::RenderSectionForSearch(page.id);
        ImGui::EndChild();
        ImGui::PopID();
        ImGui::PopClipRect();
        UiWidgets::EndSearchRead();
        g_link.reading = false;
        g_link.page = shownPage;

        // What is found so far can be searched while the rest is read.
        g_entries = g_reading.entries;
        if (++g_reading.view >= (std::max)(1, g_link.viewCount)) {
            g_reading.view = 0;
            ++g_reading.page;
        }
    }
} // namespace MenuSearch
