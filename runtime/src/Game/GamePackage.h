#pragma once

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

// Reads the game's cooked UE3 packages (version 893, LZO chunk compression).
// Every read is bounds-checked, so a corrupt or changed package yields less
// data rather than a crash.
namespace GamePackage {
    // Little-endian reads that stop at the end of the data. A failed read
    // returns zero and marks the reader failed.
    class Reader {
    public:
        explicit Reader(const std::span<const std::uint8_t> data, const std::size_t position = 0) : data_(data), position_(position), failed_(position > data.size()) {}

        template<typename T>
        T Read() {
            T value{};
            const std::span<const std::uint8_t> bytes = Take(sizeof(T));
            if (!bytes.empty()) std::memcpy(&value, bytes.data(), sizeof(T));
            return value;
        }

        // Reads a signed count or offset; negative values fail.
        std::size_t ReadSize() {
            const std::int32_t value = Read<std::int32_t>();
            if (value >= 0) return static_cast<std::size_t>(value);
            Fail();
            return 0;
        }

        std::span<const std::uint8_t> Take(const std::size_t count) {
            if (failed_ || count > data_.size() - position_) {
                failed_ = true;
                return {};
            }
            const std::span<const std::uint8_t> bytes = data_.subspan(position_, count);
            position_ += count;
            return bytes;
        }

        void Skip(const std::size_t count) {
            Take(count);
        }

        void Seek(const std::size_t position) {
            if (position > data_.size()) failed_ = true;
            if (!failed_) position_ = position;
        }

        // Names are ASCII, so UTF-16 strings keep their low bytes.
        std::string ReadString();

        void Fail() {
            failed_ = true;
        }

        [[nodiscard]] bool Failed() const {
            return failed_;
        }

        [[nodiscard]] std::size_t Position() const {
            return position_;
        }

        [[nodiscard]] std::size_t Remaining() const {
            return data_.size() - position_;
        }

    private:
        std::span<const std::uint8_t> data_;
        std::size_t position_;
        bool failed_;
    };

    // Appends the bytes of the compressed chunk at `offset` of data: a tagged
    // header, a size table and its LZO blocks. Shader code stores use the
    // same form as packages and texture file caches. The blocks of the packages
    // the game always has loaded are XORed with a mask, their size table isn't.
    bool DecompressChunk(std::span<const std::uint8_t> data, std::size_t offset, std::vector<std::uint8_t>& output, std::uint8_t mask = 0);

    struct Import {
        std::string className;
        std::int32_t outerIndex = 0;
        std::string name;
    };
    struct Export {
        std::int32_t classIndex = 0;
        std::int32_t outerIndex = 0;
        std::string name;
        std::uint64_t objectFlags = 0;
        std::size_t offset = 0;
        std::size_t size = 0;
    };

    // A cooked package's tables. A compressed chunk is only read and
    // decompressed when an export in it is asked for, and the last few are
    // kept. Threads can share one that is open.
    class Package {
    public:
        Package();
        Package(Package&&) noexcept;
        Package& operator=(Package&&) noexcept;
        ~Package();

        bool Open(const std::filesystem::path& path);
        std::optional<std::vector<std::uint8_t>> Slice(std::size_t offset, std::size_t size) const;
        std::optional<std::vector<std::uint8_t>> ExportData(std::size_t index) const;
        // "outer.name", following outer exports up to the package.
        [[nodiscard]] std::string ObjectPath(const Export& entry) const;
        // Empty for an index that leads nowhere.
        [[nodiscard]] std::string ClassName(const Export& entry) const;
        std::string ReadName(Reader& reader) const;

        std::uint32_t version = 0;
        std::vector<std::string> names;
        std::vector<Import> imports;
        std::vector<Export> exports;

    private:
        class File;
        std::unique_ptr<File> file_;
    };

    // Top-to-bottom RGBA8 pixels.
    struct Image {
        unsigned int width = 0;
        unsigned int height = 0;
        std::vector<std::uint8_t> pixels;
    };

    // Decodes the largest mip stored inside the package for each named
    // Texture2D, keyed by the requested name. A lower-case name matches an
    // export's own name; one with dots matches its object path ("group.name"),
    // which tells apart textures of the same name in different groups. Missing
    // textures, textures kept in a texture file cache, and formats other than
    // DXT1, DXT5 and A8R8G8B8 are left out.
    std::unordered_map<std::string, Image> ReadTextures(const Package& package, std::span<const std::string> names);
    std::unordered_map<std::string, Image> ReadTextures(const std::filesystem::path& path, std::span<const std::string> names);
} // namespace GamePackage
