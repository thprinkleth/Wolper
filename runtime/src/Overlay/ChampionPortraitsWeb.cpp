#include "ChampionPortraits.h"

#include <optional>
#include <unordered_map>

#include "src/Game/ChampionNames.h"
#include "src/Game/GameArtLoader.h"
#include "src/Web/WebTexture.h"

// The same portraits as in game, read from the folder the page mounted at /game; drawn from the page's device.
namespace {
    constexpr const char* kPortraitPackage = "GameUI_SF";

    // Only the page's main thread draws, so these need no lock.
    std::unordered_map<std::string, Web::Texture> g_textures;
} // namespace

namespace ChampionPortraits {
    ImTextureID Get(const std::string& championName) {
        if (championName.empty()) return ImTextureID_Invalid;
        if (const auto existing = g_textures.find(championName); existing != g_textures.end()) return existing->second.Id();
        const std::optional<GamePackage::Image> image = GameArtLoader::Take(kPortraitPackage, ChampionNames::PortraitTexture(championName));
        if (!image) return ImTextureID_Invalid;
        return g_textures.emplace(championName, Web::Texture::FromRgba(image->pixels.data(), image->width, image->height)).first->second.Id();
    }

    void Shutdown() {
        g_textures.clear();
    }
} // namespace ChampionPortraits
