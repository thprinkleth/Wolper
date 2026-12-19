#include "MatchInvite.h"

#include <cstdint>
#include <mutex>

#include "src/Game/MatchMessages.h"
#include "src/Platform/DebugLog.h"
#include "src/State/OverlayState.h"

namespace {
    // The invite carries the seconds left to accept. A queue that needs no
    // accepting may send none, so the lobby's updates count as well: either
    // names the match the player was put in, 0 while only waiting.
    constexpr std::uint32_t kMatchInvite = 0x423B389A;
    constexpr std::uint32_t kLobbyUpdate = 0x392DCDA5;
    constexpr std::int32_t kMatchId = 0x2BC;

    std::uint64_t g_offeredMatch = 0;

    void OnMessage(std::uint32_t type, const std::uint8_t* message) {
        if (type != kMatchInvite && type != kLobbyUpdate) return;
        std::uint64_t match = 0;
        MatchMessages::Reader reader;
        reader.ForEachField(reader.FirstField(message), [&match](const MatchMessages::FieldNode& field) {
            if (field.id == kMatchId) match = field.value;
        });
        // The ID is the value's low half.
        if ((match & 0xFFFFFFFFu) == 0 || match == g_offeredMatch) return;
        g_offeredMatch = match;
        overlayState.menuOpen.store(false, std::memory_order_release);
    }
} // namespace

namespace MatchInvite {
    void EnsureInstalled() {
        static std::once_flag once;
        std::call_once(once, [] {
            if (!MatchMessages::Listen(OnMessage)) DebugLog::Print("match invite: match client messages unavailable");
        });
    }
} // namespace MatchInvite
