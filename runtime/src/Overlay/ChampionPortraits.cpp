#include "ChampionPortraits.h"

#include <optional>
#include <unordered_map>

#include "SDK.hpp"
#include "src/Game/ChampionNames.h"
#include "src/Game/GameArtLoader.h"
#include "src/Overlay/OverlayTexture.h"

namespace {
    // The in-match UI package whose championicons are the HUD portraits.
    constexpr const char* kPortraitPackage = "GameUI_SF";

    // Only the Present thread renders, so these need no lock.
    std::unordered_map<std::string, OverlayTexture> g_textures;
    IUnknown* g_device = nullptr;
} // namespace

namespace ChampionPortraits {
    std::string ChampionName(const ATgPawn* pawn) {
        if (!pawn || !pawn->Class) return {};

        static std::unordered_map<const UClass*, std::string> cache;
        const auto cached = cache.find(pawn->Class);
        if (cached != cache.end()) return cached->second;

        const std::string className = pawn->Class->GetName();
        const std::string_view mapped = ChampionNames::FromPawnClassName(className);
        const std::string resolved = mapped.empty() ? className : std::string(mapped);
        cache.emplace(pawn->Class, resolved);
        return resolved;
    }

    ImTextureID Get(const std::string& championName) {
        if (championName.empty()) return ImTextureID_Invalid;
        if (IUnknown* device = OverlayTexture::CurrentDevice(); device != g_device) {
            g_textures.clear();
            g_device = device;
        }
        if (!g_device) return ImTextureID_Invalid;

        if (const auto existing = g_textures.find(championName); existing != g_textures.end()) return existing->second.Id();
        const std::optional<GamePackage::Image> image = GameArtLoader::Take(kPortraitPackage, ChampionNames::PortraitTexture(championName));
        if (!image) return ImTextureID_Invalid;
        return g_textures.emplace(championName, OverlayTexture::Create(image->pixels.data(), image->width, image->height)).first->second.Id();
    }

    void Shutdown() {
        g_textures.clear();
        g_device = nullptr;
    }
} // namespace ChampionPortraits
