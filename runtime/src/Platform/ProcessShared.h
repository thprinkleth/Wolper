#pragma once

#include <cwchar>
#include <windows.h>

namespace ProcessShared {
    // A zero-filled T that every Wolper module in this process shares, found by name. Null when it cannot be
    // created. The mapping stays open for the process lifetime, so modules loaded later open the same one.
    template<typename T>
    T* Get(const wchar_t* name) {
        wchar_t sectionName[64]{};
        swprintf_s(sectionName, L"Local\\%ls_%lu", name, static_cast<unsigned long>(GetCurrentProcessId()));
        HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(T), sectionName);
        if (!mapping) return nullptr;
        void* view = MapViewOfFile(mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(T));
        if (!view) {
            CloseHandle(mapping);
            return nullptr;
        }
        return static_cast<T*>(view);
    }
} // namespace ProcessShared
