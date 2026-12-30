#include "InputBinding.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>

#ifdef _WIN32
#include <Xinput.h>

#include "PlayStationGamepad.h"
#else
#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#endif

namespace {
    std::atomic<std::uint32_t> g_gamepadButtons{0};
    std::atomic_bool g_gamepadConnected{false};
    std::atomic_bool g_gamepadStale{true};

    constexpr int GamepadIndex(int code) {
        return code - InputBinding::GamepadFirst;
    }

#ifdef _WIN32
    using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);

    std::once_flag g_xinputInit;
    XInputGetStateFn g_xinputGetState = nullptr;
    std::atomic<std::uint32_t> g_connectedXInputSlots{0};
    std::atomic<ULONGLONG> g_nextConnectionProbe{0};

    struct SharedKeyboard {
        volatile LONG tracking;
        volatile BYTE down[256];
    };

    SharedKeyboard* Keyboard() {
        static SharedKeyboard* const keyboard = []() -> SharedKeyboard* {
            wchar_t name[96]{};
            swprintf_s(name, L"Local\\WolperKeyboardState-%lu", GetCurrentProcessId());
            const HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(SharedKeyboard), name);
            if (!mapping) return nullptr;
            return static_cast<SharedKeyboard*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedKeyboard)));
        }();
        return keyboard;
    }

    bool FollowsKeyMessages(const int code) {
        switch (code) {
            case VK_LBUTTON:
            case VK_RBUTTON:
            case VK_MBUTTON:
            case VK_XBUTTON1:
            case VK_XBUTTON2:
            case VK_SHIFT:
            case VK_CONTROL:
            case VK_MENU:
            case VK_LSHIFT:
            case VK_RSHIFT:
            case VK_LCONTROL:
            case VK_RCONTROL:
            case VK_LMENU:
            case VK_RMENU:
            case VK_SNAPSHOT:
                return false;
            default:
                return code > 0 && code <= 0xFF;
        }
    }

    void InitializeXInput() {
        constexpr const wchar_t* libraries[] = {
            L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll", L"xinput1_2.dll", L"xinput1_1.dll",
        };
        for (const wchar_t* library : libraries) {
            HMODULE module = LoadLibraryW(library);
            if (!module) continue;
            g_xinputGetState = reinterpret_cast<XInputGetStateFn>(GetProcAddress(module, "XInputGetState"));
            if (g_xinputGetState) return;
            FreeLibrary(module);
        }
    }

    std::uint32_t ReadButtons(const XINPUT_GAMEPAD& gamepad) {
        std::uint32_t result = 0;
        const auto set = [&](InputBinding::GamepadButton button, bool down) {
            if (down) {
                result |= 1u << GamepadIndex(static_cast<int>(button));
            }
        };

        set(InputBinding::GamepadButton::A, (gamepad.wButtons & XINPUT_GAMEPAD_A) != 0);
        set(InputBinding::GamepadButton::B, (gamepad.wButtons & XINPUT_GAMEPAD_B) != 0);
        set(InputBinding::GamepadButton::X, (gamepad.wButtons & XINPUT_GAMEPAD_X) != 0);
        set(InputBinding::GamepadButton::Y, (gamepad.wButtons & XINPUT_GAMEPAD_Y) != 0);
        set(InputBinding::GamepadButton::DpadUp, (gamepad.wButtons & XINPUT_GAMEPAD_DPAD_UP) != 0);
        set(InputBinding::GamepadButton::DpadDown, (gamepad.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) != 0);
        set(InputBinding::GamepadButton::DpadLeft, (gamepad.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) != 0);
        set(InputBinding::GamepadButton::DpadRight, (gamepad.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) != 0);
        set(InputBinding::GamepadButton::LeftBumper, (gamepad.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER) != 0);
        set(InputBinding::GamepadButton::RightBumper, (gamepad.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER) != 0);
        set(InputBinding::GamepadButton::LeftStick, (gamepad.wButtons & XINPUT_GAMEPAD_LEFT_THUMB) != 0);
        set(InputBinding::GamepadButton::RightStick, (gamepad.wButtons & XINPUT_GAMEPAD_RIGHT_THUMB) != 0);
        set(InputBinding::GamepadButton::Back, (gamepad.wButtons & XINPUT_GAMEPAD_BACK) != 0);
        set(InputBinding::GamepadButton::Start, (gamepad.wButtons & XINPUT_GAMEPAD_START) != 0);
        set(InputBinding::GamepadButton::LeftTrigger, gamepad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD);
        set(InputBinding::GamepadButton::RightTrigger, gamepad.bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD);
        return result;
    }

    std::uint32_t PollXInput() {
        std::call_once(g_xinputInit, InitializeXInput);
        if (!g_xinputGetState) {
            g_connectedXInputSlots.store(0, std::memory_order_release);
            return 0;
        }

        // Disconnected slots are probed at most once per second, by one thread.
        const ULONGLONG now = GetTickCount64();
        ULONGLONG nextProbe = g_nextConnectionProbe.load(std::memory_order_relaxed);
        const bool probeDisconnected = now >= nextProbe && g_nextConnectionProbe.compare_exchange_strong(nextProbe, now + 1000, std::memory_order_relaxed);

        std::uint32_t connectedSlots = 0;
        std::uint32_t buttons = 0;
        const std::uint32_t previousConnectedSlots = g_connectedXInputSlots.load(std::memory_order_acquire);
        for (DWORD userIndex = 0; userIndex < XUSER_MAX_COUNT; ++userIndex) {
            const std::uint32_t userMask = 1u << userIndex;
            if (!probeDisconnected && (previousConnectedSlots & userMask) == 0) {
                continue;
            }

            XINPUT_STATE state{};
            if (g_xinputGetState(userIndex, &state) != ERROR_SUCCESS) {
                continue;
            }

            connectedSlots |= userMask;
            buttons |= ReadButtons(state.Gamepad);
        }

        g_connectedXInputSlots.store(connectedSlots, std::memory_order_release);
        return buttons;
    }

    void PollGamepad() {
        const PlayStationGamepad::State playStation = PlayStationGamepad::Read();
        const std::uint32_t buttons = PollXInput() | playStation.buttons;
        g_gamepadConnected.store(playStation.connected || g_connectedXInputSlots.load(std::memory_order_acquire) != 0, std::memory_order_release);
        g_gamepadButtons.store(buttons, std::memory_order_release);
    }

    std::string LayoutCharacter(const int code) {
        // The high bit marks an accent that waits for the next letter.
        const auto character = static_cast<wchar_t>(MapVirtualKeyW(static_cast<UINT>(code), MAPVK_VK_TO_CHAR) & 0x7FFFFFFFu);
        if (character <= L' ') return {};
        char text[4]{};
        const int length = WideCharToMultiByte(CP_UTF8, 0, &character, 1, text, static_cast<int>(sizeof(text)), nullptr, nullptr);
        return std::string(text, static_cast<std::size_t>(length));
    }

    bool KeyDown(const int code) {
        const SharedKeyboard* keyboard = Keyboard();
        if (keyboard && keyboard->tracking && FollowsKeyMessages(code)) return keyboard->down[code] != 0;
        return (GetAsyncKeyState(code) & 0x8000) != 0;
    }
