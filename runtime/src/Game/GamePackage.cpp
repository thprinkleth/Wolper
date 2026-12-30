#include "GamePackage.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <deque>
#include <fstream>
#include <mutex>
#include <optional>
#include <string_view>

namespace GamePackage {
    namespace {
        using Bytes = std::vector<std::uint8_t>;

        constexpr std::uint32_t kPackageTag = 0x9E2A83C1;
        constexpr std::uint32_t kPackageCompressionLzo = 0x2;
        constexpr std::uint32_t kPackageBlocksMasked = 0x200;
        constexpr std::uint8_t kBlockMask = 0x2A;
        constexpr std::uint32_t kBulkStoredInSeparateFile = 0x1;
        constexpr std::uint32_t kBulkCompressedZlib = 0x2;
        constexpr std::uint32_t kBulkCompressedLzo = 0x10;
        constexpr std::uint32_t kBulkUnused = 0x20;
        constexpr std::size_t kMaxReadSize = 256u * 1024u * 1024u;
        constexpr unsigned int kMaxTextureSize = 4096;
        constexpr int kMaxProperties = 256;

        // Appends one LZO1X block of exactly `size` bytes to output.
        bool DecompressLzo(const std::span<const std::uint8_t> source, const std::size_t size, Bytes& output) {
            const std::size_t blockStart = output.size();
            output.resize(blockStart + size);
            std::uint8_t* const start = output.data() + blockStart;
            std::uint8_t* const end = start + size;
            std::uint8_t* to = start;
            std::size_t position = 0;
            bool corrupt = false;

            const auto next = [&]() -> std::size_t {
                if (position < source.size()) return source[position++];
                corrupt = true;
                return 0;
            };
            // Long lengths continue in zero bytes worth 255 each.
            const auto runLength = [&](std::size_t length, const std::size_t base) {
                if (length != 0) return length;
                while (!corrupt) {
                    const std::size_t value = next();
                    if (value != 0) return length + base + value;
                    length += 255;
                }
                return std::size_t{0};
            };
            const auto copyLiterals = [&](const std::size_t count) {
                if (corrupt || count > source.size() - position || count > static_cast<std::size_t>(end - to)) {
                    corrupt = true;
                    return;
                }
                std::memcpy(to, source.data() + position, count);
                to += count;
                position += count;
            };
            const auto copyMatch = [&](const std::size_t distance, const std::size_t count) {
                if (corrupt || distance == 0 || distance > static_cast<std::size_t>(to - start) || count > static_cast<std::size_t>(end - to)) {
                    corrupt = true;
                    return;
                }
                const std::uint8_t* const from = to - distance;
                constexpr std::size_t Step = 8;
                // Whole steps may write past the match, not past the block. A closer match repeats what it has just written.
                if (distance >= Step && count + Step <= static_cast<std::size_t>(end - to)) {
                    for (std::size_t index = 0; index < count; index += Step)
                        std::memcpy(to + index, from + index, Step);
                } else {
                    for (std::size_t index = 0; index < count; ++index)
                        to[index] = from[index];
                }
                to += count;
            };

            enum class State {
                Instruction,
                AfterLiterals,
                Match,
                AfterMatch,
                TrailingLiterals
            };
            State state = State::Instruction;
            std::size_t instruction = 0;
            if (!source.empty() && source[0] > 17) {
                instruction = source[0] - 17u;
                position = 1;
                if (instruction < 4) {
                    state = State::TrailingLiterals;
                } else {
                    copyLiterals(instruction);
                    state = State::AfterLiterals;
                }
            }

            while (!corrupt) {
                switch (state) {
                    case State::Instruction:
                        instruction = next();
                        if (instruction >= 16) {
                            state = State::Match;
                            break;
                        }
                        copyLiterals(runLength(instruction, 15) + 3);
                        state = State::AfterLiterals;
                        break;
                    case State::AfterLiterals:
                        instruction = next();
                        if (instruction >= 16) {
                            state = State::Match;
                            break;
                        }
                        copyMatch(0x801 + (instruction >> 2) + (next() << 2), 3);
                        state = State::AfterMatch;
                        break;
                    case State::Match:
                        if (instruction >= 64) {
                            copyMatch(1 + ((instruction >> 2) & 7) + (next() << 3), (instruction >> 5) + 1);
                        } else if (instruction >= 32) {
                            const std::size_t length = runLength(instruction & 31, 31);
                            const std::size_t low = next();
                            copyMatch(1 + (low >> 2) + (next() << 6), length + 2);
                        } else if (instruction >= 16) {
                            const std::size_t high = (instruction & 8) << 11;
                            const std::size_t length = runLength(instruction & 7, 7);
                            const std::size_t low = next();
                            const std::size_t distance = high + (low >> 2) + (next() << 6);
                            // A zero distance marks the end of the block.
                            if (distance == 0) return !corrupt && to == end;
                            copyMatch(distance + 0x4000, length + 2);
                        } else {
                            copyMatch(1 + (instruction >> 2) + (next() << 2), 2);
                        }
                        state = State::AfterMatch;
                        break;
                    case State::AfterMatch:
                        // The low bits of the match's second byte count trailing literals.
                        instruction = position >= 2 ? source[position - 2] & 3u : 0;
                        state = instruction == 0 ? State::Instruction : State::TrailingLiterals;
                        break;
                    case State::TrailingLiterals:
                        copyLiterals(instruction);
                        instruction = next();
                        state = State::Match;
                        break;
                }
            }
            return false;
        }
    } // namespace

