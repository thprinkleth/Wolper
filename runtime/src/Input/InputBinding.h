#pragma once

#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include "src/Input/VirtualKeys.h"
#endif

namespace InputBinding {
    constexpr int Unbound = 0x07;
    constexpr int GamepadFirst = 0x100;

    enum class GamepadButton : int {
        A = GamepadFirst,
        B,
        X,
        Y,
        DpadUp,
        DpadDown,
        DpadLeft,
        DpadRight,
        LeftBumper,
        RightBumper,
        LeftStick,
        RightStick,
        Back,
        Start,
        LeftTrigger,
        RightTrigger,
        Count
    };

    constexpr int GamepadLast = static_cast<int>(GamepadButton::Count) - 1;
    constexpr int CodeCount = GamepadLast + 1;

    // A binding is a key's code, for a combination together with the modifiers held with it. Settings save it as one
    // number, so a single key reads the same in every version.
    constexpr int Ctrl = 0x1000;
    constexpr int Alt = 0x2000;
    constexpr int Shift = 0x4000;
    constexpr int Modifiers = Ctrl | Alt | Shift;

    constexpr int KeyOf(const int binding) {
        return binding & ~Modifiers;
    }
    constexpr int ModifiersOf(const int binding) {
        return binding & Modifiers;
    }

    // A place for every binding in an array of BindingCount.
    constexpr int BindingCount = CodeCount * 8;
    constexpr int Index(const int binding) {
        return KeyOf(binding) + ModifiersOf(binding) / Ctrl * CodeCount;
    }

    // The modifier a key is, or 0.
    int ModifierOf(int key);
    bool IsGamepadCode(int code);
    bool IsValidCode(int binding);
    // The menu toggle handles keyboard messages and gamepad polling only, so no mouse buttons.
    bool IsValidMenuCode(int binding);
    // "Ctrl+Shift+" for the two, as a combination's name starts.
    std::string ModifierNames(int modifiers);
    std::string Name(int binding);
    // "Play (Space)", or only the text while the binding has no key.
    std::string WithKey(const char* text, int binding);

    // Marks the gamepad state stale once per frame. Gamepads are polled lazily
    // by the next gamepad query, so modules without gamepad bindings never poll.
    void InvalidateGamepad();
    bool IsGamepadConnected();
    bool IsKeyDown(int key);
    int HeldModifiers();
    // Whether the last press of the binding's key is meant for it. A press belongs to the binding that names the most of
    // the modifiers it was made with: F also works while Shift is held, unless something listens for Shift+F.
    bool TakesPress(int binding);
    bool IsDown(int binding);

    // Tells when a binding is pressed with the game in front. Ask it every frame.
    class Press {
    public:
        bool Pressed(int binding);

    private:
        bool down_ = false;
    };
#ifdef _WIN32
    // The keyboard layout of the game's window.
    HKL Layout();
    void ObserveWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
#endif
} // namespace InputBinding
