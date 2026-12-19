#pragma once

#include <atomic>
#include <windows.h>

namespace ModuleState {
    inline std::atomic_bool unloadRequested{false};
    inline std::atomic_bool initializationActive{false};
    inline HMODULE module = nullptr;
} // namespace ModuleState
