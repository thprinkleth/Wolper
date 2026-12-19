#include "EngineTls.h"

#include <subauth.h>

#include "src/Platform/ProcessThreads.h"

namespace {
    struct ClientId {
        HANDLE process;
        HANDLE thread;
    };

    struct ThreadBasicInformation {
        NTSTATUS exitStatus;
        void* tebBaseAddress;
        ClientId clientId;
        ULONG_PTR affinityMask;
        LONG priority;
        LONG basePriority;
    };

    using NtQueryInformationThreadFn = NTSTATUS(NTAPI*)(HANDLE, int, void*, ULONG, ULONG*);

    // The thread of this process that was created first.
    HANDLE OpenMainThread() {
        ULONGLONG earliestCreation = MAXULONGLONG;
        HANDLE mainThread = nullptr;
        for (const HANDLE thread : ProcessThreads::Open(THREAD_QUERY_INFORMATION)) {
            FILETIME creation{}, exit{}, kernel{}, user{};
            if (!GetThreadTimes(thread, &creation, &exit, &kernel, &user)) {
                CloseHandle(thread);
                continue;
            }
            const ULONGLONG timestamp = (static_cast<ULONGLONG>(creation.dwHighDateTime) << 32) | creation.dwLowDateTime;
            if (timestamp >= earliestCreation) {
                CloseHandle(thread);
                continue;
            }
            earliestCreation = timestamp;
            if (mainThread) CloseHandle(mainThread);
            mainThread = thread;
        }
        return mainThread;
    }

    std::uintptr_t FindMainThreadTlsPointer() {
        auto queryThread = reinterpret_cast<NtQueryInformationThreadFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread"));
        if (!queryThread) return 0;

        HANDLE thread = OpenMainThread();
        if (!thread) return 0;

        ThreadBasicInformation information{};
        ULONG returnedLength = 0;
        const NTSTATUS status = queryThread(thread, 0, &information, sizeof(information), &returnedLength);
        CloseHandle(thread);
        if (status != 0 || !information.tebBaseAddress) return 0;

        constexpr std::uintptr_t kThreadLocalStoragePointerOffset = 0x58;
        return *reinterpret_cast<const std::uintptr_t*>(reinterpret_cast<std::uintptr_t>(information.tebBaseAddress) + kThreadLocalStoragePointerOffset);
    }
} // namespace

std::uintptr_t GetXorKey(std::size_t index) {
    static const std::uintptr_t threadTlsPointer = FindMainThreadTlsPointer();
    if (!threadTlsPointer) return 0;

    const std::uintptr_t engineTlsStorage = *reinterpret_cast<const std::uintptr_t*>(threadTlsPointer);
    if (!engineTlsStorage) return 0;

    constexpr std::uintptr_t kEngineKeyTableOffset = 48;
    const std::uintptr_t entryOffset = sizeof(std::uintptr_t) * (index & engineTlsIndexMask);
    return *reinterpret_cast<const std::uintptr_t*>(engineTlsStorage + kEngineKeyTableOffset + entryOffset);
}
