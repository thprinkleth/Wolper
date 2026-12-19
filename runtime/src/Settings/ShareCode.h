#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ConfigCode {
    struct DecodeResult {
        std::vector<std::uint8_t> bytes;
        const char* error = nullptr;
        explicit operator bool() const {
            return error == nullptr;
        }
    };
    // Fixed-width base 84 over printable ASCII with the low 16 bits of CRC-32.
    // Decode also reads the dash-grouped base58 codes of earlier builds.
    // The caller owns its prefix, version byte, payload layout and validation.
    std::string Encode(std::string_view prefix, std::span<const std::uint8_t> body);
    DecodeResult Decode(std::string_view code, std::string_view prefix, std::size_t maxInputLength, const char* wrongKind);
} // namespace ConfigCode
