#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>

// Compile-time string encryption with a clean user-defined-literal syntax, for
// narrow and wide literals alike:
//
//     using namespace Wolper::Obfuscation::Literals;
//     connection.Open("https://relay.example/stream"_obf.str());
//     WinHttpConnect(session, L"host.example"_obf.c_str(), 443, 0);
//
// "literal"_obf yields an object whose stored bytes are XOR-encrypted at compile
// time, so the plaintext never lands in .rdata. The bytes are decrypted into an
// internal buffer only when read through .str(), .c_str() or
// operator const CharT*. The decrypt runs through a volatile view so the
// optimizer cannot fold the plaintext back into a constant.
//
// Lifetime: .str() returns an independent std::basic_string, safe for string and
// string_view sinks. .c_str() / operator const CharT* point into the object's
// own buffer and stay valid for the object's lifetime, so
//     Call(L"x"_obf.c_str())
// is fine inside one full expression, while a pointer that must outlive the call
// needs a named object:
//     auto host = L"x"_obf;
//     use(host.c_str());

namespace Wolper::Obfuscation {

    // One reproducible key byte per seed and index (splitmix64 mixing).
    constexpr std::uint8_t KeyByte(std::uint64_t seed, std::size_t index) noexcept {
        std::uint64_t value = seed + (static_cast<std::uint64_t>(index) + 1) * 0x9E3779B97F4A7C15ull;
        value ^= value >> 30;
        value *= 0xBF58476D1CE4E5B9ull;
        value ^= value >> 27;
        value *= 0x94D049BB133111EBull;
        value ^= value >> 31;
        return static_cast<std::uint8_t>(value);
    }

    // A full-width key unit, so a wide character is scrambled across every byte.
    template<typename CharT>
    constexpr CharT KeyUnit(std::uint64_t seed, std::size_t index) noexcept {
        using Unsigned = std::make_unsigned_t<CharT>;
        Unsigned key = 0;
        for (std::size_t byte = 0; byte < sizeof(CharT); ++byte)
            key = static_cast<Unsigned>(key | (static_cast<Unsigned>(KeyByte(seed, index * sizeof(CharT) + byte)) << (byte * 8)));
        return static_cast<CharT>(key);
    }

    // A literal operator has no call-site counter, so the per-instantiation key
    // is derived from the content and length (FNV-1a) mixed with a constant
    // salt. Equal literals share a key; different literals almost never do.
    template<typename CharT>
    constexpr std::uint64_t SeedFor(const CharT* data, std::size_t count) noexcept {
        using Unsigned = std::make_unsigned_t<CharT>;
        std::uint64_t value = 0xCBF29CE484222325ull;
        value ^= static_cast<std::uint64_t>(count) + 1;
        value *= 0x100000001B3ull;
        for (std::size_t i = 0; i < count; ++i) {
            value ^= static_cast<Unsigned>(data[i]);
            value *= 0x100000001B3ull;
        }
        value ^= 0x2545F4914F6CDD1Dull;
        return value;
    }

    // A fixed string usable as a non-type template parameter (C++20), so the
    // literal operator template receives the literal's bytes as a template
    // argument and can key the ciphertext on them. CharT and N are deduced from
    // the literal, so the one operator serves narrow and wide alike.
    template<typename CharT, std::size_t N>
    struct Fixed {
        CharT value[N];

        consteval Fixed(const CharT (&literal)[N]) noexcept : value{} {
            for (std::size_t i = 0; i < N; ++i)
                value[i] = literal[i];
        }
    };

    // Stores only the XOR ciphertext (filled at compile time). Reads decrypt into
    // a runtime buffer. N counts the trailing null.
    template<typename CharT, std::size_t N, std::uint64_t Seed>
    class Obfuscated {
    public:
        consteval explicit Obfuscated(const CharT (&literal)[N]) noexcept : cipher_{}, buffer_{} {
            using Unsigned = std::make_unsigned_t<CharT>;
            for (std::size_t i = 0; i < N; ++i)
                cipher_[i] = static_cast<CharT>(static_cast<Unsigned>(static_cast<Unsigned>(literal[i]) ^ static_cast<Unsigned>(KeyUnit<CharT>(Seed, i))));
        }

        Obfuscated(const Obfuscated&) = delete;
        Obfuscated& operator=(const Obfuscated&) = delete;

        const CharT* c_str() noexcept {
            Decrypt();
            return buffer_;
        }
        operator const CharT*() noexcept {
            return c_str();
        }
        std::basic_string<CharT> str() {
            Decrypt();
            return std::basic_string<CharT>(buffer_, N - 1);
        }

    private:
        // The volatile source view keeps the decrypt at runtime so the optimizer
        // cannot fold the plaintext back into the image.
        void Decrypt() noexcept {
            using Unsigned = std::make_unsigned_t<CharT>;
            const volatile CharT* source = cipher_;
            for (std::size_t i = 0; i < N; ++i)
                buffer_[i] = static_cast<CharT>(static_cast<Unsigned>(static_cast<Unsigned>(source[i]) ^ static_cast<Unsigned>(KeyUnit<CharT>(Seed, i))));
        }

        CharT cipher_[N];
        CharT buffer_[N];
    };

    inline namespace Literals {
        template<Fixed S>
        consteval auto operator""_obf() noexcept {
            using CharT = std::remove_cvref_t<decltype(S.value[0])>;
            constexpr std::size_t Length = sizeof(S.value) / sizeof(CharT);
            constexpr std::uint64_t Seed = SeedFor<CharT>(S.value, Length - 1);
            return Obfuscated<CharT, Length, Seed>(S.value);
        }
    } // namespace Literals

} // namespace Wolper::Obfuscation
