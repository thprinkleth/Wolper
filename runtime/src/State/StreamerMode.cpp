#include "StreamerMode.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>

#ifdef _WIN32
#include "src/Platform/ProcessShared.h"
#endif

namespace {
    // Flags for names streamer mode shows, so a zero-filled section, or one an older owner that never writes
    // them configured, hides every name.
    enum ShownFlags : std::uint32_t {
        ShowLocal = 1,
        ShowOthers = 2,
        ShowFriends = 4,
    };

    // Open addressing; more slots than a friends list and a party hold together.
    constexpr std::size_t kFriendSlots = 2048;

    // Modules from older builds read only the fields before shown, so new fields go at the end.
    struct SharedState {
        std::atomic<std::uint32_t> enabled;
        // NameKey of the local player's name, 0 while unknown.
        std::atomic<std::uint64_t> localName;
        std::atomic<std::uint32_t> shown;
        // NameKeys of friends and party members, 0 in empty slots.
        std::array<std::atomic<std::uint64_t>, kFriendSlots> friends;
    };

    SharedState* State() {
#ifdef _WIN32
        static SharedState* const state = ProcessShared::Get<SharedState>(L"WolperStreamerMode");
#else
        static SharedState local{};
        static SharedState* const state = &local;
#endif
        return state;
    }

    // Player names are unique regardless of letter case.
    std::uint64_t NameKey(const std::string_view name) {
        std::uint64_t hash = 14695981039346656037ull;
        for (const char character : name) {
            const unsigned char byte = static_cast<unsigned char>(character);
            hash ^= byte >= 'A' && byte <= 'Z' ? byte + ('a' - 'A') : byte;
            hash *= 1099511628211ull;
        }
        return hash == 0 ? 1 : hash;
    }

    bool IsFriend(const SharedState& state, const std::uint64_t key) {
        for (std::size_t probe = 0; probe < kFriendSlots; ++probe) {
            const std::uint64_t slot = state.friends[(key + probe) % kFriendSlots].load(std::memory_order_relaxed);
            if (slot == key) return true;
            if (slot == 0) return false;
        }
        return false;
    }

    void AddFriend(SharedState& state, const std::uint64_t key) {
        for (std::size_t probe = 0; probe < kFriendSlots; ++probe) {
            std::atomic<std::uint64_t>& slot = state.friends[(key + probe) % kFriendSlots];
            if (slot.load(std::memory_order_relaxed) != 0) continue;
            slot.store(key, std::memory_order_relaxed);
            return;
        }
    }
} // namespace

namespace StreamerMode {
    bool Enabled() {
        const SharedState* const state = State();
        return state && state->enabled.load(std::memory_order_relaxed) != 0;
    }

    void Configure(const bool inWolper, const Options& options) {
        SharedState* const state = State();
        if (!state) return;
        const std::uint32_t shown = (options.hideLocal ? 0u : ShowLocal) | (options.hideOthers ? 0u : ShowOthers) | (options.hideFriends ? 0u : ShowFriends);
        state->shown.store(shown, std::memory_order_relaxed);
        state->enabled.store(inWolper ? 1u : 0u, std::memory_order_relaxed);
    }

    void SetLocalName(const std::string_view name) {
        SharedState* const state = State();
        if (state && !name.empty()) state->localName.store(NameKey(name), std::memory_order_relaxed);
    }

    bool IsLocalName(const std::string_view name) {
        const SharedState* const state = State();
        return state && !name.empty() && state->localName.load(std::memory_order_relaxed) == NameKey(name);
    }

    void SetFriendNames(const std::vector<std::string>& names) {
        static std::vector<std::uint64_t> current;
        std::vector<std::uint64_t> keys;
        keys.reserve(names.size());
        for (const std::string& name : names) {
            if (!name.empty()) keys.push_back(NameKey(name));
        }
        std::ranges::sort(keys);
        keys.erase(std::ranges::unique(keys).begin(), keys.end());
        if (keys == current) return;
        current = std::move(keys);

        SharedState* const state = State();
        if (!state) return;
        for (std::atomic<std::uint64_t>& slot : state->friends)
            slot.store(0, std::memory_order_relaxed);
        for (const std::uint64_t key : current)
            AddFriend(*state, key);
    }

    bool HidesName(const std::string_view name, const bool local) {
        const SharedState* const state = State();
        if (!state) return true;
        const std::uint32_t shown = state->shown.load(std::memory_order_relaxed);
        if (local || IsLocalName(name)) return (shown & ShowLocal) == 0;
        if (shown & ShowOthers) return false;
        return (shown & ShowFriends) == 0 || !IsFriend(*state, NameKey(name));
    }

    bool Hides(const std::string_view name, const bool local) {
        return Enabled() && HidesName(name, local);
    }

    std::string PlayerName(const std::string_view name, const bool local) {
        if (name.empty() || !Hides(name, local)) return std::string(name);
        return local || IsLocalName(name) ? LocalStandIn : OtherStandIn;
    }
} // namespace StreamerMode
