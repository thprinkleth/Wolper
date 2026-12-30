#include "KeyMap.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "src/Input/InputBinding.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiColor.h"
#include "src/Overlay/UiFeedback.h"
#include "src/Overlay/UiWidgets.h"

namespace {
    namespace Metrics = OverlayMenuTheme::Metrics;
    namespace Palette = OverlayMenuTheme::Palette;
    using UiColor::Lerp;
    using UiColor::ScaleAlpha;

    // Measures of the drawing are in widths of a letter's key.
    constexpr float kNavigationLeft = 15.25f;
    // F1 to F12 are under the thin row of F13 to F24, and the main block a quarter key under them.
    constexpr float kFunctionTop = 0.6f;
    constexpr float kMainTop = kFunctionTop + 1.25f;

    struct Arrangement {
        ImVec2 size;
        ImVec2 numpad;
        ImVec2 mouse;
        // Where the keys that the drawing doesn't have start, and how wide their rows get.
        float othersTop;
        float othersWidth;
    };
    constexpr Arrangement kWide{ImVec2(26.25f, 6.85f), ImVec2(18.5f, kMainTop), ImVec2(23.25f, 0.9f), 7.1f, 26.25f};
    // The number pad ends where the main block does, and the mouse is under the arrows.
    constexpr Arrangement kTall{ImVec2(18.25f, 12.3f), ImVec2(11.0f, 7.25f), ImVec2(kNavigationLeft, 7.25f), 7.25f, 10.75f};

    // More lists than this on one key are not told apart on it.
    constexpr int kMostColors = 4;
    // How much of its colour a key has that only does something with Ctrl, Alt or Shift.
    constexpr float kCombinationLit = 0.4f;

    // One key, or a button of the mouse. A part without a code only completes the drawing.
    struct Cap {
        ImVec2 position;
        ImVec2 size;
        int code = 0;
        std::string label;
        // Zero rounds every corner as a key's.
        ImDrawFlags corners = 0;
        float rounding = 0.0f;

        // The colours of the lists that use it, kept while they fade.
        std::array<ImU32, kMostColors> colors{};
        int colorCount = 0;
        float lit = 0.0f;
        // Two of its actions get in each other's way.
        bool clashing = false;
    };

    struct Board {
        HKL layout = nullptr;
        // The large Enter key, whose upper half is wider than its lower one.
        bool tallEnter = false;
        const Arrangement* arrangement = &kWide;
        std::vector<Cap> caps;
    };

    Board g_board;
    // Bound keys that no keyboard drawing has, such as a controller's buttons.
    std::vector<Cap> g_otherKeys;

    // The rows as they were drawn last, and the ones being drawn.
    KeyMap::Link g_shown;
    KeyMap::Link g_drawing;

    // Shift, Ctrl and Alt clicked on the keyboard, as if they were held.
    int g_latched = 0;
    int g_drawnFrame = -1;
    // The key clicked last and which of its rows that showed.
    int g_clickedKey = 0;
    int g_clickedRow = -1;
    double g_clickedAt = 0.0;

    // ---- The keyboard ------------------------------------------------------

    int KeyAt(const UINT scanCode, const HKL layout) {
        return static_cast<int>(MapVirtualKeyExW(scanCode, MAPVK_VSC_TO_VK, layout));
    }

    UINT CharacterAt(const UINT scanCode, const HKL layout) {
        return MapVirtualKeyExW(static_cast<UINT>(KeyAt(scanCode, layout)), MAPVK_VK_TO_CHAR, layout);
    }

    // Adds keys side by side.
    class Line {
    public:
        Line(Board& board, const float x, const float y) : board_(board), x_(x), y_(y) {}

        void Key(const int code, const char* label, const float width = 1.0f, const float height = 1.0f) {
            board_.caps.push_back({ImVec2(x_, y_), ImVec2(width, height), code, label});
            x_ += width;
        }

        void Keys(const std::initializer_list<std::pair<int, const char*>> keys) {
            for (const auto& [code, label] : keys)
                Key(code, label);
        }

        // The keys whose letters depend on the player's layout, by where they are on the keyboard.
        void Letters(const std::initializer_list<UINT> scanCodes, const float width = 1.0f) {
            for (const UINT scanCode : scanCodes) {
                const int code = KeyAt(scanCode, board_.layout);
                Key(code, InputBinding::Name(code).c_str(), width);
            }
        }

        void Skip(const float width) {
            x_ += width;
        }

    private:
        Board& board_;
        float x_;
        float y_;
    };

