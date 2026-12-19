#pragma once

// The few Win32 names the Direct3D 11 renderers and the runtime's shared headers use beside Direct3D, for the browser
// build only.

#include <pthread.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <cwchar>

#include "d3d11web_win32.h"

#ifndef __cdecl
#define __cdecl
#endif

constexpr DWORD MAX_PATH = 260;

struct HWND__;
using HWND = HWND__*;
using WPARAM = std::uintptr_t;
using LPARAM = std::intptr_t;
using LRESULT = std::intptr_t;
using WNDPROC = LRESULT (*)(HWND, UINT, WPARAM, LPARAM);

inline BOOL QueryPerformanceFrequency(LARGE_INTEGER* frequency) {
    frequency->QuadPart = 1000000000;
    return TRUE;
}

inline BOOL QueryPerformanceCounter(LARGE_INTEGER* counter) {
    counter->QuadPart = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    return TRUE;
}

inline DWORD GetCurrentProcessId() {
    return static_cast<DWORD>(getpid());
}

inline DWORD GetCurrentThreadId() {
    return static_cast<DWORD>(reinterpret_cast<std::uintptr_t>(pthread_self()));
}

inline DWORD GetTempPathW(DWORD length, wchar_t* path) {
    constexpr wchar_t Temp[] = L"/tmp/";
    constexpr DWORD Needed = sizeof(Temp) / sizeof(wchar_t);
    if (length < Needed) return Needed;
    std::wmemcpy(path, Temp, Needed);
    return Needed - 1;
}
