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

    bool IsGamepadCode(int code);
    bool IsValidCode(int code);
    constexpr bool IsValidMenuCode(const int code) {
        // Codes below Backspace (0x08) are mouse buttons, Cancel, or Unbound.
        // The menu toggle handles keyboard messages and gamepad polling only.
        return (code >= 0x08 && code <= 0xFF) || (code >= GamepadFirst && code <= GamepadLast);
    }
    std::string Name(int code);

    // Marks the gamepad state stale once per frame. Gamepads are polled lazily
    // by the next gamepad query, so modules without gamepad bindings never poll.
    void InvalidateGamepad();
    bool IsGamepadConnected();
    bool IsDown(int code);
#ifdef _WIN32
    void ObserveWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
#endif
} // namespace InputBinding
