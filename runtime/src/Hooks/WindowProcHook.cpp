#include "HookRuntime.h"

#include "WindowHookHelpers.h"
#include "CursorClipHook.h"
#include "ext/imgui/imgui.h"
#include "src/State/OverlayState.h"
#include "src/Platform/DebugLog.h"
#include "src/Runtime/ProductExtension.h"
#include "src/Input/InputBinding.h"

extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {
    // The scan code whose character messages follow a menu-key press and are
    // consumed with it. Only the window thread uses it.
    UINT g_menuKeyCharacterScan = 0;

    // Swallowing a dead key's messages does not clear the accent retained by
    // the keyboard layout for its next character translation.
    void ClearPendingDeadKey(const HKL layout) {
        BYTE neutralState[256]{};
        wchar_t translated[8]{};
        const UINT spaceScan = MapVirtualKeyExW(VK_SPACE, MAPVK_VK_TO_VSC, layout);
        ToUnicodeEx(VK_SPACE, spaceScan, neutralState, translated, 8, 0, layout);
    }

    const char* KeyboardMessageName(const UINT message) {
        switch (message) {
            case WM_KEYDOWN:
                return "WM_KEYDOWN";
            case WM_SYSKEYDOWN:
                return "WM_SYSKEYDOWN";
            case WM_KEYUP:
                return "WM_KEYUP";
            case WM_SYSKEYUP:
                return "WM_SYSKEYUP";
            default:
                return "other";
        }
    }

    bool IsKeyDown(const UINT message) {
        return message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    }

    bool IsKeyMessage(const UINT message) {
        return IsKeyDown(message) || message == WM_KEYUP || message == WM_SYSKEYUP;
    }

    bool IsCharacterMessage(const UINT message) {
        return message == WM_CHAR || message == WM_SYSCHAR || message == WM_DEADCHAR || message == WM_SYSDEADCHAR;
    }

    bool IsMouseMessage(const UINT message) {
        switch (message) {
            case WM_MOUSEMOVE:
            case WM_NCMOUSEMOVE:
            case WM_MOUSELEAVE:
            case WM_MOUSEHOVER:
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
            case WM_LBUTTONDBLCLK:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONUP:
            case WM_RBUTTONDBLCLK:
            case WM_MBUTTONDOWN:
            case WM_MBUTTONUP:
            case WM_MBUTTONDBLCLK:
            case WM_XBUTTONDOWN:
            case WM_XBUTTONUP:
            case WM_MOUSEWHEEL:
            case WM_MOUSEHWHEEL:
                return true;
            default:
                return false;
        }
    }

    // Clipboard and IME messages go straight to the game, past the overlay.
    bool BypassesOverlay(const UINT message) {
        switch (message) {
            case WM_CLIPBOARDUPDATE:
            case WM_PASTE:
            case WM_IME_SETCONTEXT:
            case WM_IME_NOTIFY:
            case WM_IME_CONTROL:
            case WM_IME_COMPOSITIONFULL:
            case WM_IME_SELECT:
            case WM_IME_CHAR:
            case WM_IME_REQUEST:
            case WM_IME_KEYDOWN:
            case WM_IME_KEYUP:
            case WM_IME_STARTCOMPOSITION:
            case WM_IME_COMPOSITION:
            case WM_IME_ENDCOMPOSITION:
                return true;
            default:
                return false;
        }
    }

    // Tells left and right Shift, Ctrl and Alt apart, as bindings can.
    UINT SidedVirtualKey(const UINT virtualKey, const LPARAM lParam) {
        const UINT scancode = (lParam >> 16) & 0xFF;
        const bool extended = (lParam & (1 << 24)) != 0;
        switch (virtualKey) {
            case VK_SHIFT:
                return MapVirtualKeyW(scancode, MAPVK_VSC_TO_VK_EX);
            case VK_CONTROL:
                return extended ? VK_RCONTROL : VK_LCONTROL;
            case VK_MENU:
                return extended ? VK_RMENU : VK_LMENU;
            default:
                return virtualKey;
        }
    }

    UINT GenericVirtualKey(const UINT virtualKey) {
        switch (virtualKey) {
            case VK_LSHIFT:
            case VK_RSHIFT:
                return VK_SHIFT;
            case VK_LCONTROL:
            case VK_RCONTROL:
                return VK_CONTROL;
            case VK_LMENU:
            case VK_RMENU:
                return VK_MENU;
            default:
                return virtualKey;
        }
    }

    // Lets the cursor clip and key state see every message.
    void ObserveMessage(const HWND window, const UINT message, const WPARAM wParam, const LPARAM lParam) {
        CursorClipHook::HandleWindowMessage(message, wParam);
        InputBinding::ObserveWindowMessage(window, message, wParam, lParam);

        static bool firstWindowMessage = true;
        if (firstWindowMessage) {
            firstWindowMessage = false;
            DebugLog::Print("first hooked WndProc message: window=%p message=0x%04X original=%p", window, message, reinterpret_cast<void*>(HookRuntime::originalWndProc));
        }
    }

    bool IsRebinding() {
        return overlayState.menuRebinding.load(std::memory_order_acquire) && overlayState.menuOpen.load(std::memory_order_acquire);
    }

    // Toggles the menu on the first press of its binding and consumes every
    // message of that press, so the game never sees it.
    bool ConsumeMenuKey(const UINT message, const WPARAM wParam, const LPARAM lParam) {
        // The key of a combination is the game's when it is pressed alone.
        static bool pressedForMenu = false;
        if (!IsKeyMessage(message)) return false;

        const UINT rawVk = static_cast<UINT>(wParam);
        const UINT vk = SidedVirtualKey(rawVk, lParam);
        const UINT genericVk = GenericVirtualKey(vk);
        const UINT scancode = (lParam >> 16) & 0xFF;
        const int menuToggle = overlayKeybinds.menuToggle;
        const int menuKey = InputBinding::KeyOf(menuToggle);
        const bool isMenuKey = menuKey != 0 && menuKey != InputBinding::Unbound && (static_cast<int>(vk) == menuKey || static_cast<int>(genericVk) == menuKey);
        const bool firstKeyDown = IsKeyDown(message) && (lParam & (1LL << 30)) == 0;
        if (isMenuKey && firstKeyDown) pressedForMenu = InputBinding::TakesPress(menuToggle);
        const bool bindingMatches = isMenuKey && pressedForMenu;
        if (IsKeyDown(message) && !bindingMatches) {
            g_menuKeyCharacterScan = 0;
        }
        DebugLog::Print("keyboard message: %s rawVk=%u(0x%02X) normalizedVk=%u(0x%02X) genericVk=%u(0x%02X) scan=0x%02X extended=%d repeat=%d configuredMenu=%d(0x%02X) matches=%d", KeyboardMessageName(message), rawVk, rawVk, vk, vk, genericVk, genericVk, scancode, (lParam & (1 << 24)) != 0 ? 1 : 0, (lParam & (1LL << 30)) != 0 ? 1 : 0, menuToggle, menuToggle, bindingMatches ? 1 : 0);
        if (!bindingMatches) return false;

        if (IsKeyDown(message)) {
            g_menuKeyCharacterScan = scancode;
            const HKL layout = GetKeyboardLayout(0);
            if ((MapVirtualKeyExW(rawVk, MAPVK_VK_TO_CHAR, layout) & 0x80000000u) != 0) {
                ClearPendingDeadKey(layout);
            }
        }
        const bool suppress = IsRebinding();
        if (!suppress && firstKeyDown) {
            const bool open = overlayState.menuOpen.load(std::memory_order_acquire);
            overlayState.menuOpen.store(!open, std::memory_order_release);
            if (!open) CursorClipHook::SetGameplayCursorActive(false);
            DebugLog::Print("menu toggle accepted: previousOpen=%d newOpen=%d", open ? 1 : 0, open ? 0 : 1);
        } else {
            DebugLog::Print("menu binding consumed without toggle: suppress=%d firstKeyDown=%d", suppress ? 1 : 0, firstKeyDown ? 1 : 0);
        }
        return true;
    }

    // A dead key can produce more than one character message for one
    // key-down, so the menu key's scan code is consumed until another key starts.
    bool ConsumeMenuKeyCharacter(const UINT message, const LPARAM lParam) {
        if (!IsCharacterMessage(message) || g_menuKeyCharacterScan == 0) return false;
        if (((lParam >> 16) & 0xFF) != g_menuKeyCharacterScan) {
            g_menuKeyCharacterScan = 0;
            return false;
        }
        if (message == WM_DEADCHAR || message == WM_SYSDEADCHAR) {
            ClearPendingDeadKey(GetKeyboardLayout(0));
        }
        return true;
    }

    // A key pressed while the menu waits for one only becomes the new binding:
    // Alt+F4 does not close the game, nor does Ctrl+F open the search.
    bool ConsumeNewBinding(const UINT message) {
        return IsRebinding() && (IsKeyDown(message) || IsCharacterMessage(message));
    }

    // Escape pressed in the menu stays the menu's until it is let go, so the
    // game does not open its own menu behind it.
    bool ConsumeMenuEscape(const UINT message, const WPARAM wParam, const LPARAM lParam) {
        static bool pressedInMenu = false;
        if (wParam != VK_ESCAPE || (!IsKeyMessage(message) && message != WM_CHAR)) return false;
        const bool firstKeyDown = IsKeyDown(message) && (lParam & (1LL << 30)) == 0;
        if (firstKeyDown) pressedInMenu = overlayState.menuOpen.load(std::memory_order_acquire);
        return pressedInMenu;
    }

    // Outside overlay text fields, Ctrl+V types the clipboard text as
    // character messages.
    bool PasteClipboardAsCharacters(const HWND window, const UINT message, const WPARAM wParam) {
        if (message != WM_KEYDOWN || wParam != 'V' || !(GetKeyState(VK_CONTROL) & 0x8000) || !ImGui::GetCurrentContext()) return false;
        if (ImGui::GetIO().WantTextInput || !OpenClipboard(nullptr)) return false;
        if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
            if (auto* text = static_cast<wchar_t*>(GlobalLock(data))) {
                for (size_t i = 0; text[i] != L'\0'; ++i) {
                    PostMessageW(window, WM_CHAR, text[i], 0);
                }
                GlobalUnlock(data);
            }
        }
        CloseClipboard();
        return true;
    }

    struct ForwardedMessage {
        HWND window;
        UINT message;
        WPARAM wParam;
        LPARAM lParam;
    };

    // The message this thread is passing to the next procedure, innermost first.
    thread_local const ForwardedMessage* t_forwarding = nullptr;

    class ForwardingScope {
    public:
        explicit ForwardingScope(const ForwardedMessage& message) noexcept : outer_(t_forwarding) {
            t_forwarding = &message;
        }
        ~ForwardingScope() {
            t_forwarding = outer_;
        }
        ForwardingScope(const ForwardingScope&) = delete;
        ForwardingScope& operator=(const ForwardingScope&) = delete;

    private:
        const ForwardedMessage* outer_;
    };

    LRESULT ForwardToNextProcedure(const HWND window, const UINT message, const WPARAM wParam, const LPARAM lParam) {
        const ForwardedMessage forwarded{window, message, wParam, lParam};
        const ForwardingScope scope(forwarded);
        return CallWindowProcW(HookRuntime::originalWndProc, window, message, wParam, lParam);
    }

    // Another overlay that subclasses the window and re-hooks whenever it is
    // not on top keeps this hook as its next procedure while this hook still
    // forwards to it, so every message would cycle between the two until the
    // stack overflows. The message coming back proves the cycle.
    bool IsForwardingCycle(const HWND window, const UINT message, const WPARAM wParam, const LPARAM lParam) {
        const ForwardedMessage* const forwarded = t_forwarding;
        if (!forwarded || HookRuntime::originalWndProc == HookRuntime::gameWndProc) return false;
        return forwarded->window == window && forwarded->message == message && forwarded->wParam == wParam && forwarded->lParam == lParam;
    }

    LRESULT BreakForwardingCycle(const HWND window, const UINT message, const WPARAM wParam, const LPARAM lParam) {
        DebugLog::Print("WndProc forwarding cycle: next=%p game=%p", reinterpret_cast<void*>(HookRuntime::originalWndProc), reinterpret_cast<void*>(HookRuntime::gameWndProc));
        if (!HookRuntime::gameWndProc) return DefWindowProcW(window, message, wParam, lParam);

        // Forwarding to the game skips the other overlay, so when this hook is
        // on top the procedure it replaced, which forwards here, goes back on
        // top: every procedure keeps seeing each message once.
        if (reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC)) == HookRuntime::WndProc) {
            SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HookRuntime::originalWndProc));
        }
        HookRuntime::originalWndProc = HookRuntime::gameWndProc;
        return CallWindowProcW(HookRuntime::gameWndProc, window, message, wParam, lParam);
    }
} // namespace

