#include "CursorClipHook.h"

#include "DetourTransaction.h"
#include "HookRuntime.h"
#include "src/Platform/DebugLog.h"

namespace {
    using ClipCursor_t = BOOL(WINAPI*)(const RECT*);

    ClipCursor_t g_originalClipCursor = ::ClipCursor;
    // Guards the host clip snapshot; held across ClipCursor so a host request
    // cannot re-lock the cursor between the overlay check and the call.
    SRWLOCK g_lock = SRWLOCK_INIT;
    bool g_overlayCursorActive = false;
    bool g_gameplayCursorActive = false;
    bool g_windowSuspended = false;
    bool g_windowMoving = false;
    bool g_gameplayClipApplied = false;
    RECT g_gameplayClip{};
    bool g_hostClipKnown = false;
    bool g_hostClipped = false;
    RECT g_hostClip{};
    constexpr ULONGLONG kClipRecheckMs = 100;
    ULONGLONG g_nextClipCheck = 0;

    bool CoversVirtualScreen(const RECT& rect) {
        const LONG left = GetSystemMetrics(SM_XVIRTUALSCREEN);
        const LONG top = GetSystemMetrics(SM_YVIRTUALSCREEN);
        return rect.left <= left && rect.top <= top && rect.right >= left + GetSystemMetrics(SM_CXVIRTUALSCREEN) && rect.bottom >= top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    }

    void RememberHostClip() {
        RECT current{};
        if (!g_hostClipKnown && GetClipCursor(&current)) {
            g_hostClipKnown = true;
            g_hostClipped = !CoversVirtualScreen(current);
            g_hostClip = current;
        }
    }

    bool SameRect(const RECT& left, const RECT& right) {
        return left.left == right.left && left.top == right.top && left.right == right.right && left.bottom == right.bottom;
    }

    bool GetGameplayClip(RECT& rect) {
        const HWND window = HookRuntime::window;
        if (!g_gameplayCursorActive || g_overlayCursorActive || g_windowSuspended || g_windowMoving || !window || GetForegroundWindow() != window || IsIconic(window)) return false;
        if (!GetClientRect(window, &rect) || rect.right <= 2 || rect.bottom <= 2) return false;

        POINT topLeft{rect.left + 1, rect.top + 1};
        POINT bottomRight{rect.right - 1, rect.bottom - 1};
        if (!ClientToScreen(window, &topLeft) || !ClientToScreen(window, &bottomRight)) return false;
        rect = {topLeft.x, topLeft.y, bottomRight.x, bottomRight.y};
        return true;
    }

    void UpdateGameplayClip() {
        RECT clip{};
        if (GetGameplayClip(clip)) {
            RememberHostClip();
            RECT current{};
            if (GetClipCursor(&current) && SameRect(current, clip)) {
                g_gameplayClip = clip;
                g_gameplayClipApplied = true;
            } else if (g_originalClipCursor(&clip)) {
                g_gameplayClip = clip;
                g_gameplayClipApplied = true;
            }
            return;
        }
        if (!g_gameplayClipApplied) return;

        const HWND window = HookRuntime::window;
        if (!g_windowSuspended && !g_windowMoving && !g_overlayCursorActive && window && GetForegroundWindow() == window) {
            if (!g_originalClipCursor(g_hostClipped ? &g_hostClip : nullptr)) return;
        } else {
            // Another foreground instance may already have claimed the cursor.
            RECT current{};
            if (!GetClipCursor(&current)) return;
            if (SameRect(current, g_gameplayClip) && !g_originalClipCursor(nullptr)) return;
        }
        g_gameplayClipApplied = false;
    }

