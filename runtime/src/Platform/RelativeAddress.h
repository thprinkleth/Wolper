#pragma once

#include <cstdint>

namespace RelativeAddress {
    template<typename T>
    T ResolveCallTarget(const void* instruction) {
        const auto* bytes = static_cast<const std::uint8_t*>(instruction);
        const auto displacement = *reinterpret_cast<const std::int32_t*>(bytes + 1);
        return reinterpret_cast<T>(const_cast<std::uint8_t*>(bytes) + displacement + 5);
    }

    template<typename T>
    T ResolveRipRelativeTarget(const void* instruction) {
        const auto* bytes = static_cast<const std::uint8_t*>(instruction);
        const auto displacement = *reinterpret_cast<const std::int32_t*>(bytes + 3);
        return reinterpret_cast<T>(const_cast<std::uint8_t*>(bytes) + displacement + 7);
    }

    template<typename T>
    T ReadImmediate32(const void* instruction) {
        const auto* bytes = static_cast<const std::uint8_t*>(instruction);
        return static_cast<T>(*reinterpret_cast<const std::int32_t*>(bytes + 2));
    }
} // namespace RelativeAddress