    void AddKeyboard(Board& board) {
        const auto twelve = [](Line& line, const int first, const float height) {
            for (int index = 0; index < 12; ++index) {
                if (index == 4 || index == 8) line.Skip(0.5f);
                line.Key(first + index, InputBinding::Name(first + index).c_str(), 1.0f, height);
            }
        };
        Line moreFunctions(board, 2.0f, 0.0f);
        twelve(moreFunctions, VK_F13, kFunctionTop);
        Line functions(board, 0.0f, kFunctionTop);
        functions.Key(VK_ESCAPE, "Esc");
        functions.Skip(1.0f);
        twelve(functions, VK_F1, 1.0f);
        functions.Skip(0.25f);
        functions.Keys({{VK_SNAPSHOT, "Print"}, {VK_SCROLL, "Scroll"}, {VK_PAUSE, "Pause"}});

        Line digits(board, 0.0f, kMainTop);
        digits.Letters({0x29, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D});
        digits.Key(VK_BACK, "Backspace", 2.0f);

        Line upper(board, 0.0f, kMainTop + 1.0f);
        upper.Key(VK_TAB, "Tab", 1.5f);
        upper.Letters({0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x1B});
        if (!board.tallEnter) upper.Letters({0x2B}, 1.5f);

        Line middle(board, 0.0f, kMainTop + 2.0f);
        middle.Key(VK_CAPITAL, "Caps", 1.75f);
        middle.Letters({0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28});
        if (board.tallEnter) {
            Line(board, 13.5f, kMainTop + 1.0f).Key(VK_RETURN, "Enter", 1.5f, 2.0f);
            middle.Letters({0x2B});
        } else {
            middle.Key(VK_RETURN, "Enter", 2.25f);
        }

        Line lower(board, 0.0f, kMainTop + 3.0f);
        lower.Key(VK_LSHIFT, "Shift", board.tallEnter ? 1.25f : 2.25f);
        if (board.tallEnter) lower.Letters({0x56});
        lower.Letters({0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35});
        // Brazilian and Japanese keyboards have one more key here.
        const bool extraKey = CharacterAt(0x73, board.layout) != 0;
        if (extraKey) lower.Letters({0x73});
        lower.Key(VK_RSHIFT, "Shift", extraKey ? 1.75f : 2.75f);

        Line space(board, 0.0f, kMainTop + 4.0f);
        space.Key(VK_LCONTROL, "Ctrl", 1.25f);
        space.Key(VK_LWIN, "Win", 1.25f);
        space.Key(VK_LMENU, "Alt", 1.25f);
        space.Key(VK_SPACE, "Space", 6.25f);
        space.Key(VK_RMENU, "Alt", 1.25f);
        space.Key(VK_RWIN, "Win", 1.25f);
        space.Key(VK_APPS, "Menu", 1.25f);
        space.Key(VK_RCONTROL, "Ctrl", 1.25f);
    }

    void AddNavigation(Board& board) {
        Line(board, kNavigationLeft, kMainTop).Keys({{VK_INSERT, "Ins"}, {VK_HOME, "Home"}, {VK_PRIOR, "PgUp"}});
        Line(board, kNavigationLeft, kMainTop + 1.0f).Keys({{VK_DELETE, "Del"}, {VK_END, "End"}, {VK_NEXT, "PgDn"}});
        Line(board, kNavigationLeft + 1.0f, kMainTop + 3.0f).Key(VK_UP, "Up");
        Line(board, kNavigationLeft, kMainTop + 4.0f).Keys({{VK_LEFT, "Left"}, {VK_DOWN, "Down"}, {VK_RIGHT, "Right"}});
    }

    void AddNumpad(Board& board) {
        const auto [left, top] = board.arrangement->numpad;
        Line(board, left, top).Keys({{VK_NUMLOCK, "Num"}, {VK_DIVIDE, "/"}, {VK_MULTIPLY, "*"}, {VK_SUBTRACT, "-"}});
        Line first(board, left, top + 1.0f);
        first.Keys({{VK_NUMPAD7, "7"}, {VK_NUMPAD8, "8"}, {VK_NUMPAD9, "9"}});
        first.Key(VK_ADD, "+", 1.0f, 2.0f);
        Line(board, left, top + 2.0f).Keys({{VK_NUMPAD4, "4"}, {VK_NUMPAD5, "5"}, {VK_NUMPAD6, "6"}});
        Line third(board, left, top + 3.0f);
        third.Keys({{VK_NUMPAD1, "1"}, {VK_NUMPAD2, "2"}, {VK_NUMPAD3, "3"}});
        third.Key(VK_RETURN, "Enter", 1.0f, 2.0f);
        Line last(board, left, top + 4.0f);
        last.Key(VK_NUMPAD0, "0", 2.0f);
        last.Key(VK_DECIMAL, ".");
    }