#else
    // The browser's key codes are Windows' virtual-key codes for the keys bindings use.
    std::array<std::atomic_bool, 256> g_down{};

    EM_BOOL OnKey(int type, const EmscriptenKeyboardEvent* event, void*) {
        if (event->keyCode > 0 && event->keyCode < 256) g_down[event->keyCode].store(type == EMSCRIPTEN_EVENT_KEYDOWN);
        return EM_FALSE;
    }

    EM_BOOL OnMouse(int type, const EmscriptenMouseEvent* event, void*) {
        // Mouse 1, 2 and 3 are VK_LBUTTON, VK_RBUTTON and VK_MBUTTON.
        constexpr int codes[3] = {0x01, 0x04, 0x02};
        if (event->button < 3) g_down[codes[event->button]].store(type == EMSCRIPTEN_EVENT_MOUSEDOWN);
        return EM_FALSE;
    }

    EM_BOOL OnBlur(int, const EmscriptenFocusEvent*, void*) {
        for (auto& down : g_down)
            down.store(false);
        return EM_FALSE;
    }

    void TrackInput() {
        static const bool tracking = [] {
            emscripten_set_keydown_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_FALSE, OnKey);
            emscripten_set_keyup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_FALSE, OnKey);
            emscripten_set_mousedown_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_FALSE, OnMouse);
            emscripten_set_mouseup_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_FALSE, OnMouse);
            emscripten_set_blur_callback(EMSCRIPTEN_EVENT_TARGET_WINDOW, nullptr, EM_FALSE, OnBlur);
            return true;
        }();
        (void)tracking;
    }

    // The first standard-mapping pad's buttons, in GamepadButton order: A B X Y, d-pad, bumpers, sticks, back, start,
    // triggers.
    EM_JS(int, ReadPadButtons, (), {
        const pads = navigator.getGamepads ? navigator.getGamepads() : [];
        for (const pad of pads) {
            if (!pad || pad.mapping != 'standard') continue;
            const order = [0, 1, 2, 3, 12, 13, 14, 15, 4, 5, 10, 11, 8, 9, 6, 7];
            let mask = 0;
            for (let bit = 0; bit < order.length; bit++) {
                const button = pad.buttons[order[bit]];
                if (button && button.pressed) mask |= 1 << bit;
            }
            return mask | (1 << 30);
        }
        return 0;
    });

    void PollGamepad() {
        const int read = ReadPadButtons();
        g_gamepadConnected.store((read & (1 << 30)) != 0, std::memory_order_release);
        g_gamepadButtons.store(static_cast<std::uint32_t>(read & ~(1 << 30)), std::memory_order_release);
    }

    // The browser does not tell which layout is in use, so these are the keys of a US keyboard.
    std::string LayoutCharacter(const int code) {
        switch (code) {
            case 0xBA:
                return ";";
            case 0xBB:
                return "=";
            case 0xBC:
                return ",";
            case 0xBD:
                return "-";
            case 0xBE:
                return ".";
            case 0xBF:
                return "/";
            case 0xC0:
                return "`";
            case 0xDB:
                return "[";
            case 0xDC:
                return "\\";
            case 0xDD:
                return "]";
            case 0xDE:
                return "'";
            default:
                return {};
        }
    }

    bool KeyDown(const int code) {
        TrackInput();
        return g_down[code].load();
    }
