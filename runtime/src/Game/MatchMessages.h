#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

#include "SDK.hpp"
#include "src/Platform/ReadableMemory.h"

// The game's match client: the native object that talks to the matchmaking
// server and owns the lobby. Its messages keep their fields in a linked
// list; a data-set field points at a vector of elements, each with its own
// field list.
namespace MatchMessages {
    struct FieldNode {
        const void* reserved;
        std::uint64_t value;
        const FieldNode* next;
        std::int32_t id;
    };
    static_assert(offsetof(FieldNode, value) == 0x08 && offsetof(FieldNode, next) == 0x10 && offsetof(FieldNode, id) == 0x18);

    // Walks a message's fields with validated reads.
    class Reader {
    public:
        const FieldNode* FirstField(const std::uint8_t* object);

        template<typename Visit>
        void ForEachField(const FieldNode* field, Visit visit) {
            for (int count = 0; field && count < kMaximumFields && memory_.IsReadable(field, sizeof(FieldNode)); ++count, field = field->next) {
                visit(*field);
            }
        }

        template<typename Visit>
        void ForEachElement(const FieldNode& field, Visit visit) {
            const auto* set = reinterpret_cast<const DataSet*>(field.value);
            if (!set || !memory_.IsReadable(set, sizeof(DataSet)) || set->end < set->begin) return;
            const std::size_t count = (std::min)(static_cast<std::size_t>(set->end - set->begin) / kElementSize, kMaximumElements);
            for (std::size_t index = 0; index < count; ++index) {
                visit(FirstField(set->begin + index * kElementSize));
            }
        }

        // The message's type, or 0.
        std::uint32_t Type(const std::uint8_t* message);

    private:
        struct DataSet {
            const void* reserved;
            const std::uint8_t* begin;
            const std::uint8_t* end;
        };
        static constexpr std::size_t kElementSize = 0x28;
        static constexpr int kMaximumFields = 512;
        static constexpr std::size_t kMaximumElements = 1024;

        ReadableMemory::RegionCache memory_;
    };

    // A field's value as the 32-bit integer most fields hold.
    inline int IntValue(const FieldNode& field) {
        return static_cast<std::int32_t>(field.value & 0xFFFFFFFFu);
    }

    // Sees every message the match client receives, before the game handles
    // it. Game thread.
    using Listener = void (*)(std::uint32_t type, const std::uint8_t* message);

    // Adds a listener and hooks the match client's message handler on the
    // first call. Call from the game thread before messages matter; returns
    // whether the hook is in place.
    bool Listen(Listener listener);

    // The match client, or null.
    void* Client();

    // The match client while its message handler is the hooked one, else
    // null, so requests only go to the class this module knows.
    void* HookedClient();

    // The lobby's own ally test, or nullopt when it cannot be asked. Everyone is an enemy, the local player
    // included, while the lobby has no teams. Game thread.
    std::optional<bool> IsAlly(const UUIData_MatchMember* member);
} // namespace MatchMessages
