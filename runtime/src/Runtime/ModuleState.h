#pragma once

#include <atomic>
#include <windows.h>

namespace ModuleState {
    inline std::atomic_bool unloadRequested{false};
    inline std::atomic_bool initializationActive{false};
    // The game is exiting and Windows has ended every other thread, while the
    // destructors of statics still run: nothing can be started any more.
    inline std::atomic_bool processEnding{false};
    inline HMODULE module = nullptr;
} // namespace ModuleState