    std::string Reader::ReadString() {
        const std::int32_t length = Read<std::int32_t>();
        const bool wide = length < 0;
        const std::size_t characters = wide ? static_cast<std::size_t>(-static_cast<std::int64_t>(length)) : static_cast<std::size_t>(length);
        const std::span<const std::uint8_t> bytes = Take(characters * (wide ? 2 : 1));
        std::string text;
        text.reserve(bytes.size());
        for (std::size_t index = 0; index < bytes.size(); index += wide ? 2 : 1) {
            if (bytes[index] == 0) break;
            text += static_cast<char>(std::tolower(bytes[index]));
        }
        return text;
    }

    bool DecompressChunk(const std::span<const std::uint8_t> data, const std::size_t offset, Bytes& output, const std::uint8_t mask) {
        Reader reader(data, offset);
        const auto tag = reader.Read<std::uint32_t>();
        const auto blockSize = reader.Read<std::uint32_t>();
        reader.Skip(4); // compressed size
        const auto uncompressedSize = reader.Read<std::uint32_t>();
        if (reader.Failed() || tag != kPackageTag || blockSize == 0 || uncompressedSize > kMaxReadSize) return false;

        const std::size_t blockCount = (static_cast<std::size_t>(uncompressedSize) + blockSize - 1) / blockSize;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> blocks;
        for (std::size_t index = 0; index < blockCount && !reader.Failed(); ++index) {
            const auto compressed = reader.Read<std::uint32_t>();
            blocks.emplace_back(compressed, reader.Read<std::uint32_t>());
        }
        if (reader.Failed()) return false;
        output.reserve(output.size() + uncompressedSize);
        Bytes unmasked;
        for (const auto [compressed, uncompressed] : blocks) {
            std::span<const std::uint8_t> block = reader.Take(compressed);
            if (mask != 0) {
                unmasked.assign(block.begin(), block.end());
                for (std::uint8_t& byte : unmasked)
                    byte ^= mask;
                block = unmasked;
            }
            if (reader.Failed() || !DecompressLzo(block, uncompressed, output)) return false;
        }
        return !reader.Failed();
    }

    namespace {
        // A cooked package read on demand. An uncompressed prefix holds the
        // header and the chunk table; a compressed chunk is only read and
        // decompressed when a slice touches it.
        class PackageFile {
        public:
            bool Open(const std::filesystem::path& path) {
                file_.open(path, std::ios::binary | std::ios::ate);
                if (!file_) return false;
                fileSize_ = static_cast<std::uint64_t>(std::max<std::streamoff>(file_.tellg(), 0));

                // The chunk table follows the first fields of the header.
                const std::optional<Bytes> start = ReadAt(0, static_cast<std::size_t>(std::min<std::uint64_t>(fileSize_, kHeaderProbeSize)));
                if (!start) return false;
                Reader header(*start);
                if (header.Read<std::uint32_t>() != kPackageTag) return false;
                header.Skip(4); // version
                headerSize_ = header.ReadSize();
                header.ReadString();                 // folder
                header.Skip(4 + 6 * 4 + 5 * 4 + 16); // flags, name/export/import tables, depends, guids, thumbnails, guid
                header.Skip(12 * header.ReadSize()); // generations
                header.Skip(8);                      // engine and cooker versions
                const auto compression = header.Read<std::uint32_t>();
                const std::size_t chunkCount = header.ReadSize();
                for (std::size_t index = 0; index < chunkCount && !header.Failed(); ++index) {
                    Chunk chunk;
                    chunk.offset = header.ReadSize();
                    chunk.size = header.ReadSize();
                    chunk.compressedOffset = header.ReadSize();
                    chunk.compressedSize = header.ReadSize();
                    chunks_.push_back(chunk);
                }
                if (header.Failed() || (!chunks_.empty() && !(compression & kPackageCompressionLzo))) return false;
                if (compression & kPackageBlocksMasked) mask_ = kBlockMask;

                const std::uint64_t prefixSize = chunks_.empty() ? fileSize_ : chunks_.front().offset;
                if (prefixSize > kMaxReadSize) return false;
                std::optional<Bytes> prefix = ReadAt(0, static_cast<std::size_t>(prefixSize));
                if (!prefix) return false;
                prefix_ = std::move(*prefix);
                return true;
            }

