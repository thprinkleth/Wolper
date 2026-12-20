#include "DetourTransaction.h"

#include <algorithm>
#include <detours.h>

#include "src/Platform/DebugLog.h"
#include "src/Platform/ProcessThreads.h"

namespace {
    // Detours keeps one pending transaction per module.
    SRWLOCK g_transactionLock = SRWLOCK_INIT;

    // Opened before the transaction starts, so this code does not allocate
    // while Detours holds other threads suspended.
    std::vector<HANDLE> OpenOtherThreads() {
        std::vector<HANDLE> threads = ProcessThreads::Open(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | SYNCHRONIZE | THREAD_QUERY_LIMITED_INFORMATION);
        const DWORD current = GetCurrentThreadId();
        const auto self = std::ranges::find_if(threads, [current](const HANDLE thread) { return GetThreadId(thread) == current; });
        if (self != threads.end()) {
            CloseHandle(*self);
            threads.erase(self);
        }
        return threads;
    }
} // namespace

DetourTransaction::DetourTransaction(const char* name, const Threads threads) : name_(name) {
    AcquireSRWLockExclusive(&g_transactionLock);
    if (threads == Threads::All) {
        threads_ = OpenOtherThreads();
        // Detours allocates from the process heap, which the game shares,
        // between suspending threads and while committing. Owning the heap
        // lock first means no suspended thread can hold it.
        heap_ = GetProcessHeap();
        if (!HeapLock(heap_)) heap_ = nullptr;
    }

    error_ = DetourTransactionBegin();
    if (error_ != NO_ERROR) {
        Fail("DetourTransactionBegin", error_);
        return;
    }
    open_ = true;

    error_ = DetourUpdateThread(GetCurrentThread());
    for (const HANDLE thread : threads_) {
        if (error_ != NO_ERROR) break;
        // A thread that already exited cannot be suspended and would fail
        // the whole transaction.
        if (WaitForSingleObject(thread, 0) == WAIT_OBJECT_0) continue;
        error_ = DetourUpdateThread(thread);
    }
    if (error_ != NO_ERROR) Fail("DetourUpdateThread", error_);
}

DetourTransaction::~DetourTransaction() {
    if (open_) DetourTransactionAbort();
    UnlockHeap();
    for (const HANDLE thread : threads_) {
        CloseHandle(thread);
    }
    ReleaseSRWLockExclusive(&g_transactionLock);
}

void DetourTransaction::AttachPointer(void** original, void* detour, const char* hook) {
    if (!open_ || error_ != NO_ERROR) return;
    error_ = DetourAttach(original, detour);
    if (error_ != NO_ERROR) Fail("DetourAttach", error_, hook);
}

void DetourTransaction::DetachPointer(void** original, void* detour, const char* hook) {
    if (!open_ || error_ != NO_ERROR) return;
    error_ = DetourDetach(original, detour);
    if (error_ != NO_ERROR) Fail("DetourDetach", error_, hook);
}

bool DetourTransaction::Commit() {
    if (!open_) return false;
    open_ = false;
    if (error_ != NO_ERROR) {
        DetourTransactionAbort();
        UnlockHeap();
        return false;
    }
    error_ = DetourTransactionCommit();
    UnlockHeap();
    if (error_ != NO_ERROR) Fail("DetourTransactionCommit", error_);
    return error_ == NO_ERROR;
}

void DetourTransaction::UnlockHeap() {
    if (!heap_) return;
    HeapUnlock(heap_);
    heap_ = nullptr;
}

void DetourTransaction::Fail(const char* step, const LONG error, const char* hook) {
    DebugLog::Print("%s detours: %s failed: hook=%s result=%ld", name_, step, hook ? hook : "-", error);
}
