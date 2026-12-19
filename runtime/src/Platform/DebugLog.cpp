#include "DebugLog.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <mutex>

#ifdef _WIN32
#include <windows.h>

namespace {
    constexpr std::size_t kMessageCapacity = 1536;
    std::once_flag g_consoleOnce;
    std::atomic<HANDLE> g_consoleOutput{INVALID_HANDLE_VALUE};
    bool g_consoleReady = false;

    bool IsValidConsoleHandle(const HANDLE handle) {
        return handle && handle != INVALID_HANDLE_VALUE;
    }

    void WriteConsoleLine(const char* output) {
        const HANDLE console = g_consoleOutput.load(std::memory_order_acquire);
        if (!IsValidConsoleHandle(console) || !output) return;

        const std::size_t length = strnlen_s(output, kMessageCapacity + 160);
        DWORD written = 0;
        WriteConsoleA(console, output, static_cast<DWORD>(length), &written, nullptr);
    }

    void WriteConsoleLine(const wchar_t* output) {
        const HANDLE console = g_consoleOutput.load(std::memory_order_acquire);
        if (!IsValidConsoleHandle(console) || !output) return;

        const std::size_t length = wcsnlen_s(output, kMessageCapacity + 160);
        DWORD written = 0;
        WriteConsoleW(console, output, static_cast<DWORD>(length), &written, nullptr);
    }

    void WritePrefix(char* output, const std::size_t capacity) {
        _snprintf_s(output, capacity, _TRUNCATE, "[Wolper debug][%llu ms][tid %lu] ", static_cast<unsigned long long>(GetTickCount64()), static_cast<unsigned long>(GetCurrentThreadId()));
    }

    void WritePrefix(wchar_t* output, const std::size_t capacity) {
        _snwprintf_s(output, capacity, _TRUNCATE, L"[Wolper debug][%llu ms][tid %lu] ", static_cast<unsigned long long>(GetTickCount64()), static_cast<unsigned long>(GetCurrentThreadId()));
    }
} // namespace

namespace DebugLog {
    bool OpenConsole() {
        if constexpr (!Enabled) return false;

        std::call_once(g_consoleOnce, [] {
            bool attached = AllocConsole() != FALSE;
            if (!attached && GetLastError() == ERROR_ACCESS_DENIED) {
                attached = true;
            }
            if (!attached) return;

            HANDLE output = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
            if (!IsValidConsoleHandle(output)) return;

            SetConsoleTitleW(L"Wolper Debug Console");
            SetConsoleOutputCP(CP_UTF8);
            SetConsoleCP(CP_UTF8);
            SetStdHandle(STD_OUTPUT_HANDLE, output);
            SetStdHandle(STD_ERROR_HANDLE, output);

            FILE* redirected = nullptr;
            freopen_s(&redirected, "CONOUT$", "w", stdout);
            redirected = nullptr;
            freopen_s(&redirected, "CONOUT$", "w", stderr);
            setvbuf(stdout, nullptr, _IONBF, 0);
            setvbuf(stderr, nullptr, _IONBF, 0);

            g_consoleOutput.store(output, std::memory_order_release);
            g_consoleReady = true;
        });
        return g_consoleReady;
    }

    void Print(const char* format, ...) {
        if constexpr (!Enabled) return;
        if (!format) return;

        char message[kMessageCapacity]{};
        va_list arguments;
        va_start(arguments, format);
        _vsnprintf_s(message, _countof(message), _TRUNCATE, format, arguments);
        va_end(arguments);

        char output[kMessageCapacity + 160]{};
        WritePrefix(output, _countof(output));
        strncat_s(output, message, _TRUNCATE);
        strncat_s(output, "\n", _TRUNCATE);
        OutputDebugStringA(output);
        WriteConsoleLine(output);
    }

    void Print(const wchar_t* format, ...) {
        if constexpr (!Enabled) return;
        if (!format) return;

        wchar_t message[kMessageCapacity]{};
        va_list arguments;
        va_start(arguments, format);
        _vsnwprintf_s(message, _countof(message), _TRUNCATE, format, arguments);
        va_end(arguments);

        wchar_t output[kMessageCapacity + 160]{};
        WritePrefix(output, _countof(output));
        wcsncat_s(output, message, _TRUNCATE);
        wcsncat_s(output, L"\n", _TRUNCATE);
        OutputDebugStringW(output);
        WriteConsoleLine(output);
    }
} // namespace DebugLog
#else
// The browser's console is already there: lines go to stdout, which the page logs.
namespace DebugLog {
    bool OpenConsole() {
        return Enabled;
    }

    void Print(const char* format, ...) {
        if constexpr (!Enabled) return;
        if (!format) return;
        va_list arguments;
        va_start(arguments, format);
        std::vprintf(format, arguments);
        va_end(arguments);
        std::printf("\n");
    }

    void Print(const wchar_t* format, ...) {
        if constexpr (!Enabled) return;
        if (!format) return;
        va_list arguments;
        va_start(arguments, format);
        std::vwprintf(format, arguments);
        va_end(arguments);
        std::wprintf(L"\n");
    }
} // namespace DebugLog
#endif