            [[nodiscard]] std::size_t HeaderSize() const {
                return headerSize_;
            }

            // The decompressed bytes [offset, offset + size).
            std::optional<Bytes> Slice(const std::size_t offset, const std::size_t size) {
                if (size > kMaxReadSize) return std::nullopt;
                std::scoped_lock lock(mutex_);
                Bytes slice;
                slice.reserve(size);
                std::size_t position = offset;
                const std::size_t end = offset + size;
                while (position < end) {
                    const std::uint8_t* source = nullptr;
                    std::size_t available = 0;
                    if (position < prefix_.size()) {
                        source = prefix_.data() + position;
                        available = prefix_.size() - position;
                    } else {
                        const auto chunk = std::find_if(chunks_.begin(), chunks_.end(), [&](const Chunk& each) { return position >= each.offset && position - each.offset < each.size; });
                        const Bytes* data = chunk != chunks_.end() ? ChunkData(*chunk) : nullptr;
                        if (!data) return std::nullopt;
                        source = data->data() + (position - chunk->offset);
                        available = data->size() - (position - chunk->offset);
                    }
                    const std::size_t count = std::min(available, end - position);
                    slice.insert(slice.end(), source, source + count);
                    position += count;
                }
                return slice;
            }

        private:
            static constexpr std::size_t kHeaderProbeSize = 64 * 1024;
            static constexpr std::size_t kMostKept = 16 * 1024 * 1024; // Decompressed, but for one larger chunk.

            struct Chunk {
                std::size_t offset = 0;
                std::size_t size = 0;
                std::size_t compressedOffset = 0;
                std::size_t compressedSize = 0;
                Bytes data;
                bool read = false;
            };

            const Bytes* ChunkData(Chunk& chunk) {
                if (!chunk.read) {
                    chunk.read = true;
                    const std::optional<Bytes> compressed = chunk.size <= kMaxReadSize ? ReadAt(chunk.compressedOffset, chunk.compressedSize) : std::nullopt;
                    if (!compressed || !DecompressChunk(*compressed, 0, chunk.data, mask_) || chunk.data.size() != chunk.size) chunk.data = {};
                    keptBytes_ += chunk.data.size();
                    kept_.push_back(&chunk);
                    while (keptBytes_ > kMostKept && kept_.size() > 1) {
                        Chunk& oldest = *kept_.front();
                        kept_.pop_front();
                        keptBytes_ -= oldest.data.size();
                        oldest.data = {};
                        oldest.read = false;
                    }
                }
                return chunk.data.empty() ? nullptr : &chunk.data;
            }

            std::optional<Bytes> ReadAt(const std::uint64_t offset, const std::size_t size) {
                if (offset > fileSize_ || size > fileSize_ - offset) return std::nullopt;
                Bytes bytes(size);
                file_.clear();
                file_.seekg(static_cast<std::streamoff>(offset));
                if (!file_.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) return std::nullopt;
                return bytes;
            }

            std::mutex mutex_; // Over the file and the chunks read of it.
            std::ifstream file_;
            std::uint64_t fileSize_ = 0;
            std::size_t headerSize_ = 0;
            std::uint8_t mask_ = 0;
            Bytes prefix_;
            std::vector<Chunk> chunks_;
            std::deque<Chunk*> kept_; // Those read, the earliest first.
            std::size_t keptBytes_ = 0;
        };
    } // namespace

    class Package::File : public PackageFile {};