    BOOL WINAPI HookedClipCursor(const RECT* rect) {
        AcquireSRWLockExclusive(&g_lock);
        const HWND window = HookRuntime::window;
        const bool foreground = !window || (!g_windowSuspended && !g_windowMoving && GetForegroundWindow() == window && !IsIconic(window));
        RECT current{};
        const bool ownsCurrentClip = !foreground && GetClipCursor(&current) && ((g_gameplayClipApplied && SameRect(current, g_gameplayClip)) || (g_hostClipped && SameRect(current, g_hostClip)));
        g_hostClipKnown = true;
        g_hostClipped = rect != nullptr;
        if (rect) g_hostClip = *rect;
        RECT gameplayClip{};
        const bool gameplayActive = GetGameplayClip(gameplayClip);
        const RECT* effectiveClip = rect;
        if (g_overlayCursorActive)
            effectiveClip = nullptr;
        else if (gameplayActive)
            effectiveClip = &gameplayClip;
        BOOL result = TRUE;
        if (foreground)
            result = g_originalClipCursor(effectiveClip);
        else if (ownsCurrentClip)
            result = g_originalClipCursor(nullptr);
        if (result) {
            g_gameplayClipApplied = gameplayActive;
            if (gameplayActive) g_gameplayClip = gameplayClip;
        }
        ReleaseSRWLockExclusive(&g_lock);
        return result;
    }
} // namespace

namespace CursorClipHook {
    bool Install() {
        DetourTransaction transaction("ClipCursor");
        transaction.Attach(&g_originalClipCursor, HookedClipCursor);
        const bool attached = transaction.Commit();
        DebugLog::Print("ClipCursor detour attached=%d trampoline=%p", attached ? 1 : 0, reinterpret_cast<void*>(g_originalClipCursor));
        return attached;
    }

    void SetOverlayCursorActive(const bool active) {
        AcquireSRWLockExclusive(&g_lock);
        if (active == g_overlayCursorActive) {
            ReleaseSRWLockExclusive(&g_lock);
            return;
        }
        g_overlayCursorActive = active;

        const HWND window = HookRuntime::window;
        if (active) {
            // The host may have clipped before the detour existed.
            if (!g_windowSuspended && window && GetForegroundWindow() == window) {
                RememberHostClip();
                if (g_originalClipCursor(nullptr)) g_gameplayClipApplied = false;
            }
        } else {
            if (!g_windowSuspended && !g_windowMoving && window && GetForegroundWindow() == window) g_originalClipCursor(g_hostClipped ? &g_hostClip : nullptr);
            UpdateGameplayClip();
        }
        const bool hostClipped = g_hostClipped;
        ReleaseSRWLockExclusive(&g_lock);

        DebugLog::Print("overlay cursor clip override changed: active=%d hostClipped=%d", active ? 1 : 0, hostClipped ? 1 : 0);
    }

    void SetGameplayCursorActive(const bool active) {
        AcquireSRWLockExclusive(&g_lock);
        const ULONGLONG now = GetTickCount64();
        const bool settled = active == g_gameplayCursorActive && active == g_gameplayClipApplied;
        if (!settled || now >= g_nextClipCheck) {
            g_gameplayCursorActive = active;
            g_nextClipCheck = now + kClipRecheckMs;
            UpdateGameplayClip();
        }
        ReleaseSRWLockExclusive(&g_lock);
    }

    void HandleWindowMessage(const UINT message, const WPARAM wParam) {
        if (message == WM_MOVE || message == WM_SIZE || message == WM_DISPLAYCHANGE) {
            AcquireSRWLockExclusive(&g_lock);
            g_nextClipCheck = 0;
            ReleaseSRWLockExclusive(&g_lock);
            return;
        }
        if (message != WM_ACTIVATE && message != WM_ACTIVATEAPP && message != WM_KILLFOCUS && message != WM_DESTROY && message != WM_SETFOCUS && message != WM_ENTERSIZEMOVE && message != WM_EXITSIZEMOVE) return;
        AcquireSRWLockExclusive(&g_lock);
        switch (message) {
            case WM_ACTIVATE:
                g_windowSuspended = LOWORD(wParam) == WA_INACTIVE;
                break;
            case WM_ACTIVATEAPP:
                g_windowSuspended = !wParam;
                break;
            case WM_KILLFOCUS:
            case WM_DESTROY:
                g_windowSuspended = true;
                break;
            case WM_SETFOCUS:
                g_windowSuspended = false;
                break;
            case WM_ENTERSIZEMOVE:
                g_windowMoving = true;
                break;
            case WM_EXITSIZEMOVE:
                g_windowMoving = false;
                break;
            default:
                ReleaseSRWLockExclusive(&g_lock);
                return;
        }
        // Activation alone cannot rearm stale gameplay state.
        g_gameplayCursorActive = false;
        UpdateGameplayClip();
        ReleaseSRWLockExclusive(&g_lock);
    }
} // namespace CursorClipHook