    // The two buttons over the palm rest, with the wheel between them and the thumb's buttons at the left edge.
    void AddMouse(Board& board) {
        const ImVec2 mouse = board.arrangement->mouse;
        const auto part = [&](const float x, const float y, const float width, const float height, const int code, const char* label, const ImDrawFlags corners, const float rounding) { board.caps.push_back({ImVec2(mouse.x + x, mouse.y + y), ImVec2(width, height), code, label, corners, rounding}); };
        part(0.0f, 0.0f, 1.5f, 2.2f, VK_LBUTTON, "1", ImDrawFlags_RoundCornersTopLeft, 1.2f);
        part(1.5f, 0.0f, 1.5f, 2.2f, VK_RBUTTON, "2", ImDrawFlags_RoundCornersTopRight, 1.2f);
        part(0.0f, 2.2f, 3.0f, 2.85f, 0, "", ImDrawFlags_RoundCornersBottom, 1.4f);
        part(1.2f, 0.5f, 0.6f, 1.1f, VK_MBUTTON, "", ImDrawFlags_RoundCornersAll, 0.25f);
        part(0.1f, 2.4f, 0.6f, 0.9f, VK_XBUTTON2, "", ImDrawFlags_RoundCornersAll, 0.2f);
        part(0.1f, 3.3f, 0.6f, 0.9f, VK_XBUTTON1, "", ImDrawFlags_RoundCornersAll, 0.2f);
    }

    void BuildBoard(const Arrangement& arrangement) {
        const HKL layout = InputBinding::Layout();
        if (!g_board.caps.empty() && g_board.layout == layout && g_board.arrangement == &arrangement) return;
        // American keyboards have one key less than the others. Their layout has both, typing the same.
        const UINT besideShift = CharacterAt(0x56, layout);
        g_board = {layout, besideShift != 0 && besideShift != CharacterAt(0x2B, layout), &arrangement, {}};
        AddKeyboard(g_board);
        AddNavigation(g_board);
        AddNumpad(g_board);
        AddMouse(g_board);
    }

    // Not the number pad's, which is as tall.
    bool IsTallEnter(const Cap& cap) {
        return g_board.tallEnter && cap.code == VK_RETURN && cap.position.y < kMainTop + 2.0f;
    }

    bool SameKey(const int binding, const int cap) {
        const int key = InputBinding::KeyOf(binding);
        const bool eitherSide = key == VK_SHIFT || key == VK_CONTROL || key == VK_MENU;
        return key == cap || (eitherSide && InputBinding::ModifierOf(key) == InputBinding::ModifierOf(cap));
    }

    void CollectOtherKeys() {
        std::vector<Cap> others;
        for (int index = 0; index < g_shown.count; ++index) {
            const int key = InputBinding::KeyOf(g_shown.uses[index].binding);
            const auto has = [key](const std::vector<Cap>& caps) { return std::any_of(caps.begin(), caps.end(), [key](const Cap& cap) { return SameKey(key, cap.code); }); };
            if (key == InputBinding::Unbound || has(g_board.caps) || has(others)) continue;
            const auto known = std::find_if(g_otherKeys.begin(), g_otherKeys.end(), [key](const Cap& cap) { return cap.code == key; });
            others.push_back(known != g_otherKeys.end() ? *known : Cap{{}, {}, key, InputBinding::Name(key)});
        }
        g_otherKeys = std::move(others);
    }

    // ---- What is on the keys -----------------------------------------------

    // Two actions on one key only get in each other's way where both of them work.
    bool Clash(const KeyMap::Use& one, const KeyMap::Use& other) {
        using UiWidgets::HotkeyKind;
        if (one.binding != other.binding || one.binding == InputBinding::Unbound) return false;
        if (one.list == other.list || one.kind == HotkeyKind::MenuToggle || other.kind == HotkeyKind::MenuToggle) return true;
        if (one.kind == HotkeyKind::Feature || other.kind == HotkeyKind::Feature) return one.kind == other.kind;
        return one.kind == HotkeyKind::Menu || other.kind == HotkeyKind::Menu;
    }

    void FindClashes(KeyMap::Link& map) {
        for (int index = 0; index < map.count; ++index) {
            const KeyMap::Use& use = map.uses[index];
            map.clashing[index] = std::any_of(map.uses, map.uses + map.count, [&](const KeyMap::Use& other) { return &other != &use && Clash(use, other); });
        }
    }

    bool IsClashing(const KeyMap::Use& use) {
        return g_shown.clashing[&use - g_shown.uses];
    }

    // What the keyboard shows: the keys of the row pointed at, or the chosen list's that need the modifiers held.
    struct Focus {
        int row = -1;
        // -1 for all lists.
        int list = -1;
        int modifiers = 0;