    Package::Package() = default;
    Package::Package(Package&&) noexcept = default;
    Package& Package::operator=(Package&&) noexcept = default;
    Package::~Package() = default;

    std::optional<Bytes> Package::Slice(const std::size_t offset, const std::size_t size) const {
        return file_ ? file_->Slice(offset, size) : std::nullopt;
    }

    std::optional<Bytes> Package::ExportData(const std::size_t index) const {
        return index < exports.size() ? Slice(exports[index].offset, exports[index].size) : std::nullopt;
    }

    std::string Package::ObjectPath(const Export& entry) const {
        std::string path = entry.name;
        std::int32_t outer = entry.outerIndex;
        for (std::size_t depth = 0; outer > 0 && static_cast<std::size_t>(outer) <= exports.size() && depth < exports.size(); ++depth) {
            const Export& parent = exports[static_cast<std::size_t>(outer) - 1];
            path = parent.name + '.' + path;
            outer = parent.outerIndex;
        }
        return path;
    }

    std::string Package::ClassName(const Export& entry) const {
        if (entry.classIndex < 0 && static_cast<std::size_t>(-static_cast<std::int64_t>(entry.classIndex)) <= imports.size()) return imports[static_cast<std::size_t>(-static_cast<std::int64_t>(entry.classIndex)) - 1].name;
        if (entry.classIndex > 0 && static_cast<std::size_t>(entry.classIndex) <= exports.size()) return exports[static_cast<std::size_t>(entry.classIndex) - 1].name;
        return {};
    }

    std::string Package::ReadName(Reader& reader) const {
        const auto index = reader.Read<std::int32_t>();
        const auto number = reader.Read<std::int32_t>();
        if (reader.Failed() || index < 0 || static_cast<std::size_t>(index) >= names.size()) {
            reader.Fail();
            return {};
        }
        return number == 0 ? names[index] : names[index] + "_" + std::to_string(number - 1);
    }

    // The header holds the name, import and export tables.
    bool Package::Open(const std::filesystem::path& path) {
        names.clear();
        imports.clear();
        exports.clear();
        file_ = std::make_unique<File>();
        if (!file_->Open(path)) return false;
        const std::optional<Bytes> headerData = Slice(0, file_->HeaderSize());
        if (!headerData) return false;

        Reader header(*headerData);
        header.Skip(4); // tag
        version = header.Read<std::uint32_t>();
        header.Skip(4);      // header size
        header.ReadString(); // folder
        header.Skip(4);      // flags
        const std::size_t nameCount = header.ReadSize();
        const std::size_t nameOffset = header.ReadSize();
        const std::size_t exportCount = header.ReadSize();
        const std::size_t exportOffset = header.ReadSize();
        const std::size_t importCount = header.ReadSize();
        const std::size_t importOffset = header.ReadSize();

        Reader reader(*headerData, nameOffset);
        for (std::size_t index = 0; index < nameCount && !reader.Failed(); ++index) {
            names.push_back(reader.ReadString());
            reader.Skip(8); // flags
        }
        reader.Seek(importOffset);
        for (std::size_t index = 0; index < importCount && !reader.Failed(); ++index) {
            Import entry;
            reader.Skip(8); // class package
            entry.className = ReadName(reader);
            entry.outerIndex = reader.Read<std::int32_t>();
            entry.name = ReadName(reader);
            imports.push_back(std::move(entry));
        }
        reader.Seek(exportOffset);
        for (std::size_t index = 0; index < exportCount && !reader.Failed(); ++index) {
            Export entry;
            entry.classIndex = reader.Read<std::int32_t>();
            reader.Skip(4); // super
            entry.outerIndex = reader.Read<std::int32_t>();
            entry.name = ReadName(reader);
            reader.Skip(4); // archetype
            entry.objectFlags = reader.Read<std::uint64_t>();
            entry.size = reader.ReadSize();
            entry.offset = reader.ReadSize();
            reader.Skip(4);                              // export flags
            reader.Skip(4 * reader.ReadSize() + 16 + 4); // net objects, guid, package flags
            exports.push_back(std::move(entry));
        }
        return !header.Failed() && !reader.Failed();
    }

