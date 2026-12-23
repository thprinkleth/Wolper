#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>

// The "Saved data" list at the end of a product's settings: a row for each
// kind of thing the product keeps, with how much of it there is and a button
// that deletes all of it once it was held down.
namespace SavedData {
    struct Amount {
        std::size_t count = 0;
        std::uint64_t bytes = 0;
    };

    struct Kind {
        const char* label;
        // What one of them and several are called. Without them only the size
        // is shown.
        const char* one = nullptr;
        const char* many = nullptr;
        const char* help = nullptr;
        // Said while the button is pointed at: what else goes, or what stays.
        const char* consequence = nullptr;
        // Files are measured and deleted on a background thread, one kind at a
        // time. `remove` returns how many could not be deleted.
        Amount (*measure)() = nullptr;
        std::size_t (*remove)() = nullptr;
        // Kept in the product's settings instead: both run on the render
        // thread, `measure` every frame.
        bool inSettings = false;
    };

    // Render thread, outside any disabled scope: data can be deleted while its
    // product is off. A product has one such list, whose kinds must never be
    // destroyed. Returns the kind the player just chose to delete, or -1.
    int Section(std::span<const Kind> kinds);

    std::uint64_t SizeOf(std::span<const std::filesystem::path> files);
    // Returns how many could not be deleted.
    std::size_t Delete(std::span<const std::filesystem::path> files);
} // namespace SavedData
