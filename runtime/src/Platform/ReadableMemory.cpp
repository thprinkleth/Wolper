#include "ReadableMemory.h"

#include "src/Hooks/DetourTransaction.h"
#include "src/Platform/DebugLog.h"

namespace {
    using NtAllocateVirtualMemory_t = LONG(NTAPI*)(HANDLE, PVOID*, ULONG_PTR, PSIZE_T, ULONG, ULONG);
    using NtAllocateVirtualMemoryEx_t = LONG(NTAPI*)(HANDLE, PVOID*, PSIZE_T, ULONG, ULONG, PVOID, ULONG);
    using NtFreeVirtualMemory_t = LONG(NTAPI*)(HANDLE, PVOID*, PSIZE_T, ULONG);
    using NtProtectVirtualMemory_t = LONG(NTAPI*)(HANDLE, PVOID*, PSIZE_T, ULONG, PULONG);
    using NtUnmapViewOfSection_t = LONG(NTAPI*)(HANDLE, PVOID);
    using NtUnmapViewOfSectionEx_t = LONG(NTAPI*)(HANDLE, PVOID, ULONG);

    NtAllocateVirtualMemory_t g_allocate = nullptr;
    NtAllocateVirtualMemoryEx_t g_allocateEx = nullptr;
    NtFreeVirtualMemory_t g_free = nullptr;
    NtProtectVirtualMemory_t g_protect = nullptr;
    NtUnmapViewOfSection_t g_unmap = nullptr;
    NtUnmapViewOfSectionEx_t g_unmapEx = nullptr;

    constexpr std::uintptr_t kPageSize = 0x1000;

    bool IsThisProcess(const HANDLE process) noexcept {
        return process == GetCurrentProcess() || GetProcessId(process) == GetCurrentProcessId();
    }

    // The kernel validates these pointers and fails the call for bad ones.
    bool ReadArguments(PVOID* base, PSIZE_T size, std::uintptr_t& address, SIZE_T& bytes) noexcept {
        __try {
            address = reinterpret_cast<std::uintptr_t>(*base);
            bytes = size ? *size : 0;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            return false;
        }
    }

    // Size zero means the whole allocation at the base address.
    void LogArguments(const HANDLE process, PVOID* base, PSIZE_T size) noexcept {
        std::uintptr_t address = 0;
        SIZE_T bytes = 0;
        if (!IsThisProcess(process) || !ReadArguments(base, size, address, bytes) || !address) return;
        if (bytes == 0) {
            ReadableMemory::Detail::LogChange(address, address);
            return;
        }
        // Every page holding a byte of the range, as the kernel rounds it.
        constexpr std::uintptr_t kMaximum = std::numeric_limits<std::uintptr_t>::max();
        const std::uintptr_t last = bytes - 1 > kMaximum - address ? kMaximum : address + (bytes - 1);
        const std::uintptr_t lastPage = last & ~(kPageSize - 1);
        ReadableMemory::Detail::LogChange(address & ~(kPageSize - 1), lastPage > kMaximum - kPageSize ? kMaximum : lastPage + kPageSize);
    }

    // Committing pages that are already committed can change their protection.
    LONG NTAPI HookedNtAllocateVirtualMemory(HANDLE process, PVOID* base, ULONG_PTR zeroBits, PSIZE_T size, ULONG type, ULONG protection) {
        if ((type & MEM_COMMIT) && !ReadableMemory::Detail::IsReadableProtection(protection)) LogArguments(process, base, size);
        return g_allocate(process, base, zeroBits, size, type, protection);
    }

    LONG NTAPI HookedNtAllocateVirtualMemoryEx(HANDLE process, PVOID* base, PSIZE_T size, ULONG type, ULONG protection, PVOID parameters, ULONG parameterCount) {
        if ((type & MEM_COMMIT) && !ReadableMemory::Detail::IsReadableProtection(protection)) LogArguments(process, base, size);
        return g_allocateEx(process, base, size, type, protection, parameters, parameterCount);
    }

    LONG NTAPI HookedNtFreeVirtualMemory(HANDLE process, PVOID* base, PSIZE_T size, ULONG type) {
        LogArguments(process, base, size);
        return g_free(process, base, size, type);
    }

    LONG NTAPI HookedNtProtectVirtualMemory(HANDLE process, PVOID* base, PSIZE_T size, ULONG protection, PULONG previous) {
        if (!ReadableMemory::Detail::IsReadableProtection(protection)) LogArguments(process, base, size);
        return g_protect(process, base, size, protection, previous);
    }

    LONG NTAPI HookedNtUnmapViewOfSection(HANDLE process, PVOID base) {
        if (base && IsThisProcess(process)) ReadableMemory::Detail::LogChange(reinterpret_cast<std::uintptr_t>(base), reinterpret_cast<std::uintptr_t>(base));
        return g_unmap(process, base);
    }

    LONG NTAPI HookedNtUnmapViewOfSectionEx(HANDLE process, PVOID base, ULONG flags) {
        if (base && IsThisProcess(process)) ReadableMemory::Detail::LogChange(reinterpret_cast<std::uintptr_t>(base), reinterpret_cast<std::uintptr_t>(base));
        return g_unmapEx(process, base, flags);
    }

    template<typename Function>
    Function Export(const HMODULE module, const char* name) {
        return reinterpret_cast<Function>(GetProcAddress(module, name));
    }
} // namespace

namespace ReadableMemory {
    bool WatchChanges() {
        Detail::ChangeLog& changes = Detail::g_changes;
        if (changes.watching.load(std::memory_order_acquire)) return true;

        const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (!ntdll) return false;
        g_allocate = Export<NtAllocateVirtualMemory_t>(ntdll, "NtAllocateVirtualMemory");
        g_allocateEx = Export<NtAllocateVirtualMemoryEx_t>(ntdll, "NtAllocateVirtualMemoryEx");
        g_free = Export<NtFreeVirtualMemory_t>(ntdll, "NtFreeVirtualMemory");
        g_protect = Export<NtProtectVirtualMemory_t>(ntdll, "NtProtectVirtualMemory");
        g_unmap = Export<NtUnmapViewOfSection_t>(ntdll, "NtUnmapViewOfSection");
        g_unmapEx = Export<NtUnmapViewOfSectionEx_t>(ntdll, "NtUnmapViewOfSectionEx");
        if (!g_allocate || !g_free || !g_protect || !g_unmap) {
            DebugLog::Print("readable memory watch: ntdll exports missing");
            return false;
        }

        // Other threads may be inside the short syscall stubs being patched.
        DetourTransaction transaction("Readable memory changes", DetourTransaction::Threads::All);
        transaction.Attach(&g_allocate, HookedNtAllocateVirtualMemory, "NtAllocateVirtualMemory");
        if (g_allocateEx) transaction.Attach(&g_allocateEx, HookedNtAllocateVirtualMemoryEx, "NtAllocateVirtualMemoryEx");
        transaction.Attach(&g_free, HookedNtFreeVirtualMemory, "NtFreeVirtualMemory");
        transaction.Attach(&g_protect, HookedNtProtectVirtualMemory, "NtProtectVirtualMemory");
        transaction.Attach(&g_unmap, HookedNtUnmapViewOfSection, "NtUnmapViewOfSection");
        if (g_unmapEx) transaction.Attach(&g_unmapEx, HookedNtUnmapViewOfSectionEx, "NtUnmapViewOfSectionEx");
        const bool attached = transaction.Commit();
        changes.watching.store(attached, std::memory_order_release);
        DebugLog::Print("readable memory watch attached=%d", attached ? 1 : 0);
        return attached;
    }
} // namespace ReadableMemory