LRESULT __stdcall HookRuntime::WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (WindowHookHelpers::ConsumeChainProbe(message)) return 0;
    if (IsForwardingCycle(hWnd, message, wParam, lParam)) return BreakForwardingCycle(hWnd, message, wParam, lParam);

    ObserveMessage(hWnd, message, wParam, lParam);

    // Raw packets are handled by products or the host. The ImGui Win32 backend
    // does not consume WM_INPUT, and overlay mouse capture does not filter it.
    if (message == WM_INPUT) {
        if (ProductExtension::HandleWndProc(message, wParam, lParam)) return 0;
        return ForwardToNextProcedure(hWnd, message, wParam, lParam);
    }

    if (ConsumeMenuKey(message, wParam, lParam) || ConsumeMenuKeyCharacter(message, lParam) || ConsumeNewBinding(message)) return 0;

    // Decided once, so every stage below routes this message the same way.
    const bool productCapturesInput = ProductExtension::ShouldCaptureInput();
    if (!productCapturesInput && ProductExtension::HandleWndProc(message, wParam, lParam)) {
        DebugLog::Print("window message consumed by product extension: message=0x%04X wParam=0x%llX", message, static_cast<unsigned long long>(wParam));
        return 0;
    }

    if (PasteClipboardAsCharacters(hWnd, message, wParam)) return 0;
    if (BypassesOverlay(message)) return ForwardToNextProcedure(hWnd, message, wParam, lParam);

    const bool overlayActive = ImGui::GetCurrentContext() != nullptr;
    if (overlayActive) {
        const std::lock_guard lock(imguiInputMutex);
        ImGui_ImplWin32_WndProcHandler(hWnd, message, wParam, lParam);
    }

    // Input-capturing overlays receive messages through the host ImGui backend
    // above, then get the opportunity to keep them away from the game.
    if (productCapturesInput && ProductExtension::HandleWndProc(message, wParam, lParam)) {
        DebugLog::Print("window message consumed by input-capturing product extension: message=0x%04X wParam=0x%llX", message, static_cast<unsigned long long>(wParam));
        return 0;
    }

    const bool overlayCapturesMouse = productCapturesInput || overlayState.menuOpen.load(std::memory_order_acquire);
    if (overlayActive && overlayCapturesMouse && IsMouseMessage(message)) return 0;
    if (overlayActive && ConsumeMenuEscape(message, wParam, lParam)) return 0;

    return ForwardToNextProcedure(hWnd, message, wParam, lParam);
}