    namespace {
        // Returns the inline payload of a bulk data record, or nothing when it
        // is empty, stored elsewhere, or zlib-compressed.
        Bytes ReadBulk(Reader& reader) {
            const auto flags = reader.Read<std::uint32_t>();
            reader.Skip(4); // element count
            const auto size = reader.Read<std::int32_t>();
            reader.Skip(4); // file offset
            if ((flags & (kBulkStoredInSeparateFile | kBulkUnused)) || size <= 0) return {};
            const std::span<const std::uint8_t> bytes = reader.Take(static_cast<std::size_t>(size));
            if (reader.Failed() || (flags & kBulkCompressedZlib)) return {};
            Bytes payload;
            if (!(flags & kBulkCompressedLzo)) return Bytes(bytes.begin(), bytes.end());
            if (!DecompressChunk(bytes, 0, payload)) return {};
            return payload;
        }

        // Skips a tagged property list and returns the value of its Format property.
        std::string ReadFormat(const Package& package, Reader& reader) {
            std::string format;
            for (int count = 0; count < kMaxProperties && !reader.Failed(); ++count) {
                const std::string name = package.ReadName(reader);
                if (name == "none") return format;
                const std::string type = package.ReadName(reader);
                const std::size_t size = reader.ReadSize();
                reader.Skip(4); // array index
                if (type == "boolproperty") {
                    reader.Skip(1);
                } else if (type == "byteproperty") {
                    package.ReadName(reader); // enum
                    if (size != 8) {
                        reader.Skip(size);
                    } else if (name == "format") {
                        format = package.ReadName(reader);
                    } else {
                        package.ReadName(reader);
                    }
                } else {
                    if (type == "structproperty") package.ReadName(reader);
                    reader.Skip(size);
                }
            }
            return {};
        }

        using Color = std::array<std::uint8_t, 4>;

        Color Expand565(const unsigned int color) {
            const unsigned int red = (color >> 11) & 31;
            const unsigned int green = (color >> 5) & 63;
            const unsigned int blue = color & 31;
            return {static_cast<std::uint8_t>(red << 3 | red >> 2), static_cast<std::uint8_t>(green << 2 | green >> 4), static_cast<std::uint8_t>(blue << 3 | blue >> 2), 255};
        }

        // The four colors of a BC1 color block. DXT5 color blocks always use
        // four colors; DXT1 blocks with c0 <= c1 use three and transparency.
        std::array<Color, 4> ColorPalette(const std::uint8_t* block, const bool allowTransparency) {
            const unsigned int first = block[0] | block[1] << 8;
            const unsigned int second = block[2] | block[3] << 8;
            std::array<Color, 4> palette{Expand565(first), Expand565(second)};
            const bool fourColors = !allowTransparency || first > second;
            for (int channel = 0; channel < 3; ++channel) {
                const unsigned int a = palette[0][channel];
                const unsigned int b = palette[1][channel];
                palette[2][channel] = static_cast<std::uint8_t>(fourColors ? (2 * a + b) / 3 : (a + b) / 2);
                palette[3][channel] = static_cast<std::uint8_t>(fourColors ? (a + 2 * b) / 3 : 0);
            }
            palette[2][3] = 255;
            palette[3][3] = fourColors ? 255 : 0;
            return palette;
        }

        std::array<std::uint8_t, 16> AlphaBlock(const std::uint8_t* block) {
            std::array<std::uint8_t, 8> levels{block[0], block[1]};
            const unsigned int first = block[0];
            const unsigned int second = block[1];
            for (unsigned int step = 1; step < 7; ++step) {
                if (first > second) {
                    levels[step + 1] = static_cast<std::uint8_t>(((7 - step) * first + step * second) / 7);
                } else if (step < 5) {
                    levels[step + 1] = static_cast<std::uint8_t>(((5 - step) * first + step * second) / 5);
                }
            }
            if (first <= second) {
                levels[6] = 0;
                levels[7] = 255;
            }
            std::uint64_t indices = 0;
            for (int index = 0; index < 6; ++index)
                indices |= static_cast<std::uint64_t>(block[2 + index]) << (8 * index);
            std::array<std::uint8_t, 16> alpha{};
            for (int pixel = 0; pixel < 16; ++pixel)
                alpha[pixel] = levels[(indices >> (3 * pixel)) & 7];
            return alpha;
        }