        bool IsInList(const KeyMap::Use& use) const {
            return list < 0 || use.list == list;
        }

        bool Shows(const KeyMap::Use& use) const {
            if (row >= 0) return use.row == row;
            return IsInList(use) && (modifiers == 0 || InputBinding::ModifiersOf(use.binding) == modifiers);
        }

        // Whether the use's key does it as the keyboard shows it, without a modifier that isn't held.
        bool WorksNow(const KeyMap::Use& use) const {
            return row >= 0 || InputBinding::ModifiersOf(use.binding) == modifiers;
        }
    };

    // Whether a key takes part in a use: it is the key, or a modifier of the row pointed at.
    bool TakesPart(const KeyMap::Use& use, const int cap, const Focus& focus) {
        if (SameKey(use.binding, cap)) return true;
        return focus.row >= 0 && (InputBinding::ModifiersOf(use.binding) & InputBinding::ModifierOf(cap)) != 0;
    }

    void ColorCap(Cap& cap, const KeyMap::List* lists, const int listCount, const Focus& focus) {
        std::array<ImU32, kMostColors> colors{};
        int count = 0;
        bool works = false;
        cap.clashing = false;
        for (int index = 0; index < g_shown.count; ++index) {
            const KeyMap::Use& use = g_shown.uses[index];
            if (cap.code == 0 || use.list >= listCount || !focus.Shows(use) || !TakesPart(use, cap.code, focus)) continue;
            cap.clashing = cap.clashing || g_shown.clashing[index];
            const bool worksNow = focus.WorksNow(use);
            if (worksNow && !works) count = 0;
            works = works || worksNow;
            if (worksNow != works) continue;
            const ImU32 color = lists[use.list].color;
            const auto end = colors.begin() + count;
            if (count < kMostColors && std::find(colors.begin(), end, color) == end) colors[count++] = color;
        }
        if (count > 0) {
            cap.colors = colors;
            cap.colorCount = count;
        } else if (cap.lit < 0.01f) {
            cap.colorCount = 0;
        }
        const float lit = count == 0 ? 0.0f : works ? 1.0f : kCombinationLit;
        cap.lit += (lit - cap.lit) * UiColor::Clamp01(OverlayMenuTheme::FrameDelta() * 18.0f);
    }

    // Whether the key does something else once more modifiers are held.
    bool HasMore(const int cap, const Focus& focus) {
        if (focus.row >= 0) return false;
        return std::any_of(g_shown.uses, g_shown.uses + g_shown.count, [&](const KeyMap::Use& use) {
            const int modifiers = InputBinding::ModifiersOf(use.binding);
            return focus.IsInList(use) && SameKey(use.binding, cap) && modifiers != focus.modifiers && (modifiers & focus.modifiers) == focus.modifiers;
        });
    }

    // What a key tells about, starting with what it does alone: the chosen list's uses, and others that get in their way.
    std::vector<const KeyMap::Use*> UsesOf(const int cap, const Focus& focus) {
        std::vector<const KeyMap::Use*> uses;
        for (int index = 0; index < g_shown.count; ++index) {
            const KeyMap::Use& use = g_shown.uses[index];
            if (!SameKey(use.binding, cap) || (focus.modifiers != 0 && InputBinding::ModifiersOf(use.binding) != focus.modifiers)) continue;
            if (focus.IsInList(use) || g_shown.clashing[index]) uses.push_back(&use);
        }
        if (std::none_of(uses.begin(), uses.end(), [&](const KeyMap::Use* use) { return focus.IsInList(*use); })) uses.clear();
        std::stable_sort(uses.begin(), uses.end(), [](const KeyMap::Use* left, const KeyMap::Use* right) { return InputBinding::ModifiersOf(left->binding) < InputBinding::ModifiersOf(right->binding); });
        return uses;
    }

    // ---- Drawing -----------------------------------------------------------

    ImU32 TextOn(const ImU32 color) {
        const ImVec4 value = ImGui::ColorConvertU32ToFloat4(color);
        const float luminance = 0.2126f * value.x * value.x + 0.7152f * value.y * value.y + 0.0722f * value.z * value.z;
        return luminance > 0.35f ? IM_COL32(18, 18, 20, 255) : IM_COL32(255, 255, 255, 255);
    }

    void DrawArrow(ImDrawList* draw, const ImVec2 center, const float size, const int code, const ImU32 color) {
        const ImVec2 along = code == VK_LEFT ? ImVec2(-size, 0.0f) : code == VK_RIGHT ? ImVec2(size, 0.0f) : code == VK_UP ? ImVec2(0.0f, -size) : ImVec2(0.0f, size);
        const ImVec2 across(-along.y, along.x);
        draw->AddTriangleFilled(ImVec2(center.x + along.x, center.y + along.y), ImVec2(center.x - along.x * 0.5f + across.x, center.y - along.y * 0.5f + across.y), ImVec2(center.x - along.x * 0.5f - across.x, center.y - along.y * 0.5f - across.y), color);
    }

