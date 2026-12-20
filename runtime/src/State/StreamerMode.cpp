#include "StreamerMode.h"

#include <atomic>
#include <cstdint>

#ifdef _WIN32
#include "src/Platform/ProcessShared.h"
#endif

namespace {
    struct SharedState {
        std::atomic<std::uint32_t> enabled;
        // NameKey of the local player's name, 0 while unknown.
        std::atomic<std::uint64_t> localName;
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
} // namespace

namespace StreamerMode {
    bool Enabled() {
        const SharedState* const state = State();
        return state && state->enabled.load(std::memory_order_relaxed) != 0;
    }

    void SetEnabled(const bool enabled) {
        if (SharedState* const state = State()) state->enabled.store(enabled ? 1u : 0u, std::memory_order_relaxed);
    }

    void SetLocalName(const std::string_view name) {
        SharedState* const state = State();
        if (state && !name.empty()) state->localName.store(NameKey(name), std::memory_order_relaxed);
    }

    bool IsLocalName(const std::string_view name) {
        const SharedState* const state = State();
        return state && !name.empty() && state->localName.load(std::memory_order_relaxed) == NameKey(name);
    }

    std::string PlayerName(const std::string_view name, const bool local) {
        if (!Enabled() || name.empty()) return std::string(name);
        return local || IsLocalName(name) ? LocalStandIn : OtherStandIn;
    }
} // namespace StreamerMode
