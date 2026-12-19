#include "ProcessThreads.h"

#include <tlhelp32.h>

namespace {
    using NtGetNextThreadFn = LONG(NTAPI*)(HANDLE process, HANDLE thread, ACCESS_MASK access, ULONG attributes, ULONG flags, PHANDLE next);

    // A toolhelp snapshot lists every thread on the system and maps its section
    // again for each entry: tens of milliseconds per call, on the game thread
    // while the game starts. NtGetNextThread walks only this process.
    bool OpenDirect(const DWORD access, std::vector<HANDLE>& threads) {
        static const auto next = reinterpret_cast<NtGetNextThreadFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtGetNextThread"));
        if (!next) return false;
        HANDLE thread = nullptr;
        while (next(GetCurrentProcess(), thread, access, 0, 0, &thread) >= 0) {
            threads.push_back(thread);
        }
        return true;
    }

    void OpenFromSnapshot(const DWORD access, std::vector<HANDLE>& threads) {
        const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        if (snapshot == INVALID_HANDLE_VALUE) return;
        THREADENTRY32 entry{sizeof(entry)};
        const DWORD process = GetCurrentProcessId();
        for (BOOL found = Thread32First(snapshot, &entry); found; found = Thread32Next(snapshot, &entry)) {
            if (entry.th32OwnerProcessID != process) continue;
            if (HANDLE thread = OpenThread(access, FALSE, entry.th32ThreadID)) threads.push_back(thread);
        }
        CloseHandle(snapshot);
    }
} // namespace

std::vector<HANDLE> ProcessThreads::Open(const DWORD access) {
    std::vector<HANDLE> threads;
    if (!OpenDirect(access, threads)) OpenFromSnapshot(access, threads);
    return threads;
}