    // The label as large as every key's, or smaller where it is too long.
    void DrawLabel(ImDrawList* draw, const Cap& cap, const ImRect& bounds, const float unit, const ImU32 color) {
        const ImVec2 center = bounds.GetCenter();
        if (cap.code >= VK_LEFT && cap.code <= VK_DOWN) {
            DrawArrow(draw, center, std::round(unit * 0.14f), cap.code, color);
            return;
        }
        if (cap.label.empty()) return;
        ImFont* font = cap.lit > 0.5f ? OverlayMenuTheme::StrongFont() : ImGui::GetFont();
        const float wanted = std::min({ImGui::GetFontSize(), unit * 0.36f, bounds.GetHeight() * 0.62f});
        const float width = font->CalcTextSizeA(wanted, FLT_MAX, 0.0f, cap.label.c_str()).x;
        const float size = std::floor(wanted * std::min(1.0f, bounds.GetWidth() * 0.82f / std::max(1.0f, width)));
        const ImVec2 text = font->CalcTextSizeA(size, FLT_MAX, 0.0f, cap.label.c_str());
        draw->AddText(font, size, ImVec2(std::floor(center.x - text.x * 0.5f), std::floor(center.y - text.y * 0.5f)), color, cap.label.c_str());
    }

    // Where the large Enter key's upper half ends.
    float EnterSplit(const ImRect& bounds) {
        return std::round(bounds.Min.y + bounds.GetHeight() * 0.48f);
    }

    void FillShape(ImDrawList* draw, const Cap& cap, const ImRect& bounds, const float unit, const float rounding, const ImU32 color) {
        if (!IsTallEnter(cap)) {
            draw->AddRectFilled(bounds.Min, bounds.Max, color, rounding, cap.corners);
            return;
        }
        const float split = EnterSplit(bounds);
        const float lowerLeft = std::round(bounds.Min.x + unit * 0.25f);
        const float left = bounds.Min.x + rounding;
        const float right = bounds.Max.x - rounding;
        draw->PathArcToFast(ImVec2(left, bounds.Min.y + rounding), rounding, 6, 9);
        draw->PathArcToFast(ImVec2(right, bounds.Min.y + rounding), rounding, 9, 12);
        draw->PathArcToFast(ImVec2(right, bounds.Max.y - rounding), rounding, 0, 3);
        draw->PathArcToFast(ImVec2(lowerLeft + rounding, bounds.Max.y - rounding), rounding, 3, 6);
        draw->PathLineTo(ImVec2(lowerLeft, split));
        draw->PathArcToFast(ImVec2(left, split - rounding), rounding, 3, 6);
        draw->PathFillConcave(color);
    }

    // How far each key of a stack lies from the one in front of it. The stack folds up as its colours fade.
    float StackStep(const Cap& cap, const ImRect& bounds, const float unit) {
        // For one to four keys, in shares of a key.
        constexpr float shares[kMostColors] = {0.0f, 0.13f, 0.085f, 0.067f};
        const float share = shares[std::max(cap.colorCount, 1) - 1];
        return std::round(std::min({unit, bounds.GetWidth(), bounds.GetHeight()}) * share) * std::min(1.0f, cap.lit / kCombinationLit);
    }

    // A key in the colour of the list that uses it, with one behind it for each other list that does.
    void FillCap(ImDrawList* draw, const Cap& cap, const ImRect& front, const float step, const float unit, const ImU32 base, const float alpha) {
        const float rounding = cap.corners ? cap.rounding * unit : std::min(Metrics::ControlRounding, unit * 0.16f);
        const int last = std::max(cap.colorCount, 1) - 1;
        for (int index = last; index >= 0; --index) {
            ImRect layer = front;
            layer.Translate(ImVec2(step * static_cast<float>(index), step * static_cast<float>(index)));
            if (index < last) {
                const float line = std::min(1.0f, step);
                FillShape(draw, cap, ImRect(layer.Min, ImVec2(layer.Max.x + line, layer.Max.y + line)), unit, rounding, ScaleAlpha(Palette::WindowBg, alpha));
            }
            FillShape(draw, cap, layer, unit, rounding, ScaleAlpha(Lerp(base, cap.colors[index], cap.lit), alpha));
        }
    }

