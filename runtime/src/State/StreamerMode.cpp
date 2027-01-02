#include "StreamerMode.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <thread>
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

    constexpr std::size_t kSidePlayers = 5;
    // NameKeys in the order of their numbers, allies before enemies, 0 where a number is free.
    using Lineup = std::array<std::uint64_t, kSidePlayers * 2>;

    // Modules from older builds read only the fields before shown, so new fields go at the end.
    struct SharedState {
        std::atomic<std::uint32_t> enabled;
        // NameKey of the local player's name, 0 while unknown.
        std::atomic<std::uint64_t> localName;
        std::atomic<std::uint32_t> shown;
        // NameKeys of friends and party members, 0 in empty slots.
        std::array<std::atomic<std::uint64_t>, kFriendSlots> friends;
        std::array<std::atomic<std::uint64_t>, std::tuple_size_v<Lineup>> lineup;
        std::atomic<std::uint32_t> onlyFromViewers;
        // The thread inside an UnseenByViewers, 0 for none.
        std::atomic<std::uint64_t> unseenThread;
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

    std::uint64_t ThisThread() {
        return std::hash<std::thread::id>()(std::this_thread::get_id());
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

    Lineup CurrentLineup() {
        Lineup lineup{};
        if (const SharedState* const state = State()) std::ranges::transform(state->lineup, lineup.begin(), [](const std::atomic<std::uint64_t>& key) { return key.load(std::memory_order_relaxed); });
        return lineup;
    }

    std::span<std::uint64_t> Side(Lineup& lineup, const bool ally) {
        return std::span(lineup).subspan(ally ? 0 : kSidePlayers, kSidePlayers);
    }

    // The lineup with a number for every one of the players. Those who have one on their side keep it, and the
    // others take the numbers of whoever is not among the players.
    Lineup NumberPlayers(Lineup lineup, const std::vector<StreamerMode::LineupPlayer>& players) {
        std::vector<std::uint64_t> keys;
        keys.reserve(players.size());
        for (const StreamerMode::LineupPlayer& player : players)
            keys.push_back(NameKey(player.name));
        const auto plays = [&](const std::uint64_t key, const bool ally) {
            for (std::size_t index = 0; index < keys.size(); ++index) {
                if (keys[index] == key && players[index].ally == ally) return true;
            }
            return false;
        };

        for (const bool ally : {true, false}) {
            for (std::uint64_t& key : Side(lineup, ally)) {
                if (!plays(key, ally) && plays(key, !ally)) key = 0;
            }
        }
        for (std::size_t index = 0; index < keys.size(); ++index) {
            const bool ally = players[index].ally;
            const int number = players[index].number;
            const std::span<std::uint64_t> side = Side(lineup, ally);
            const auto held = std::ranges::find(side, keys[index]);
            if (number >= 1 && number <= static_cast<int>(kSidePlayers)) {
                if (held != side.end()) *held = 0;
                side[static_cast<std::size_t>(number) - 1] = keys[index];
            } else if (held == side.end()) {
                const auto free = std::ranges::find_if(side, [&](const std::uint64_t key) { return !plays(key, ally); });
                if (free != side.end()) *free = keys[index];
            }
        }
        return lineup;
    }

    // The stand-in of a player on that side, or an empty text when they have no number there.
    std::string Numbered(Lineup lineup, const std::uint64_t key, const bool ally) {
        const std::span<const std::uint64_t> side = Side(lineup, ally);
        const auto held = std::ranges::find(side, key);
        if (held == side.end()) return {};
        return (ally ? "Ally " : "Enemy ") + std::to_string(held - side.begin() + 1);
    }

    constexpr const char* kLocalStandIn = "You";
    constexpr const char* kStrangerStandIn = "Player";
} // namespace

namespace StreamerMode {
    bool Enabled() {
        const SharedState* const state = State();
        if (!state || state->enabled.load(std::memory_order_relaxed) == 0) return false;
        return state->onlyFromViewers.load(std::memory_order_relaxed) == 0 || state->unseenThread.load(std::memory_order_relaxed) != ThisThread();
    }

    bool OnlyFromViewers() {
        return Enabled() && State()->onlyFromViewers.load(std::memory_order_relaxed) != 0;
    }

    bool HidesFromPlayer() {
        return Enabled() && !OnlyFromViewers();
    }

    UnseenByViewers::UnseenByViewers() {
        if (SharedState* const state = State()) before_ = state->unseenThread.exchange(ThisThread(), std::memory_order_relaxed);
    }

    UnseenByViewers::~UnseenByViewers() {
        if (SharedState* const state = State()) state->unseenThread.store(before_, std::memory_order_relaxed);
    }

    void Configure(const bool inWolper, const Options& options, const bool onlyFromViewers) {
        SharedState* const state = State();
        if (!state) return;
        const std::uint32_t shown = (options.hideLocal ? 0u : ShowLocal) | (options.hideOthers ? 0u : ShowOthers) | (options.hideFriends ? 0u : ShowFriends);
        state->shown.store(shown, std::memory_order_relaxed);
        state->onlyFromViewers.store(onlyFromViewers ? 1u : 0u, std::memory_order_relaxed);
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

    void SetLineup(const std::vector<LineupPlayer>& players) {
        SharedState* const state = State();
        if (!state) return;
        const Lineup lineup = NumberPlayers(CurrentLineup(), players);
        for (std::size_t index = 0; index < lineup.size(); ++index)
            state->lineup[index].store(lineup[index], std::memory_order_relaxed);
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

    std::string StandIn(const std::string_view name, const bool local) {
        if (local || IsLocalName(name)) return kLocalStandIn;
        const Lineup lineup = CurrentLineup();
        const std::uint64_t key = NameKey(name);
        for (const bool ally : {true, false}) {
            if (std::string numbered = Numbered(lineup, key, ally); !numbered.empty()) return numbered;
        }
        return kStrangerStandIn;
    }

    std::string PlayerName(const std::string_view name, const bool local) {
        return name.empty() || !Hides(name, local) ? std::string(name) : StandIn(name, local);
    }

    std::string PlayerName(const std::string_view name, const bool local, const bool ally, const std::vector<LineupPlayer>& match) {
        if (name.empty() || !Hides(name, local)) return std::string(name);
        if (local || IsLocalName(name)) return kLocalStandIn;
        const std::string numbered = Numbered(NumberPlayers(CurrentLineup(), match), NameKey(name), ally);
        return numbered.empty() ? kStrangerStandIn : numbered;
    }

    Names NamesOf(const std::string_view name, const bool local) {
        std::string viewers = PlayerName(name, local);
        return {OnlyFromViewers() ? std::string(name) : viewers, viewers};
    }

    Names NamesOf(const std::string_view name, const bool local, const bool ally) {
        std::string viewers = PlayerName(name, local, ally);
        return {OnlyFromViewers() ? std::string(name) : viewers, viewers};
    }
} // namespace StreamerMode
