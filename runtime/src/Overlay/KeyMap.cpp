#include "KeyMap.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

#include "src/Input/InputBinding.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiColor.h"
#include "src/Overlay/UiWidgets.h"

namespace {
    namespace Palette = OverlayMenuTheme::Palette;

    // What the whole drawing measures, in widths of a letter's key.
    constexpr float kBoardWidth = 27.0f;
    constexpr float kBoardHeight = 6.25f;
    constexpr float kNavigationLeft = 15.25f;
    constexpr float kNumpadLeft = 18.5f;
    constexpr float kMouseLeft = 24.0f;
    // The main block stands a quarter key under the function keys.
    constexpr float kMainTop = 1.25f;

    // One key, or a button of the mouse. A part without a code only
    // completes the drawing.
    struct Cap {
        ImVec2 position;
        ImVec2 size;
        int code = 0;
        std::string label;
        // Zero rounds every corner as a key's.
        ImDrawFlags corners = 0;
        float rounding = 0.0f;
    };

    struct Board {
        HKL layout = nullptr;
        // The large Enter key, whose upper half is wider than its lower one.
        bool tallEnter = false;
        std::vector<Cap> caps;
    };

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

        // The keys whose letters depend on the player's layout, by where they
        // are on the keyboard.
        void Letters(const std::initializer_list<UINT> scanCodes, const float width = 1.0f) {
            for (const UINT scanCode : scanCodes) {
                const int code = static_cast<int>(MapVirtualKeyW(scanCode, MAPVK_VSC_TO_VK));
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

    // Keyboards sold for these languages have no key between the left Shift
    // and the letters, and a flat Enter.
    bool HasFlatEnter(const HKL layout) {
        const WORD language = LOWORD(reinterpret_cast<std::uintptr_t>(layout));
        if (language == MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US)) return true;
        const WORD primary = PRIMARYLANGID(language);
        return primary == LANG_CHINESE || primary == LANG_KOREAN || primary == LANG_THAI || primary == LANG_VIETNAMESE;
    }

    void AddKeyboard(Board& board) {
        Line functions(board, 0.0f, 0.0f);
        functions.Key(VK_ESCAPE, "Esc");
        functions.Skip(1.0f);
        functions.Keys({{VK_F1, "F1"}, {VK_F2, "F2"}, {VK_F3, "F3"}, {VK_F4, "F4"}});
        functions.Skip(0.5f);
        functions.Keys({{VK_F5, "F5"}, {VK_F6, "F6"}, {VK_F7, "F7"}, {VK_F8, "F8"}});
        functions.Skip(0.5f);
        functions.Keys({{VK_F9, "F9"}, {VK_F10, "F10"}, {VK_F11, "F11"}, {VK_F12, "F12"}});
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
            middle.Letters({0x2B});
            Line(board, 13.75f, kMainTop + 1.0f).Key(VK_RETURN, "Enter", 1.25f, 2.0f);
        } else {
            middle.Key(VK_RETURN, "Enter", 2.25f);
        }

        Line lower(board, 0.0f, kMainTop + 3.0f);
        lower.Key(VK_LSHIFT, "Shift", board.tallEnter ? 1.25f : 2.25f);
        if (board.tallEnter) lower.Letters({0x56});
        lower.Letters({0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35});
        lower.Key(VK_RSHIFT, "Shift", 2.75f);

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
        Line(board, kNumpadLeft, kMainTop).Keys({{VK_NUMLOCK, "Num"}, {VK_DIVIDE, "/"}, {VK_MULTIPLY, "*"}, {VK_SUBTRACT, "-"}});
        Line first(board, kNumpadLeft, kMainTop + 1.0f);
        first.Keys({{VK_NUMPAD7, "7"}, {VK_NUMPAD8, "8"}, {VK_NUMPAD9, "9"}});
        first.Key(VK_ADD, "+", 1.0f, 2.0f);
        Line(board, kNumpadLeft, kMainTop + 2.0f).Keys({{VK_NUMPAD4, "4"}, {VK_NUMPAD5, "5"}, {VK_NUMPAD6, "6"}});
        Line third(board, kNumpadLeft, kMainTop + 3.0f);
        third.Keys({{VK_NUMPAD1, "1"}, {VK_NUMPAD2, "2"}, {VK_NUMPAD3, "3"}});
        third.Key(VK_RETURN, "Enter", 1.0f, 2.0f);
        Line last(board, kNumpadLeft, kMainTop + 4.0f);
        last.Key(VK_NUMPAD0, "0", 2.0f);
        last.Key(VK_DECIMAL, ".");
    }