    ImRect CapBounds(const Cap& cap, const ImVec2 origin, const float unit) {
        const float gap = std::max(2.0f, std::round(unit * 0.08f));
        return ImRect(std::round(origin.x + cap.position.x * unit), std::round(origin.y + cap.position.y * unit), std::round(origin.x + (cap.position.x + cap.size.x) * unit) - gap, std::round(origin.y + (cap.position.y + cap.size.y) * unit) - gap);
    }

    void DrawCap(const Cap& cap, ImRect bounds, const float unit, const Focus& focus, const bool pointed) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float alpha = ImGui::GetStyle().Alpha;
        // A key goes down with the one on the player's desk.
        if (InputBinding::IsKeyDown(cap.code)) bounds.Translate(ImVec2(0.0f, 1.0f));

        // The wheel and the thumb's buttons lie on the mouse itself.
        const bool onMouse = cap.corners == ImDrawFlags_RoundCornersAll;
        if (onMouse) {
            ImRect around = bounds;
            around.Expand(2.0f);
            FillShape(draw, cap, around, unit, cap.rounding * unit + 2.0f, ScaleAlpha(Palette::WindowBg, alpha));
        }
        const ImU32 base = pointed ? Palette::FillHover : onMouse ? Palette::Fill : Palette::BoxBg;
        const float step = StackStep(cap, bounds, unit);
        const float depth = step * static_cast<float>(std::max(cap.colorCount, 1) - 1);
        const ImRect front(bounds.Min, ImVec2(bounds.Max.x - depth, bounds.Max.y - depth));
        FillCap(draw, cap, front, step, unit, base, alpha);
        const ImU32 color = ScaleAlpha(Lerp(Palette::TextFaint, TextOn(Lerp(base, cap.colors[0], cap.lit)), cap.lit), alpha);
        DrawLabel(draw, cap, IsTallEnter(cap) ? ImRect(front.Min, ImVec2(front.Max.x, EnterSplit(front))) : front, unit, color);
        // The mouse is round at its corners, so its marks are in the middle, under a button's number.
        const ImVec2 center = front.GetCenter();
        const ImVec2 mark = cap.corners ? ImVec2(center.x, center.y + (onMouse ? 0.0f : unit * 0.4f)) : ImVec2(front.Max.x - std::round(unit * 0.17f), front.Min.y + std::round(unit * 0.17f));
        if (cap.clashing) {
            const float radius = unit * 0.15f;
            const ImU32 ink = ScaleAlpha(TextOn(Palette::Warning), alpha);
            draw->AddCircleFilled(mark, radius, ScaleAlpha(Palette::Warning, alpha), 20);
            draw->AddLine(ImVec2(mark.x, mark.y - radius * 0.6f), ImVec2(mark.x, mark.y + radius * 0.1f), ink, radius * 0.32f);
            draw->AddCircleFilled(ImVec2(mark.x, mark.y + radius * 0.5f), radius * 0.2f, ink, 8);
        } else if (HasMore(cap.code, focus)) {
            draw->AddCircleFilled(mark, std::max(1.5f, unit * 0.05f), color, 10);
        }
        if (InputBinding::ModifierOf(cap.code) & focus.modifiers) draw->AddRect(ImVec2(bounds.Min.x + 1.0f, bounds.Min.y + 1.0f), ImVec2(bounds.Max.x - 1.0f, bounds.Max.y - 1.0f), ScaleAlpha(Palette::Accent, alpha), std::min(Metrics::ControlRounding, unit * 0.16f), 0, 2.0f);
    }

    // What a key does, over it.
    void KeyTooltip(const std::vector<const KeyMap::Use*>& uses, const ImRect& bounds, const KeyMap::List* lists, const int listCount) {
        const float fontSize = ImGui::GetFontSize();
        // The key is named only where there are combinations to tell apart.
        const bool named = std::any_of(uses.begin(), uses.end(), [](const KeyMap::Use* use) { return InputBinding::ModifiersOf(use->binding) != 0; });
        float keysWidth = 0.0f;
        for (const KeyMap::Use* use : uses)
            keysWidth = std::max(keysWidth, ImGui::CalcTextSize(InputBinding::Name(use->binding).c_str()).x);

        ImGui::SetNextWindowPos(ImVec2(bounds.GetCenter().x, bounds.Min.y - 6.0f), ImGuiCond_Always, ImVec2(0.5f, 1.0f));
        UiWidgets::BeginTooltip();
        for (const KeyMap::Use* use : uses) {
            if (use->list >= listCount) continue;
            const ImVec2 position = ImGui::GetCursorScreenPos();
            const float icon = std::round(fontSize * 1.15f);
            lists[use->list].drawIcon(ImGui::GetWindowDrawList(), use->list, ImVec2(position.x, position.y + std::round((ImGui::GetTextLineHeight() - icon) * 0.5f)), icon);
            const float left = ImGui::GetCursorPosX() + icon + std::round(fontSize * 0.55f);
            ImGui::SetCursorPosX(left);
            if (named) {
                ImGui::PushStyleColor(ImGuiCol_Text, Palette::TextMuted);
                ImGui::TextUnformatted(InputBinding::Name(use->binding).c_str());
                ImGui::PopStyleColor();
                ImGui::SameLine(left + keysWidth + fontSize);
            }
            ImGui::PushStyleColor(ImGuiCol_Text, IsClashing(*use) ? Palette::Warning : Palette::Text);
            ImGui::TextUnformatted(use->action);
            ImGui::PopStyleColor();
            if (*use->place) {
                ImGui::SameLine(0.0f, std::round(fontSize * 0.7f));
                ImGui::PushStyleColor(ImGuiCol_Text, Palette::TextFaint);
                ImGui::TextUnformatted(use->place);
                ImGui::PopStyleColor();
            }
            if (!*use->help) continue;
            ImGui::SetCursorPosX(left);
            ImGui::PushTextWrapPos(left + fontSize * 22.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, Palette::TextMuted);
            ImGui::TextUnformatted(use->help);
            ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
        }
        UiWidgets::EndTooltip();
    }

    // Each click on a key goes on to the next of its rows in the lists that show.
    void ShowNextRow(const int key, std::vector<const KeyMap::Use*> uses, const Focus& focus) {
        std::erase_if(uses, [&](const KeyMap::Use* use) { return !focus.IsInList(*use); });
        auto next = std::find_if(uses.begin(), uses.end(), [&](const KeyMap::Use* use) { return key == g_clickedKey && use->row == g_clickedRow; });
        if (next != uses.end()) ++next;
        g_clickedKey = key;
        g_clickedRow = next != uses.end() ? (*next)->row : uses.front()->row;
        g_clickedAt = ImGui::GetTime();
        g_drawing.wantedRow = g_clickedRow;
    }

    float ChoiceHeight() {
        return std::round(ImGui::GetFontSize() * 1.9f);
    }

    float SpaceUnderChoice() {
        return std::round(ImGui::GetFontSize() * 0.6f);
    }

    // The lists to choose from, after one for all of them.
    void DrawChoice(const KeyMap::List* lists, const int count, int* selected) {
        const float fontSize = ImGui::GetFontSize();
        const float height = ChoiceHeight();
        const float icon = std::round(fontSize * 1.25f);
        const float padding = std::round((height - icon) * 0.5f);
        const float gap = std::round(fontSize * 0.45f);
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(std::round(gap * 0.5f), gap));
        for (int index = -1; index < count; ++index) {
            const char* name = index < 0 ? "All" : lists[index].name;
            const float textLeft = index < 0 ? padding + gap : padding + icon + gap;
            const float width = std::ceil(textLeft + ImGui::CalcTextSize(name).x + gap + padding);
            if (index >= 0) {
                ImGui::SameLine();
                if (ImGui::GetCursorScreenPos().x + width > right) ImGui::NewLine();
            }
            const ImVec2 position = ImGui::GetCursorScreenPos();
            const ImVec2 end(position.x + width, position.y + height);
            ImGui::PushID(index);
            const bool pressed = ImGui::InvisibleButton("##list", ImVec2(width, height));
            const ImGuiID id = ImGui::GetItemID();
            ImGui::PopID();
            const bool hovered = ImGui::IsItemHovered();
            if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (pressed && *selected != index) {
                UiFeedback::Play(UiFeedback::Sound::Click);
                *selected = index;
                g_clickedKey = 0;
            }
            const bool chosen = *selected == index;
            ImDrawList* draw = ImGui::GetWindowDrawList();
            if (chosen || hovered) draw->AddRectFilled(position, end, chosen ? ImGui::GetColorU32(ImGuiCol_Header) : ImGui::GetColorU32(Palette::Fill), Metrics::ControlRounding);
            if (index >= 0) lists[index].drawIcon(draw, index, ImVec2(position.x + padding, position.y + padding), icon);
            draw->AddText(ImVec2(position.x + textLeft, std::floor(position.y + (height - fontSize) * 0.5f)), ImGui::GetColorU32(chosen || hovered ? Palette::Text : Palette::TextMuted), name);
            ImGui::RenderNavCursor(ImRect(position, end), id);
        }
        ImGui::PopStyleVar();
    }

    // Lines the other keys up under the keyboard. Returns how tall the drawing is with them, in keys.
    float PlaceOtherKeys(const float unit) {
        constexpr float height = 0.9f;
        const Arrangement& arrangement = *g_board.arrangement;
        float x = 0.0f;
        float y = arrangement.othersTop;
        for (Cap& cap : g_otherKeys) {
            const float width = ImGui::CalcTextSize(cap.label.c_str()).x / unit + 0.9f;
            if (x > 0.0f && x + width > arrangement.othersWidth) {
                x = 0.0f;
                y += height;
            }
            cap.position = ImVec2(x, y);
            cap.size = ImVec2(width, height);
            x += width;
        }
        return g_otherKeys.empty() ? arrangement.size.y : std::max(arrangement.size.y, y + height);
    }

    void DrawKeys(const KeyMap::List* lists, const int listCount, const int selected) {
        const ImGuiIO& io = ImGui::GetIO();
        const int held = (io.KeyCtrl ? InputBinding::Ctrl : 0) | (io.KeyAlt ? InputBinding::Alt : 0) | (io.KeyShift ? InputBinding::Shift : 0);
        const Focus focus{g_shown.pointedRow, selected, held | g_latched};

        const float width = ImGui::GetContentRegionAvail().x;
        const float unit = width / g_board.arrangement->size.x;
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::InvisibleButton("##keys", ImVec2(width, unit * PlaceOtherKeys(unit)));
        const bool hovered = ImGui::IsItemHovered();

        const Cap* under = nullptr;
        const Cap* down = nullptr;
        const auto each = [&](auto&& visit) {
            for (std::vector<Cap>* caps : {&g_board.caps, &g_otherKeys}) {
                for (Cap& cap : *caps)
                    visit(cap);
            }
        };
        each([&](Cap& cap) {
            ColorCap(cap, lists, listCount, focus);
            if (cap.code == 0) return;
            if (hovered && CapBounds(cap, origin, unit).Contains(io.MousePos)) under = &cap;
            const bool mouseButton = cap.code <= VK_XBUTTON2;
            if (!mouseButton && InputBinding::ModifierOf(cap.code) == 0 && InputBinding::IsKeyDown(cap.code)) down = &cap;
        });

        // The key under the pointer, or the one the player presses on their own keyboard.
        const Cap* pointed = under ? under : down;
        const std::vector<const KeyMap::Use*> uses = pointed ? UsesOf(pointed->code, focus) : std::vector<const KeyMap::Use*>();
        const int modifier = under ? InputBinding::ModifierOf(under->code) : 0;
        const bool clickable = under && (modifier != 0 || !uses.empty());
        each([&](const Cap& cap) { DrawCap(cap, CapBounds(cap, origin, unit), unit, focus, clickable && under == &cap); });

        for (const KeyMap::Use* use : uses)
            g_drawing.marked[use->row] = true;
        if (!uses.empty()) KeyTooltip(uses, CapBounds(*pointed, origin, unit), lists, listCount);
        if (!clickable) return;
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (!pressed) return;
        UiFeedback::Play(UiFeedback::Sound::Click);
        if (modifier != 0)
            g_latched ^= modifier;
        else
            ShowNextRow(under->code, uses, focus);
    }
} // namespace

