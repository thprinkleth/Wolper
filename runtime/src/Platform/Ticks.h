#pragma once

#ifdef _WIN32
#include <windows.h>
#else
#include <chrono>
#endif

#include <cstdint>

namespace Platform {
    // Milliseconds since an arbitrary start, for timeouts and pacing: GetTickCount64 on Windows.
    inline std::uint64_t TickMs() {
#ifdef _WIN32
        return GetTickCount64();
#else
        return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
#endif
    }
} // namespace Platform