    // The two buttons over the palm rest, with the wheel between them and the
    // thumb's buttons at the left edge.
    void AddMouse(Board& board) {
        constexpr float top = 0.6f;
        board.caps.push_back({ImVec2(kMouseLeft, top), ImVec2(1.5f, 2.2f), VK_LBUTTON, "Left", ImDrawFlags_RoundCornersTopLeft, 1.2f});
        board.caps.push_back({ImVec2(kMouseLeft + 1.5f, top), ImVec2(1.5f, 2.2f), VK_RBUTTON, "Right", ImDrawFlags_RoundCornersTopRight, 1.2f});
        board.caps.push_back({ImVec2(kMouseLeft, top + 2.2f), ImVec2(3.0f, 2.85f), 0, "", ImDrawFlags_RoundCornersBottom, 1.4f});
        board.caps.push_back({ImVec2(kMouseLeft + 1.2f, top + 0.45f), ImVec2(0.6f, 1.2f), VK_MBUTTON, "", ImDrawFlags_RoundCornersAll, 0.3f});
        board.caps.push_back({ImVec2(kMouseLeft + 0.1f, top + 2.4f), ImVec2(0.6f, 0.9f), VK_XBUTTON2, "", ImDrawFlags_RoundCornersAll, 0.2f});
        board.caps.push_back({ImVec2(kMouseLeft + 0.1f, top + 3.3f), ImVec2(0.6f, 0.9f), VK_XBUTTON1, "", ImDrawFlags_RoundCornersAll, 0.2f});
    }

    const Board& PlayersBoard() {
        static Board board;
        const HKL layout = GetKeyboardLayout(0);
        if (!board.caps.empty() && board.layout == layout) return board;
        board = {layout, !HasFlatEnter(layout), {}};
        AddKeyboard(board);
        AddNavigation(board);
        AddNumpad(board);
        AddMouse(board);
        return board;
    }

    bool SameKey(const int code, const int cap) {
        switch (code) {
            case VK_SHIFT:
                return cap == VK_LSHIFT || cap == VK_RSHIFT;
            case VK_CONTROL:
                return cap == VK_LCONTROL || cap == VK_RCONTROL;
            case VK_MENU:
                return cap == VK_LMENU || cap == VK_RMENU;
            default:
                return code == cap;
        }
    }

    // A row whose key another one has too says so with a mark, and names the
    // other one while the pointer rests on it.
    void MarkSharedRows(const KeyMap::Keys& keys) {
        const float radius = std::round(ImGui::GetFontSize() * 0.22f);
        for (int index = 0; index < keys.count; ++index) {
            const KeyMap::Key& key = keys.keys[index];
            if (key.code == InputBinding::Unbound) continue;
            std::string others;
            for (int other = 0; other < keys.count; ++other) {
                if (other == index || keys.keys[other].code != key.code) continue;
                others += others.empty() ? "Same key as: " : ", ";
                others += keys.keys[other].action;
            }
            if (others.empty()) continue;
            ImGui::GetWindowDrawList()->AddCircleFilled(key.mark, radius, ImGui::GetColorU32(Palette::Warning), 16);
            if (key.pointed) UiWidgets::Tooltip(others.c_str());
        }
    }

    ImU32 CapColor(const Cap& cap, const int uses, const bool lit) {
        if (uses > 1) return Palette::Warning;
        if (uses == 1) return lit ? Palette::AccentBright : Palette::Accent;
        // The wheel and the thumb's buttons lie on the mouse itself.
        return cap.corners == ImDrawFlags_RoundCornersAll ? Palette::Fill : Palette::BoxBg;
    }

    void DrawArrow(ImDrawList* draw, const ImVec2 center, const float size, const int code, const ImU32 color) {
        const ImVec2 along = code == VK_LEFT ? ImVec2(-size, 0.0f) : code == VK_RIGHT ? ImVec2(size, 0.0f) : code == VK_UP ? ImVec2(0.0f, -size) : ImVec2(0.0f, size);
        const ImVec2 across(-along.y, along.x);
        draw->AddTriangleFilled(ImVec2(center.x + along.x, center.y + along.y), ImVec2(center.x - along.x * 0.5f + across.x, center.y - along.y * 0.5f + across.y), ImVec2(center.x - along.x * 0.5f - across.x, center.y - along.y * 0.5f - across.y), color);
    }

