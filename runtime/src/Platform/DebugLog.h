#pragma once

namespace DebugLog {
    inline constexpr bool Enabled = false;

    bool OpenConsole();

    void Print(const char* format, ...);
    void Print(const wchar_t* format, ...);
} // namespace DebugLog