#endif

    struct NamedKey {
        int code;
        const char* name;
    };

    // Windows names these in the keyboard's language, and calls the arrows by their number pad keys.
    constexpr NamedKey kNamedKeys[] = {
        {0x08, "Backspace"}, {0x09, "Tab"},         {0x0C, "Clear"},      {0x0D, "Enter"},       {0x10, "Shift"},        {0x11, "Ctrl"},       {0x12, "Alt"},      {0x13, "Pause"},     {0x14, "Caps Lock"}, {0x1B, "Esc"},         {0x20, "Space"},     {0x21, "Page Up"},    {0x22, "Page Down"},      {0x23, "End"},   {0x24, "Home"},
        {0x25, "Left"},      {0x26, "Up"},          {0x27, "Right"},      {0x28, "Down"},        {0x2C, "Print Screen"}, {0x2D, "Insert"},     {0x2E, "Delete"},   {0x5B, "Left Win"},  {0x5C, "Right Win"}, {0x5D, "Menu"},        {0x6A, "Num *"},     {0x6B, "Num +"},      {0x6D, "Num -"},          {0x6E, "Num ."}, {0x6F, "Num /"},
        {0x90, "Num Lock"},  {0x91, "Scroll Lock"}, {0xA0, "Left Shift"}, {0xA1, "Right Shift"}, {0xA2, "Left Ctrl"},    {0xA3, "Right Ctrl"}, {0xA4, "Left Alt"}, {0xA5, "Right Alt"}, {0xAD, "Mute"},      {0xAE, "Volume Down"}, {0xAF, "Volume Up"}, {0xB0, "Next Track"}, {0xB1, "Previous Track"}, {0xB2, "Stop"},  {0xB3, "Play / Pause"},
    };

    std::string KeyName(const int code) {
        if ((code >= '0' && code <= '9') || (code >= 'A' && code <= 'Z')) return std::string(1, static_cast<char>(code));
        if (code >= 0x70 && code <= 0x87) return "F" + std::to_string(code - 0x6F);
        if (code >= 0x60 && code <= 0x69) return "Num " + std::to_string(code - 0x60);
        for (const NamedKey& key : kNamedKeys) {
            if (key.code == code) return key.name;
        }
        const std::string character = LayoutCharacter(code);
        return character.empty() ? "Key " + std::to_string(code) : character;
    }

    void EnsureGamepad() {
        if (g_gamepadStale.load(std::memory_order_acquire) && g_gamepadStale.exchange(false, std::memory_order_acq_rel)) PollGamepad();
    }
} // namespace