namespace KeyMap {
    float TallWidth(const float height) {
        const float above = ChoiceHeight() + SpaceUnderChoice() + ImGui::GetStyle().ItemSpacing.y * 2.0f;
        return std::floor((height - above) * kTall.size.x / kTall.size.y);
    }

    void Draw(const List* lists, const int count, int* selected, const bool tall) {
        const int frame = ImGui::GetFrameCount();
        // The keyboard starts anew each time the page opens.
        if (g_drawnFrame != frame - 1) {
            g_latched = 0;
            g_clickedKey = 0;
        }
        g_drawnFrame = frame;

        constexpr double kLitSeconds = 1.8;
        if (g_clickedKey != 0 && ImGui::GetTime() - g_clickedAt < kLitSeconds) g_drawing.marked[g_clickedRow] = true;
        BuildBoard(tall ? kTall : kWide);
        CollectOtherKeys();
        DrawChoice(lists, count, selected);
        ImGui::Dummy(ImVec2(0.0f, SpaceUnderChoice()));
        DrawKeys(lists, count, *selected);
    }

    void BeginRows() {
        g_drawing.count = 0;
        g_drawing.rows = 0;
        g_drawing.pointedRow = -1;
        ImGui::GetCurrentWindow()->RootWindow->StateStorage.SetVoidPtr(LinkKey(), &g_drawing);
    }

    void SetList(const int list) {
        g_drawing.list = list;
    }

    void EndRows() {
        ImGui::GetCurrentWindow()->RootWindow->StateStorage.SetVoidPtr(LinkKey(), nullptr);
        FindClashes(g_drawing);
        g_shown = g_drawing;
        std::fill(std::begin(g_drawing.marked), std::end(g_drawing.marked), false);
        g_drawing.wantedRow = -1;
    }
} // namespace KeyMap
