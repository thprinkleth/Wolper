#include "MessagePumpHook.h"

#include "DetourTransaction.h"
#include "HookRuntime.h"
#include "src/Platform/DebugLog.h"

namespace {
    using PeekMessageW_t = BOOL(WINAPI*)(LPMSG, HWND, UINT, UINT, UINT);

    PeekMessageW_t g_originalPeekMessageW = ::PeekMessageW;

    constexpr UINT kQueueTypeFlags = PM_QS_INPUT | PM_QS_POSTMESSAGE | PM_QS_PAINT | PM_QS_SENDMESSAGE;
    // Excluding PM_QS_INPUT stops win32k from scanning input, so no further
    // mouse move or its hit-test and set-cursor messages are generated.
    constexpr UINT kSkipInputFlags = PM_QS_POSTMESSAGE | PM_QS_PAINT | PM_QS_SENDMESSAGE;
    constexpr UINT kUndeferredInput = QS_KEY | QS_MOUSEBUTTON | QS_RAWINPUT;
    // Everything a drain hands out or delivers, apart from mouse moves.
    constexpr UINT kAllButMouseMoves = kUndeferredInput | QS_POSTMESSAGE | QS_ALLPOSTMESSAGE | QS_TIMER | QS_PAINT | QS_HOTKEY | QS_SENDMESSAGE;
    // 250 moves per second stays above common display refresh rates for cursor
    // and UI updates. DirectInput still receives every mouse report.
    constexpr LONGLONG kMouseMoveIntervalMicroseconds = 4000;

    LONGLONG g_mouseMoveIntervalTicks = 0;
    // Only the window thread drains its own queue.
    thread_local LONGLONG g_nextMouseMoveTicks = 0;

    LONGLONG PerformanceTicks() {
        LARGE_INTEGER ticks{};
        QueryPerformanceCounter(&ticks);
        return ticks.QuadPart;
    }

    bool IsHostQueueDrain(const HWND filterWindow, const UINT filterMin, const UINT filterMax, const UINT removeFlags) {
        if (filterWindow || filterMin || filterMax || !(removeFlags & PM_REMOVE) || (removeFlags & kQueueTypeFlags)) return false;
        const HWND host = HookRuntime::window;
        return host && GetWindowThreadProcessId(host, nullptr) == GetCurrentThreadId();
    }

    BOOL WINAPI HookedPeekMessageW(const LPMSG message, const HWND filterWindow, const UINT filterMin, const UINT filterMax, UINT removeFlags) {
        if (!IsHostQueueDrain(filterWindow, filterMin, filterMax, removeFlags)) return g_originalPeekMessageW(message, filterWindow, filterMin, filterMax, removeFlags);

        // Skipped moves stay coalesced by Windows, so the next allowed scan
        // retrieves the latest cursor position.
        if (PerformanceTicks() < g_nextMouseMoveTicks) {
            // The high word is what the queue holds now; the low word only
            // what arrived since the last check.
            const UINT queued = HIWORD(GetQueueStatus(kAllButMouseMoves));
            // PeekMessage takes the desktop's input lock, which other
            // programs hold for milliseconds at a time, so a queue with
            // nothing to hand out is not peeked.
            if (queued == 0) return FALSE;
            if ((queued & kUndeferredInput) == 0) removeFlags |= kSkipInputFlags;
        }

        const BOOL found = g_originalPeekMessageW(message, filterWindow, filterMin, filterMax, removeFlags);
        if (found && message->message == WM_MOUSEMOVE) g_nextMouseMoveTicks = PerformanceTicks() + g_mouseMoveIntervalTicks;
        return found;
    }
} // namespace

namespace MessagePumpHook {
    bool Install() {
        LARGE_INTEGER frequency{};
        QueryPerformanceFrequency(&frequency);
        g_mouseMoveIntervalTicks = frequency.QuadPart * kMouseMoveIntervalMicroseconds / 1000000;

        DetourTransaction transaction("PeekMessageW");
        transaction.Attach(&g_originalPeekMessageW, HookedPeekMessageW);
        const bool attached = transaction.Commit();
        DebugLog::Print("PeekMessageW detour attached=%d trampoline=%p", attached ? 1 : 0, reinterpret_cast<void*>(g_originalPeekMessageW));
        return attached;
    }
} // namespace MessagePumpHook