namespace InputBinding {
    bool IsGamepadCode(const int code) {
        return code >= GamepadFirst && code <= GamepadLast;
    }

    bool IsValidCode(const int code) {
        return code == Unbound || (code > 0 && code <= 0xFF) || IsGamepadCode(code);
    }

    std::string Name(const int code) {
        if (code == 0 || code == Unbound) return "Unbound";
        switch (static_cast<GamepadButton>(code)) {
            case GamepadButton::A:
                return "Gamepad A";
            case GamepadButton::B:
                return "Gamepad B";
            case GamepadButton::X:
                return "Gamepad X";
            case GamepadButton::Y:
                return "Gamepad Y";
            case GamepadButton::DpadUp:
                return "D-pad Up";
            case GamepadButton::DpadDown:
                return "D-pad Down";
            case GamepadButton::DpadLeft:
                return "D-pad Left";
            case GamepadButton::DpadRight:
                return "D-pad Right";
            case GamepadButton::LeftBumper:
                return "Left Bumper";
            case GamepadButton::RightBumper:
                return "Right Bumper";
            case GamepadButton::LeftStick:
                return "Left Stick";
            case GamepadButton::RightStick:
                return "Right Stick";
            case GamepadButton::Back:
                return "View / Back";
            case GamepadButton::Start:
                return "Menu / Start";
            case GamepadButton::LeftTrigger:
                return "Left Trigger";
            case GamepadButton::RightTrigger:
                return "Right Trigger";
            default:
                break;
        }

        switch (code) {
            case VK_LBUTTON:
                return "Mouse 1";
            case VK_RBUTTON:
                return "Mouse 2";
            case VK_MBUTTON:
                return "Mouse 3";
            case VK_XBUTTON1:
                return "Mouse 4";
            case VK_XBUTTON2:
                return "Mouse 5";
            default:
                break;
        }

        return KeyName(code);
    }

    void InvalidateGamepad() {
        g_gamepadStale.store(true, std::memory_order_release);
    }

    bool IsGamepadConnected() {
        EnsureGamepad();
        return g_gamepadConnected.load(std::memory_order_acquire);
    }

    bool IsDown(const int code) {
        if (IsGamepadCode(code)) {
            EnsureGamepad();
            const std::uint32_t mask = 1u << GamepadIndex(code);
            return (g_gamepadButtons.load(std::memory_order_acquire) & mask) != 0;
        }
        if (!IsValidCode(code) || code == Unbound) return false;
        return KeyDown(code);
    }

#ifdef _WIN32
    void ObserveWindowMessage(const HWND window, const UINT message, const WPARAM wParam, const LPARAM) {
        SharedKeyboard* keyboard = Keyboard();
        if (!keyboard) return;
        const bool focusLost = message == WM_KILLFOCUS || message == WM_DESTROY || (message == WM_ACTIVATE && LOWORD(wParam) == WA_INACTIVE) || (message == WM_ACTIVATEAPP && !wParam);
        if (focusLost) {
            InterlockedExchange(&keyboard->tracking, 0);
            return;
        }
        if (message != WM_KEYDOWN && message != WM_SYSKEYDOWN && message != WM_KEYUP && message != WM_SYSKEYUP) return;
        if (!keyboard->tracking) {
            if (GetForegroundWindow() != window) return;
            for (int code = 1; code <= 0xFF; ++code)
                keyboard->down[code] = (GetAsyncKeyState(code) & 0x8000) != 0;
            InterlockedExchange(&keyboard->tracking, 1);
            return;
        }
        const int code = static_cast<int>(wParam & 0xFF);
        if (code != VK_PROCESSKEY) keyboard->down[code] = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    }
#endif
} // namespace InputBinding