    // The label as large as every key's, or smaller where it is too long.
    void DrawLabel(ImDrawList* draw, const Cap& cap, const ImRect& bounds, const float unit, const bool used) {
        const ImU32 color = ImGui::GetColorU32(used ? Palette::OnAccent : Palette::TextFaint);
        const ImVec2 center = bounds.GetCenter();
        if (cap.code >= VK_LEFT && cap.code <= VK_DOWN) {
            DrawArrow(draw, center, std::round(unit * 0.14f), cap.code, color);
            return;
        }
        if (cap.label.empty()) return;
        ImFont* font = used ? OverlayMenuTheme::StrongFont() : ImGui::GetFont();
        const float wanted = std::min(ImGui::GetFontSize(), unit * 0.36f);
        const float width = font->CalcTextSizeA(wanted, FLT_MAX, 0.0f, cap.label.c_str()).x;
        const float size = std::floor(wanted * std::min(1.0f, bounds.GetWidth() * 0.82f / std::max(1.0f, width)));
        const ImVec2 text = font->CalcTextSizeA(size, FLT_MAX, 0.0f, cap.label.c_str());
        draw->AddText(font, size, ImVec2(std::floor(center.x - text.x * 0.5f), std::floor(center.y - text.y * 0.5f)), color, cap.label.c_str());
    }

    void DrawBoard(const Board& board, const KeyMap::Keys& keys, const ImVec2 origin, const float unit) {
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float gap = std::max(2.0f, std::round(unit * 0.08f));
        const float keyRounding = std::min(OverlayMenuTheme::Metrics::ControlRounding, unit * 0.16f);
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const Cap* pointed = nullptr;
        for (const Cap& cap : board.caps) {
            const ImVec2 minimum(std::round(origin.x + cap.position.x * unit), std::round(origin.y + cap.position.y * unit));
            const ImRect bounds(minimum, ImVec2(std::round(origin.x + (cap.position.x + cap.size.x) * unit) - gap, std::round(origin.y + (cap.position.y + cap.size.y) * unit) - gap));
            int uses = 0;
            bool lit = false;
            for (int index = 0; index < keys.count; ++index) {
                if (cap.code == 0 || !SameKey(keys.keys[index].code, cap.code)) continue;
                ++uses;
                lit = lit || keys.keys[index].pointed;
            }
            if (ImGui::IsWindowHovered() && bounds.Contains(mouse)) pointed = uses > 0 ? &cap : nullptr;
            const ImU32 color = ImGui::GetColorU32(CapColor(cap, uses, lit || pointed == &cap));
            const float rounding = cap.corners ? cap.rounding * unit : keyRounding;
            draw->AddRectFilled(bounds.Min, bounds.Max, color, rounding, cap.corners);
            if (board.tallEnter && cap.code == VK_RETURN && cap.size.x > 1.0f) draw->AddRectFilled(ImVec2(std::round(bounds.Min.x - unit * 0.25f), bounds.Min.y), ImVec2(bounds.Max.x, std::round(origin.y + (cap.position.y + 1.0f) * unit) - gap), color, keyRounding);
            DrawLabel(draw, cap, bounds, unit, uses > 0);
        }
        if (!pointed) return;
        std::string actions;
        for (int index = 0; index < keys.count; ++index) {
            if (!SameKey(keys.keys[index].code, pointed->code)) continue;
            if (!actions.empty()) actions += "\n";
            actions += keys.keys[index].action;
        }
        UiWidgets::Tooltip(actions.c_str());
    }
} // namespace

namespace KeyMap {
    void Begin() {
        static Keys keys;
        keys = {};
        ImGui::GetStateStorage()->SetVoidPtr(StorageKey(), &keys);
    }

    void End() {
        const auto* keys = static_cast<const Keys*>(ImGui::GetStateStorage()->GetVoidPtr(StorageKey()));
        ImGui::GetStateStorage()->SetVoidPtr(StorageKey(), nullptr);
        if (!keys || UiWidgets::ReadingForSearch()) return;
        MarkSharedRows(*keys);

        const float fontSize = ImGui::GetFontSize();
        ImGui::Dummy(ImVec2(0.0f, std::round(fontSize * 1.2f)));
        UiWidgets::TitleLine("Your keyboard and mouse");
        const float narrow = fontSize * 1.6f;
        const float unit = std::floor(std::min(ImGui::GetContentRegionAvail().x / kBoardWidth, std::max(narrow, UiWidgets::PageRoom() / kBoardHeight)));
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        DrawBoard(PlayersBoard(), *keys, origin, unit);
        ImGui::Dummy(ImVec2(unit * kBoardWidth, unit * kBoardHeight));
    }
} // namespace KeyMap