        std::optional<Image> DecodeBlocks(const unsigned int width, const unsigned int height, const std::span<const std::uint8_t> pixels, const bool hasAlphaBlocks) {
            const std::size_t blockBytes = hasAlphaBlocks ? 16 : 8;
            const std::size_t blocksWide = (width + 3) / 4;
            const std::size_t blocksHigh = (height + 3) / 4;
            if (pixels.size() < blocksWide * blocksHigh * blockBytes) return std::nullopt;

            Image image{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
            for (std::size_t blockY = 0; blockY < blocksHigh; ++blockY) {
                for (std::size_t blockX = 0; blockX < blocksWide; ++blockX) {
                    const std::uint8_t* block = pixels.data() + (blockY * blocksWide + blockX) * blockBytes;
                    const std::uint8_t* colorBlock = hasAlphaBlocks ? block + 8 : block;
                    const std::array<Color, 4> palette = ColorPalette(colorBlock, !hasAlphaBlocks);
                    const std::array<std::uint8_t, 16> alpha = hasAlphaBlocks ? AlphaBlock(block) : std::array<std::uint8_t, 16>{};
                    const std::uint32_t indices = colorBlock[4] | colorBlock[5] << 8 | colorBlock[6] << 16 | static_cast<std::uint32_t>(colorBlock[7]) << 24;
                    for (std::size_t pixel = 0; pixel < 16; ++pixel) {
                        const std::size_t x = blockX * 4 + pixel % 4;
                        const std::size_t y = blockY * 4 + pixel / 4;
                        if (x >= width || y >= height) continue;
                        Color color = palette[(indices >> (2 * pixel)) & 3];
                        if (hasAlphaBlocks) color[3] = alpha[pixel];
                        std::copy(color.begin(), color.end(), image.pixels.begin() + static_cast<std::ptrdiff_t>((y * width + x) * 4));
                    }
                }
            }
            return image;
        }

        std::optional<Image> Decode(const std::string_view format, const unsigned int width, const unsigned int height, const std::span<const std::uint8_t> pixels) {
            if (width == 0 || height == 0 || width > kMaxTextureSize || height > kMaxTextureSize) return std::nullopt;
            if (format == "pf_dxt1") return DecodeBlocks(width, height, pixels, false);
            if (format == "pf_dxt5") return DecodeBlocks(width, height, pixels, true);
            if (format != "pf_a8r8g8b8" || pixels.size() < static_cast<std::size_t>(width) * height * 4) return std::nullopt;
            Image image{width, height, std::vector<std::uint8_t>(pixels.begin(), pixels.begin() + static_cast<std::ptrdiff_t>(width) * height * 4)};
            for (std::size_t offset = 0; offset < image.pixels.size(); offset += 4)
                std::swap(image.pixels[offset], image.pixels[offset + 2]); // BGRA to RGBA
            return image;
        }

        std::optional<Image> ReadTexture(const Package& package, const Export& entry) {
            const std::optional<Bytes> data = package.Slice(entry.offset, entry.size);
            if (!data) return std::nullopt;
            Reader reader(*data);
            reader.Skip(4); // net index
            const std::string format = ReadFormat(package, reader);
            ReadBulk(reader); // source art
            const std::size_t mipCount = reader.ReadSize();
            for (std::size_t mip = 0; mip < mipCount && !reader.Failed(); ++mip) {
                const Bytes pixels = ReadBulk(reader);
                const auto width = reader.Read<std::int32_t>();
                const auto height = reader.Read<std::int32_t>();
                if (!pixels.empty() && !reader.Failed() && width > 0 && height > 0) return Decode(format, static_cast<unsigned int>(width), static_cast<unsigned int>(height), pixels);
            }
            return std::nullopt;
        }
    } // namespace

    std::unordered_map<std::string, Image> ReadTextures(const std::filesystem::path& path, const std::span<const std::string> names) {
        Package package;
        if (!package.Open(path)) return {};
        return ReadTextures(package, names);
    }

    std::unordered_map<std::string, Image> ReadTextures(const Package& package, const std::span<const std::string> names) {
        std::unordered_map<std::string, Image> textures;
        for (const Export& entry : package.exports) {
            const bool isTexture = entry.classIndex < 0 && package.ClassName(entry) == "texture2d";
            if (!isTexture) continue;
            const std::string objectPath = package.ObjectPath(entry);
            for (const std::string& name : names) {
                const bool matches = name.find('.') == std::string::npos ? name == entry.name : name == objectPath;
                if (!matches || textures.contains(name)) continue;
                if (std::optional<Image> image = ReadTexture(package, entry)) textures.emplace(name, std::move(*image));
                break;
            }
        }
        return textures;
    }
} // namespace GamePackage
