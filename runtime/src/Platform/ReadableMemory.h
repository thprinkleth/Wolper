#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <windows.h>

namespace ReadableMemory {
    // Hooks the ntdll calls that free, decommit, unmap or protect this
    // process's memory so they log the ranges they change. Until it succeeds,
    // nothing is remembered beyond one RegionCache.
    bool WatchChanges();

    namespace Detail {
        struct Region {
            std::uintptr_t begin;
            std::uintptr_t end;
        };

        inline bool IsReadableProtection(const DWORD protection) noexcept {
            if ((protection & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
            switch (protection & 0xFFu) {
                case PAGE_READONLY:
                case PAGE_READWRITE:
                case PAGE_WRITECOPY:
                case PAGE_EXECUTE_READ:
                case PAGE_EXECUTE_READWRITE:
                case PAGE_EXECUTE_WRITECOPY:
                    return true;
                default:
                    return false;
            }
        }

        // A range of pages that may have stopped being readable. An empty
        // range releases, decommits or unmaps the allocation at begin.
        struct Change {
            // Its log position plus one once written, zero while it is written.
            std::atomic<std::uint64_t> sequence{0};
            std::atomic<std::uintptr_t> begin{0};
            std::atomic<std::uintptr_t> end{0};
        };

        // Every change in call order. A change is published before the call
        // that makes it runs, so a reader that has applied every published
        // entry trusts nothing that is already gone.
        struct ChangeLog {
            std::array<Change, 4096> entries;
            std::atomic<std::uint64_t> claimed{0};
            std::atomic<bool> watching{false};
        };
        inline ChangeLog g_changes;
        inline constexpr std::uint64_t kLogSize = std::tuple_size_v<decltype(ChangeLog::entries)>;

        // Lock free, because callers include threads that Detours suspends.
        inline void LogChange(const std::uintptr_t begin, const std::uintptr_t end) noexcept {
            const std::uint64_t position = g_changes.claimed.fetch_add(1, std::memory_order_acq_rel);
            Change& entry = g_changes.entries[position % kLogSize];
            entry.sequence.store(0, std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_release);
            entry.begin.store(begin, std::memory_order_relaxed);
            entry.end.store(end, std::memory_order_relaxed);
            entry.sequence.store(position + 1, std::memory_order_release);
        }

        struct KnownRegion {
            Region region;
            std::uintptr_t allocationBase;
            std::uint64_t used;
        };

        // Readable regions this thread verified, sorted by start and disjoint.
        // They stay trusted until the change log names their pages, so a poll
        // over known objects makes no query. VirtualQuery scans from the
        // queried page to the end of the region, about 1.4 us per MB, and the
        // game heap holds objects in regions hundreds of MB long: renewing
        // those every second cost each module about 2 ms per second in a
        // 2026-10-19 match capture.
        struct KnownRegions {
            std::array<KnownRegion, 256> entries;
            std::size_t count = 0;
            // Log positions before this one are applied.
            std::uint64_t applied = 0;
            std::uint64_t uses = 0;
        };
        inline thread_local KnownRegions t_known;

        inline KnownRegion* Containing(KnownRegions& known, const std::uintptr_t address) noexcept {
            KnownRegion* const begin = known.entries.data();
            KnownRegion* const after = std::upper_bound(begin, begin + known.count, address, [](const std::uintptr_t value, const KnownRegion& entry) { return value < entry.region.begin; });
            if (after == begin) return nullptr;
            KnownRegion* const candidate = after - 1;
            return address < candidate->region.end ? candidate : nullptr;
        }

        // A whole allocation goes with its base. A page range keeps the parts
        // of each region outside it.
        inline void Forget(KnownRegions& known, const std::uintptr_t begin, const std::uintptr_t end) noexcept {
            KnownRegion* const first = known.entries.data();
            KnownRegion* const last = first + known.count;
            if (begin == end) {
                const KnownRegion* const holder = Containing(known, begin);
                const std::uintptr_t allocation = holder ? holder->allocationBase : begin;
                known.count = static_cast<std::size_t>(std::remove_if(first, last, [&](const KnownRegion& entry) { return entry.allocationBase == allocation || entry.allocationBase == begin; }) - first);
                return;
            }

            // Disjoint entries sorted by start are sorted by end as well.
            KnownRegion* const overlapBegin = std::upper_bound(first, last, begin, [](const std::uintptr_t value, const KnownRegion& entry) { return value < entry.region.end; });
            KnownRegion* const overlapEnd = std::lower_bound(overlapBegin, last, end, [](const KnownRegion& entry, const std::uintptr_t value) { return entry.region.begin < value; });
            if (overlapBegin == overlapEnd) return;

            std::array<KnownRegion, 2> pieces{};
            std::size_t pieceCount = 0;
            if (overlapBegin->region.begin < begin) {
                pieces[pieceCount] = *overlapBegin;
                pieces[pieceCount++].region.end = begin;
            }
            if ((overlapEnd - 1)->region.end > end) {
                pieces[pieceCount] = *(overlapEnd - 1);
                pieces[pieceCount++].region.begin = end;
            }
            const auto removed = static_cast<std::size_t>(overlapEnd - overlapBegin);
            // A full table drops the piece after the range instead of evicting.
            if (pieceCount > removed && known.count == known.entries.size()) --pieceCount;

            if (pieceCount > removed) {
                std::move_backward(overlapEnd, last, last + 1);
            } else {
                std::move(overlapEnd, last, overlapBegin + pieceCount);
            }
            std::copy_n(pieces.data(), pieceCount, overlapBegin);
            known.count = known.count + pieceCount - removed;
        }

        // Returns false while an earlier change is still being written or was
        // overwritten before this thread read it, when its regions must not
        // be used.
        inline bool ApplyChanges(KnownRegions& known) noexcept {
            const std::uint64_t claimed = g_changes.claimed.load(std::memory_order_acquire);
            if (claimed - known.applied > kLogSize) {
                // The log no longer holds every change this thread missed.
                known.count = 0;
                known.applied = claimed - kLogSize;
            }
            for (; known.applied != claimed; ++known.applied) {
                const std::uint64_t expected = known.applied + 1;
                const Change& entry = g_changes.entries[known.applied % kLogSize];
                const std::uint64_t sequence = entry.sequence.load(std::memory_order_acquire);
                const std::uintptr_t begin = entry.begin.load(std::memory_order_relaxed);
                const std::uintptr_t end = entry.end.load(std::memory_order_relaxed);
                std::atomic_thread_fence(std::memory_order_acquire);
                if (sequence == expected && entry.sequence.load(std::memory_order_relaxed) == expected) {
                    Forget(known, begin, end);
                    continue;
                }
                // An entry a later change overwrote is lost, so everything goes;
                // one still being written is applied by a later call.
                if (sequence >= expected) known.count = 0;
                return false;
            }
            return true;
        }

        // Replaces the entries the fresh region overlaps, which it supersedes.
        inline void RememberKnown(KnownRegions& known, const Region region, const std::uintptr_t allocationBase) noexcept {
            if (known.count == known.entries.size()) {
                KnownRegion* const leastUsed = std::min_element(known.entries.data(), known.entries.data() + known.count, [](const KnownRegion& left, const KnownRegion& right) { return left.used < right.used; });
                std::move(leastUsed + 1, known.entries.data() + known.count, leastUsed);
                --known.count;
            }
            KnownRegion* const begin = known.entries.data();
            KnownRegion* const end = begin + known.count;
            KnownRegion* const first = std::upper_bound(begin, end, region.begin, [](const std::uintptr_t value, const KnownRegion& entry) { return value < entry.region.end; });
            KnownRegion* const last = std::lower_bound(first, end, region.end, [](const KnownRegion& entry, const std::uintptr_t value) { return entry.region.begin < value; });
            if (first == last) {
                std::move_backward(first, end, end + 1);
                ++known.count;
            } else if (last - first > 1) {
                std::move(last, end, first + 1);
                known.count -= static_cast<std::size_t>(last - first) - 1;
            }
            *first = {region, allocationBase, ++known.uses};
        }
    } // namespace Detail

    // Validates committed, readable address ranges before raw engine reads.
    // Every VirtualQuery is a kernel transition, while engine objects cluster in
    // a handful of allocator regions, so validated regions are remembered. The
    // cache is only as fresh as the synchronous pass that owns it: reset it at
    // the start of every scan and never carry it across frames. Behind it,
    // regions this thread verified stay trusted until the memory changes.
    class RegionCache {
    public:
        void Reset() noexcept {
            count_ = 0;
            next_ = 0;
        }

        // Returns the end of the readable region containing address, or zero.
        std::uintptr_t RegionEnd(const std::uintptr_t address) noexcept {
            for (std::size_t index = 0; index < count_; ++index) {
                if (address >= regions_[index].begin && address < regions_[index].end) return regions_[index].end;
            }

            Detail::KnownRegions& known = Detail::t_known;
            const bool trusted = Detail::g_changes.watching.load(std::memory_order_acquire) && Detail::ApplyChanges(known);
            if (trusted) {
                if (Detail::KnownRegion* const entry = Detail::Containing(known, address)) {
                    entry->used = ++known.uses;
                    Remember(entry->region);
                    return entry->region.end;
                }
            }

            Region region{};
            std::uintptr_t allocationBase = 0;
            if (!Query(address, region, allocationBase)) return 0;
            Remember(region);
            if (trusted) Detail::RememberKnown(known, region, allocationBase);
            return region.end;
        }

        bool IsReadable(const void* address, const std::size_t size) noexcept {
            if (!address || size == 0) return false;
            const auto begin = reinterpret_cast<std::uintptr_t>(address);
            if (size > std::numeric_limits<std::uintptr_t>::max() - begin) return false;

            const std::uintptr_t end = begin + size;
            for (std::uintptr_t cursor = begin; cursor < end;) {
                const std::uintptr_t regionEnd = RegionEnd(cursor);
                if (!regionEnd) return false;
                cursor = (std::min)(end, regionEnd);
            }
            return true;
        }

    private:
        using Region = Detail::Region;

        // The readable region from address's page onward.
        static bool Query(const std::uintptr_t address, Region& result, std::uintptr_t& allocationBase) noexcept {
            MEMORY_BASIC_INFORMATION region{};
            if (VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof(region)) != sizeof(region) || region.State != MEM_COMMIT || !Detail::IsReadableProtection(region.Protect)) return false;
            const auto begin = reinterpret_cast<std::uintptr_t>(region.BaseAddress);
            if (region.RegionSize > std::numeric_limits<std::uintptr_t>::max() - begin) return false;
            const std::uintptr_t end = begin + region.RegionSize;
            if (address < begin || address >= end) return false;
            result = {begin, end};
            allocationBase = reinterpret_cast<std::uintptr_t>(region.AllocationBase);
            return true;
        }

        void Remember(const Region region) noexcept {
            regions_[next_] = region;
            next_ = (next_ + 1) % regions_.size();
            count_ = (std::min)(count_ + 1, regions_.size());
        }

        // Entries at or beyond count_ are never read, so a cache on the stack
        // costs nothing to construct.
        std::array<Region, 64> regions_;
        std::size_t count_ = 0;
        std::size_t next_ = 0;
    };
} // namespace ReadableMemory
