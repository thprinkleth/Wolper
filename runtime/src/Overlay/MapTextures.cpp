#include "MapTextures.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <utility>

#include "src/Game/GameArtLoader.h"
#include "src/Game/MapPictures.h"
#include "src/Overlay/OverlayTexture.h"

namespace {
    struct Loaded {
        OverlayTexture texture;
        float aspect = 1.0f;
    };

    // The part of a loading screen's width that is shown: its sides fade into
    // the team colours.
    constexpr float kLeft = 0.17f;
    constexpr float kRight = 0.83f;
    constexpr unsigned kSmallHeight = 320;
    constexpr unsigned kLargeHeight = 540;

    // Only the Present thread draws, so these need no lock.
    std::unordered_map<int, Loaded> g_pictures;
    std::unordered_map<std::string, int> g_sources;
    IUnknown* g_device = nullptr;

    int SourceOf(const std::string& level) {
        if (const auto known = g_sources.find(level); known != g_sources.end()) return known->second;
        return g_sources.emplace(level, MapPictures::Find(level)).first->second;
    }

    // Averages every source pixel under a target pixel: the pictures are shown
    // far smaller than they are and have no smaller levels.
    GamePackage::Image CutAndScale(const GamePackage::Image& image, const unsigned tallest) {
        if (image.pixels.size() != static_cast<std::size_t>(image.width) * image.height * 4) return {};
        const auto left = static_cast<unsigned>(static_cast<float>(image.width) * kLeft);
        const unsigned cutWidth = static_cast<unsigned>(static_cast<float>(image.width) * kRight) - left;
        if (cutWidth == 0 || image.height == 0) return {};

        GamePackage::Image result;
        result.height = std::min(image.height, tallest);
        result.width = std::max(1u, cutWidth * result.height / image.height);
        result.pixels.resize(static_cast<std::size_t>(result.width) * result.height * 4);
        for (unsigned y = 0; y < result.height; ++y) {
            const unsigned fromY = y * image.height / result.height;
            const unsigned toY = std::max(fromY + 1, (y + 1) * image.height / result.height);
            for (unsigned x = 0; x < result.width; ++x) {
                const unsigned fromX = left + x * cutWidth / result.width;
                const unsigned toX = std::max(fromX + 1, left + (x + 1) * cutWidth / result.width);
                unsigned sums[3] = {};
                for (unsigned sourceY = fromY; sourceY < toY; ++sourceY) {
                    const std::uint8_t* source = image.pixels.data() + (static_cast<std::size_t>(sourceY) * image.width + fromX) * 4;
                    for (unsigned sourceX = fromX; sourceX < toX; ++sourceX, source += 4)
                        for (int channel = 0; channel < 3; ++channel)
                            sums[channel] += source[channel];
                }
                const unsigned count = (toX - fromX) * (toY - fromY);
                std::uint8_t* target = result.pixels.data() + (static_cast<std::size_t>(y) * result.width + x) * 4;
                for (int channel = 0; channel < 3; ++channel)
                    target[channel] = static_cast<std::uint8_t>((sums[channel] + count / 2) / count);
                target[3] = 255;
            }
        }
        return result;
    }
} // namespace

namespace MapTextures {
    Picture Get(const std::string& level, const Size size) {
        const int source = SourceOf(level);
        if (source < 0) return {};
        if (IUnknown* device = OverlayTexture::CurrentDevice(); device != g_device) {
            g_pictures.clear();
            g_device = device;
        }
        if (!g_device) return {};

        const bool large = size == Size::Large;
        const int slot = source * 2 + (large ? 1 : 0);
        if (const auto known = g_pictures.find(slot); known != g_pictures.end()) return {known->second.texture.Id(), known->second.aspect};

        const char* texture = MapPictures::Sources[static_cast<std::size_t>(source)].texture;
        const std::string key = std::string(large ? "large map/" : "small map/") + texture;
        const std::optional<GamePackage::Image> image = GameArtLoader::Take(key);
        if (!image) {
            GameArtLoader::Request(key, MapPictures::Package, texture, [tallest = large ? kLargeHeight : kSmallHeight](GamePackage::Image whole) { return CutAndScale(whole, tallest); });
            return {};
        }
        Loaded loaded{OverlayTexture::Create(image->pixels.data(), image->width, image->height), image->height > 0 ? static_cast<float>(image->width) / static_cast<float>(image->height) : 1.0f};
        const Loaded& kept = g_pictures.emplace(slot, std::move(loaded)).first->second;
        return {kept.texture.Id(), kept.aspect};
    }

    void Cover(const Picture& picture, const ImVec2& area, ImVec2& uv0, ImVec2& uv1) {
        uv0 = ImVec2(0.0f, 0.0f);
        uv1 = ImVec2(1.0f, 1.0f);
        if (area.x <= 0.0f || area.y <= 0.0f || picture.aspect <= 0.0f) return;
        const float shown = area.x / area.y;
        if (shown < picture.aspect) {
            uv0.x = (1.0f - shown / picture.aspect) * 0.5f;
            uv1.x = 1.0f - uv0.x;
        } else {
            uv0.y = (1.0f - picture.aspect / shown) * 0.5f;
            uv1.y = 1.0f - uv0.y;
        }
    }
} // namespace MapTextures
