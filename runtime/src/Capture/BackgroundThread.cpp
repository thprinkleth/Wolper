#include "BackgroundThread.h"

#include <memory>
#include <utility>
#include <windows.h>

namespace {
    DWORD WINAPI Run(void* raw) {
        const std::unique_ptr<std::function<void()>> work(static_cast<std::function<void()>*>(raw));
        (*work)();
        return 0;
    }
} // namespace

namespace Capture {
    bool StartBackgroundThread(std::function<void()> work) {
        // The DLL stays loaded from the first thread on, so none can lose its code.
        static const bool pinned = [] {
            HMODULE module = nullptr;
            return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&Run), &module) != FALSE;
        }();
        if (!pinned) return false;
        auto held = std::make_unique<std::function<void()>>(std::move(work));
        const HANDLE thread = CreateThread(nullptr, 0, Run, held.get(), 0, nullptr);
        if (!thread) return false;
        held.release();
        CloseHandle(thread);
        return true;
    }

    void YieldToGame() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        // Else Windows lifts it above the game's threads each time it has waited.
        SetThreadPriorityBoost(GetCurrentThread(), TRUE);
    }
} // namespace Capture
