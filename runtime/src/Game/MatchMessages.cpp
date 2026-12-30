#include "MatchMessages.h"

#include <array>
#include <atomic>
#include <mutex>

#include "src/Hooks/DetourTransaction.h"
#include "src/Platform/DebugLog.h"
#include "src/Platform/ModuleScanner.h"
#include "src/Platform/RelativeAddress.h"

namespace {
    // The match client's message handler; returns whether it handled the message.
    using OnMessageFn = bool (*)(void* client, const std::uint8_t* message);
    // The pattern skips the prologue, which another module's hook on the
    // same handler overwrites with a jump.
    constexpr char kOnMessagePattern[] = "48 81 EC C0 00 00 00 48 C7 45 2F FE FF FF FF 48 89 58 08 48 89 70 18 48 89 78 20 48 8B FA 48 8B D9 48 8B 4A 10 45 33 ED 48 8D 35 ? ? ? ? 48 8D 15 ? ? ? ? 48 85 C9 0F 84 ? ? ? ? 90 81 79 18 53 07 00 00";
    constexpr std::ptrdiff_t kOnMessagePatternOffset = 0x10;
    using IsAllyFn = int (*)(const UUIData_MatchMember* member);
    // UIData_MatchMember's ally test loads the match client global at +0x34.
    constexpr char kIsAllyPattern[] = "48 89 5C 24 08 57 48 83 EC 20 48 8B F9 E8 ?? ?? ?? ?? 48 85 C0 74 1D 48 8B C8 E8 ?? ?? ?? ?? 8B D8 85 C0 75 3E 33 C9 8B C1 48 8B 5C 24 30 48 83 C4 20 5F C3 48 8B 05 ?? ?? ?? ?? 48 8B 88 38 01 00 00";
    constexpr std::size_t kClientGlobalLoadOffset = 0x34;
    // Match client vtable slot 0x30 is the message handler.
    constexpr std::size_t kOnMessageSlot = 0x30 / sizeof(void*);

    constexpr std::size_t kFirstFieldOffset = 0x10;
    constexpr std::size_t kMessageTypeOffset = 0x34;
    constexpr std::size_t kMaximumListeners = 4;

    OnMessageFn g_originalOnMessage = nullptr;
    // The hooked function itself, which the match client's vtable points at.
    const void* g_onMessageEntry = nullptr;
    std::array<std::atomic<MatchMessages::Listener>, kMaximumListeners> g_listeners{};

    PBYTE IsAllySite() {
        static const PBYTE site = ModuleScanner::FindPattern(kIsAllyPattern, L"Paladins.exe");
        return site;
    }

    bool HookedOnMessage(void* client, const std::uint8_t* message) {
        if (message) {
            MatchMessages::Reader reader;
            const std::uint32_t type = reader.Type(message);
            for (const auto& slot : g_listeners) {
                const MatchMessages::Listener listener = slot.load(std::memory_order_acquire);
                if (!listener) break;
                try {
                    listener(type, message);
                } catch (...) {
                    // A failed allocation only costs this message.
                }
            }
        }
        return g_originalOnMessage(client, message);
    }

    bool InstallHook() {
        static const bool installed = [] {
            const auto site = ModuleScanner::FindPattern(kOnMessagePattern, L"Paladins.exe");
            if (!site) {
                DebugLog::Print("match messages: match client message handler not found");
                return false;
            }
            g_originalOnMessage = reinterpret_cast<OnMessageFn>(site - kOnMessagePatternOffset);
            g_onMessageEntry = reinterpret_cast<const void*>(g_originalOnMessage);
            DetourTransaction transaction("Match client messages", DetourTransaction::Threads::All);
            transaction.Attach(&g_originalOnMessage, HookedOnMessage, "OnMessage");
            if (transaction.Commit()) return true;
            g_originalOnMessage = nullptr;
            return false;
        }();
        return installed;
    }
} // namespace

namespace MatchMessages {
    const FieldNode* Reader::FirstField(const std::uint8_t* object) {
        const FieldNode* field = nullptr;
        if (object && memory_.IsReadable(object + kFirstFieldOffset, sizeof(field))) field = *reinterpret_cast<const FieldNode* const*>(object + kFirstFieldOffset);
        return field;
    }

    std::uint32_t Reader::Type(const std::uint8_t* message) {
        if (!message || !memory_.IsReadable(message + kMessageTypeOffset, sizeof(std::uint32_t))) return 0;
        return *reinterpret_cast<const std::uint32_t*>(message + kMessageTypeOffset);
    }

    bool Listen(Listener listener) {
        static std::mutex mutex;
        std::lock_guard lock(mutex);
        for (auto& slot : g_listeners) {
            const Listener current = slot.load(std::memory_order_relaxed);
            if (current == listener) break;
            if (current) continue;
            slot.store(listener, std::memory_order_release);
            break;
        }
        return InstallHook();
    }

    void* Client() {
        static void* const* const slot = [] {
            const PBYTE site = IsAllySite();
            return site ? RelativeAddress::ResolveRipRelativeTarget<void* const*>(site + kClientGlobalLoadOffset) : nullptr;
        }();
        ReadableMemory::RegionCache memory;
        if (!slot || !memory.IsReadable(slot, sizeof(void*))) return nullptr;
        return *slot;
    }

    void* HookedClient() {
        void* client = Client();
        if (!client || !g_onMessageEntry) return nullptr;
        ReadableMemory::RegionCache memory;
        if (!memory.IsReadable(client, sizeof(void*))) return nullptr;
        void* const* vtable = *static_cast<void* const* const*>(client);
        if (!vtable || !memory.IsReadable(vtable + kOnMessageSlot, sizeof(void*)) || vtable[kOnMessageSlot] != g_onMessageEntry) return nullptr;
        return client;
    }

    std::optional<bool> IsAlly(const UUIData_MatchMember* member) {
        // The game's test reads the client without checking it.
        if (!member || !Client()) return std::nullopt;
        return reinterpret_cast<IsAllyFn>(IsAllySite())(member) != 0;
    }
} // namespace MatchMessages
