#pragma once

#include <vector>
#include <windows.h>

// One Detours transaction. Construction begins it, Commit applies every queued
// change at once, and destruction aborts a transaction that was not committed.
// Transactions in one module run one at a time. Failures are logged by name.
class DetourTransaction {
public:
    enum class Threads {
        // Only the calling thread is updated, as for attaching at startup.
        Current,
        // Every thread of the process is suspended and moved out of patched
        // code, as for removing hooks that other threads may be running. The
        // process heap stays locked until they resume.
        All,
    };

    explicit DetourTransaction(const char* name, Threads threads = Threads::Current);
    ~DetourTransaction();

    DetourTransaction(const DetourTransaction&) = delete;
    DetourTransaction& operator=(const DetourTransaction&) = delete;

    // *original holds the target and receives the trampoline on commit.
    template<typename Original, typename Detour>
    void Attach(Original* original, Detour detour, const char* hook = nullptr) {
        AttachPointer(reinterpret_cast<void**>(original), reinterpret_cast<void*>(detour), hook);
    }

    // *original holds the trampoline and receives the target back on commit.
    template<typename Original, typename Detour>
    void Detach(Original* original, Detour detour, const char* hook = nullptr) {
        DetachPointer(reinterpret_cast<void**>(original), reinterpret_cast<void*>(detour), hook);
    }

    // Returns whether every queued change was applied.
    bool Commit();
    // The first Detours error, or NO_ERROR.
    LONG Error() const {
        return error_;
    }

private:
    void AttachPointer(void** original, void* detour, const char* hook);
    void DetachPointer(void** original, void* detour, const char* hook);
    void Fail(const char* step, LONG error, const char* hook = nullptr);
    void UnlockHeap();

    const char* name_;
    std::vector<HANDLE> threads_;
    // The locked process heap, while other threads may be suspended.
    HANDLE heap_ = nullptr;
    LONG error_ = NO_ERROR;
    bool open_ = false;
};
