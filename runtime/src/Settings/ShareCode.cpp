#include "ShareCode.h"
#include <cmath>
#include <optional>

namespace {
    // Printable ASCII without space, quotes, backslash, '-' and the characters
    // chat apps turn into formatting or emoji (* _ ~ | ` :).
    constexpr std::string_view kAlphabet = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz!#$%&()+,./;<=>?@[]^{}";
    // Earlier builds wrote base58 in dash-separated groups of six.
    constexpr std::string_view kLegacyAlphabet = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
    constexpr std::size_t kChecksumSize = 2;
    std::uint16_t Checksum(const std::uint8_t* data, const std::size_t size) {
        std::uint32_t crc = 0xffffffffu;
        for (std::size_t index = 0; index < size; ++index) {
            crc ^= data[index];
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
        }
        return static_cast<std::uint16_t>(~crc);
    }

    // Digits needed for any number of `bytes` bytes. The inverse,
    // BytesForDigits, is exact because one digit carries less than one byte.
    std::size_t DigitsForBytes(const std::size_t bytes, const std::string_view alphabet) {
        return static_cast<std::size_t>(std::ceil(static_cast<double>(bytes) * 8.0 / std::log2(static_cast<double>(alphabet.size()))));
    }

    std::size_t BytesForDigits(const std::size_t digits, const std::string_view alphabet) {
        return static_cast<std::size_t>(std::floor(static_cast<double>(digits) * std::log2(static_cast<double>(alphabet.size())) / 8.0));
    }

    std::string ToDigits(std::vector<std::uint8_t> number, const std::string_view alphabet) {
        const auto base = static_cast<unsigned>(alphabet.size());
        std::string digits(DigitsForBytes(number.size(), alphabet), alphabet[0]);
        for (std::size_t position = digits.size(); position-- > 0;) {
            unsigned remainder = 0;
            for (auto& byte : number) {
                const unsigned current = remainder * 256u + byte;
                byte = static_cast<std::uint8_t>(current / base);
                remainder = current % base;
            }
            digits[position] = alphabet[remainder];
        }
        return digits;
    }

    std::optional<std::vector<std::uint8_t>> FromDigits(const std::string_view digits, const std::string_view alphabet) {
        const auto base = static_cast<unsigned>(alphabet.size());
        const std::size_t size = BytesForDigits(digits.size(), alphabet);
        if (size == 0 || DigitsForBytes(size, alphabet) != digits.size()) return std::nullopt;
        std::vector<std::uint8_t> number(size, 0);
        for (const char character : digits) {
            const auto value = alphabet.find(character);
            if (value == std::string_view::npos) return std::nullopt;
            unsigned carry = static_cast<unsigned>(value);
            for (std::size_t index = size; index-- > 0;) {
                const unsigned current = number[index] * base + carry;
                number[index] = static_cast<std::uint8_t>(current & 0xffu);
                carry = current >> 8;
            }
            if (carry) return std::nullopt;
        }
        return number;
    }

    bool IsSpace(const char character) {
        return character == ' ' || character == '\t' || character == '\r' || character == '\n';
    }

    bool StartsWithPrefix(const std::string_view code, const std::string_view kPrefix) {
        if (code.size() < kPrefix.size()) return false;
        for (std::size_t index = 0; index < kPrefix.size(); ++index) {
            const char character = code[index];
            const char upper = character >= 'a' && character <= 'z' ? static_cast<char>(character - 'a' + 'A') : character;
            if (upper != kPrefix[index]) return false;
        }
        return true;
    }

} // namespace

namespace ConfigCode {
    std::string Encode(std::string_view prefix, std::span<const std::uint8_t> body) {
        std::vector<std::uint8_t> payload(kChecksumSize, 0);
        payload.insert(payload.end(), body.begin(), body.end());
        const auto checksum = Checksum(body.data(), body.size());
        payload[0] = static_cast<std::uint8_t>(checksum >> 8);
        payload[1] = static_cast<std::uint8_t>(checksum);
        return std::string(prefix) + ToDigits(std::move(payload), kAlphabet);
    }

    DecodeResult Decode(std::string_view code, std::string_view prefix, std::size_t maxInputLength, const char* wrongKind) {
        if (code.size() > maxInputLength) return {{}, "This code is too long."};
        while (!code.empty() && IsSpace(code.front()))
            code.remove_prefix(1);
        while (!code.empty() && IsSpace(code.back()))
            code.remove_suffix(1);
        if (!StartsWithPrefix(code, prefix)) return {{}, wrongKind};
        code.remove_prefix(prefix.size());
        // The current alphabet has no dash, so a dash marks a legacy code.
        const bool legacy = code.find('-') != std::string_view::npos;
        const auto alphabet = legacy ? kLegacyAlphabet : kAlphabet;
        std::string digits;
        for (char character : code) {
            if (IsSpace(character) || (legacy && character == '-')) continue;
            if (alphabet.find(character) == std::string_view::npos) return {{}, "The code contains an invalid character."};
            digits += character;
        }
        auto payload = FromDigits(digits, alphabet);
        if (!payload || payload->size() <= kChecksumSize) return {{}, "The code is incomplete or contains extra text."};
        const auto stored = static_cast<std::uint16_t>(((*payload)[0] << 8) | (*payload)[1]);
        if (stored != Checksum(payload->data() + kChecksumSize, payload->size() - kChecksumSize)) return {{}, "The code appears damaged. Copy it again."};
        payload->erase(payload->begin(), payload->begin() + kChecksumSize);
        return {std::move(*payload), nullptr};
    }
} // namespace ConfigCode
