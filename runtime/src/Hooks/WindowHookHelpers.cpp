#include "WindowHookHelpers.h"

#include <atomic>

#include "HookRuntime.h"
#include "src/Platform/DebugLog.h"

namespace {
    constexpr DWORD kVerifyIntervalMs = 500;

    HWND g_hookedWindow = nullptr;
    bool g_hooked = false;
    DWORD g_nextVerifyTick = 0;

    // Posted to the window while another procedure is on top: it reaches the
    // hook only while the procedures above still forward to it.
    std::atomic<UINT> g_chainProbeMessage{0};
    std::atomic<bool> g_chainProbeReceived{false};
    bool g_chainProbePending = false;

    bool Install(const HWND target) {
        SetLastError(ERROR_SUCCESS);
        const auto previous = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(target, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HookRuntime::WndProc)));
        const DWORD installError = GetLastError();
        if (!previous) {
            static DWORD previousInstallError = ERROR_SUCCESS;
            static bool installErrorKnown = false;
            if (!installErrorKnown || installError != previousInstallError) {
                installErrorKnown = true;
                previousInstallError = installError;
                DebugLog::Print("WndProc installation failed: window=%p returnedPrevious=%p error=%lu", target, reinterpret_cast<void*>(previous), static_cast<unsigned long>(installError));
            }
            return false;
        }

        const DWORD now = GetTickCount();
        g_hookedWindow = target;
        g_hooked = true;
        g_chainProbePending = false;
        g_nextVerifyTick = now + kVerifyIntervalMs;
        if (previous == HookRuntime::WndProc) {
            DebugLog::Print("WndProc was already installed for window=%p original=%p", target, reinterpret_cast<void*>(HookRuntime::originalWndProc));
            return true;
        }

        HookRuntime::originalWndProc = previous;
        DebugLog::Print("WndProc installed: window=%p original=%p hook=%p", target, reinterpret_cast<void*>(HookRuntime::originalWndProc), reinterpret_cast<void*>(HookRuntime::WndProc));
        return true;
    }

    // Another procedure on top is fine while it forwards to this hook (another
    // mod's hook, DirectInput, Direct3D). Reinstalling over one that does would
    // make the two forward to each other, so only a probe that did not come
    // back by the next check counts as a lost chain.
    bool ChainLooksLost(const HWND target) {
        if (reinterpret_cast<WNDPROC>(GetWindowLongPtrW(target, GWLP_WNDPROC)) == HookRuntime::WndProc) {
            g_chainProbePending = false;
            return false;
        }

        if (g_chainProbePending) {
            g_chainProbePending = false;
            return !g_chainProbeReceived.load(std::memory_order_acquire);
        }

        UINT probe = g_chainProbeMessage.load(std::memory_order_acquire);
        if (!probe) {
            probe = RegisterWindowMessageW(L"WolperWndProcChainProbe");
            if (!probe) return false;
            g_chainProbeMessage.store(probe, std::memory_order_release);
        }
        g_chainProbeReceived.store(false, std::memory_order_release);
        g_chainProbePending = PostMessageW(target, probe, 0, 0) != FALSE;
        return false;
    }
} // namespace

namespace WindowHookHelpers {
    bool ConsumeChainProbe(const UINT message) {
        const UINT probe = g_chainProbeMessage.load(std::memory_order_acquire);
        if (!probe || message != probe) return false;

        g_chainProbeReceived.store(true, std::memory_order_release);
        return true;
    }

    bool TryHookWndProc() {
        static bool waitStateKnown = false;
        static bool previousGraphicsInitialized = false;
        static HWND previousWindow = nullptr;
        static unsigned int attempts = 0;

        const bool graphicsInitialized = HookRuntime::graphicsInitialized;
        const HWND window = HookRuntime::window;
        if (!graphicsInitialized || !window) {
            if (!waitStateKnown || graphicsInitialized != previousGraphicsInitialized || window != previousWindow) {
                waitStateKnown = true;
                previousGraphicsInitialized = graphicsInitialized;
                previousWindow = window;
                DebugLog::Print("WndProc hook waiting: graphicsInitialized=%d window=%p", graphicsInitialized ? 1 : 0, window);
            }
            return false;
        }

        if (g_hooked && window != g_hookedWindow) {
            DebugLog::Print("WndProc host window changed: previous=%p current=%p", g_hookedWindow, window);
            g_hooked = false;
        }

        if (!g_hooked) {
            ++attempts;
            SetLastError(ERROR_SUCCESS);
            const auto current = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(window, GWLP_WNDPROC));
            const DWORD queryError = GetLastError();
            if (attempts == 1 || attempts % 100 == 0) {
                DebugLog::Print("WndProc hook attempt=%u window=%p currentProc=%p queryError=%lu", attempts, window, reinterpret_cast<void*>(current), static_cast<unsigned long>(queryError));
            }
            return Install(window);
        }

        const DWORD now = GetTickCount();
        if (static_cast<LONG>(now - g_nextVerifyTick) < 0) return true;
        g_nextVerifyTick = now + kVerifyIntervalMs;

        if (!ChainLooksLost(window)) return true;

        DebugLog::Print("WndProc chain lost; reinstalling: window=%p currentProc=%p", window, reinterpret_cast<void*>(GetWindowLongPtrW(window, GWLP_WNDPROC)));
        return Install(window);
    }
} // namespace WindowHookHelpers
