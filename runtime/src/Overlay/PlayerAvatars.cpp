#include "PlayerAvatars.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <climits>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "ext/json.hpp"
#include "src/Game/GamePackage.h"
#include "src/Game/UpkTool.h"
#include "src/Overlay/OverlayTexture.h"
#include "src/Runtime/BuildConfig.h"

namespace {
    namespace fs = std::filesystem;
    using Json = nlohmann::json;

    // Enough for many lobbies and player searches; most avatars are 64 KB of pixels.
    constexpr size_t kAvatarLimit = 256;
    // Avatar_Default, which the game draws for a card with no avatar.
    constexpr unsigned kDefaultAvatar = 23120;
    constexpr wchar_t kPackage[] = L"GameUI_SF.upk";
    // Opening the game's tables takes a moment, and a lobby's avatars come in a wave.
    constexpr auto kKeepTablesOpen = std::chrono::seconds(30);

    std::string Lower(std::string text) {
        std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    }

    unsigned UnsignedOf(const Json& row, const char* field) {
        const auto value = row.find(field);
        return value != row.end() && value->is_number_integer() ? static_cast<unsigned>(std::clamp<std::int64_t>(value->get<std::int64_t>(), 0, UINT_MAX)) : 0;
    }

    std::string StringOf(const Json& row, const char* field) {
        const auto value = row.find(field);
        return value != row.end() && value->is_string() ? value->get<std::string>() : std::string{};
    }

    // A table row's own fields, or null.
    Json RowWhere(UpkTool::Tables& tables, const char* table, const char* key, unsigned value) {
        const UpkTool::Reply hits = tables.Call("mcts.find", {{"table", table}, {"key", key}, {"value", value}});
        if (!hits.error.empty() || !hits.result.is_array() || hits.result.empty()) return nullptr;
        const UpkTool::Reply rows = tables.Call("mcts.rows", {{"table", table}, {"offset", hits.result[0]}, {"limit", 1}});
        if (!rows.error.empty() || !rows.result.is_object()) return nullptr;
        const auto list = rows.result.find("rows");
        if (list == rows.result.end() || !list->is_array() || list->empty() || !(*list)[0].is_array() || (*list)[0].size() < 2) return nullptr;
        const Json& row = (*list)[0][1];
        return row.is_object() ? row : Json();
    }

    // The movie an avatar's icon names is usually its own name, but not always: the icon Avatar_Beta_Tester
    // draws ..\Avatars\Avatar_BetaTester.swf. The texture resource's file wins (a few name it without the .swf).
    std::vector<std::string> MovieNames(const std::string& iconName, std::string resource) {
        std::vector<std::string> names;
        std::replace(resource.begin(), resource.end(), '\\', '/');
        const fs::path file(resource);
        const std::string extension = Lower(file.extension().string());
        if (Lower(resource).find("/avatars/") != std::string::npos && (extension.empty() || extension == ".swf")) names.push_back(Lower(file.stem().string()));
        if (!iconName.empty() && std::find(names.begin(), names.end(), Lower(iconName)) == names.end()) names.push_back(Lower(iconName));
        return names;
    }

    bool IsHex(std::string_view text) {
        return !text.empty() && std::all_of(text.begin(), text.end(), [](unsigned char c) { return std::isxdigit(c) != 0; });
    }

    // Each avatar movie's art is a Texture2D named after it (avatars.<movie>_i<character id in hex>), some a group
    // deeper (avatars.avatar_monstercat.avatar_anim_monstercat_skye_i1). Its first picture, _i1 where there is one.
    std::optional<std::string> TextureOf(const std::vector<std::string>& textures, const std::vector<std::string>& names) {
        for (const std::string& name : names) {
            std::optional<std::string> found;
            for (const std::string& path : textures) {
                const std::string lower = Lower(path);
                const std::string own = "." + name + "_i";
                const std::size_t at = lower.rfind(own);
                if (at == std::string::npos || lower.find('.', at + 1) != std::string::npos) continue;
                const std::string_view character = std::string_view(lower).substr(at + own.size());
                if (!IsHex(character)) continue;
                if (character == "1") return path;
                if (!found) found = path;
            }
            if (found) return found;
        }
        return std::nullopt;
    }

    // Each product has its own, as two loaded ones would write over each other's.
    fs::path CacheFile() {
        wchar_t local[MAX_PATH];
        const DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
        if (!length || length >= MAX_PATH) return {};
        return fs::path(local) / L"Wolper" / fs::path(BuildConfig::SettingsFileName).stem() / L"avatar-textures.json";
    }

    // Of every file in the game's folder, so an update reads the tables again.
    std::string GameStamp() {
        std::uint64_t hash = 0xCBF29CE484222325ull;
        const auto mix = [&hash](const void* data, std::size_t size) {
            for (const auto byte : std::span(static_cast<const std::uint8_t*>(data), size))
                hash = (hash ^ byte) * 0x100000001B3ull;
        };
        WIN32_FIND_DATAW found{};
        const HANDLE search = FindFirstFileExW((UpkTool::CookedFolder() / L"*").c_str(), FindExInfoBasic, &found, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (search == INVALID_HANDLE_VALUE) return {};
        do {
            if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            mix(found.cFileName, std::wcslen(found.cFileName) * sizeof(wchar_t));
            mix(&found.nFileSizeLow, sizeof(found.nFileSizeLow));
            mix(&found.nFileSizeHigh, sizeof(found.nFileSizeHigh));
            mix(&found.ftLastWriteTime, sizeof(found.ftLastWriteTime));
        } while (FindNextFileW(search, &found));
        FindClose(search);
        return std::to_string(hash);
    }

    struct Read {
        bool done = false;
        // Empty when done and the avatar has no picture that could be read.
        std::optional<GamePackage::Image> image;
    };

    class Avatars {
    public:
        PlayerAvatars::Avatar Get(unsigned avatarItemId) {
            if (avatarItemId == 0) avatarItemId = kDefaultAvatar;
            if (IUnknown* device = OverlayTexture::CurrentDevice(); device != device_) {
                textures_.clear();
                device_ = device;
            }
            if (!device_) return {};
            if (const auto texture = textures_.find(avatarItemId); texture != textures_.end()) return {texture->second.Id(), false};

            std::optional<GamePackage::Image> image;
            {
                std::scoped_lock lock(mutex_);
                const auto [read, added] = reads_.try_emplace(avatarItemId);
                if (added) {
                    if (reads_.size() > kAvatarLimit) {
                        reads_.erase(avatarItemId);
                        return {ImTextureID_Invalid, true};
                    }
                    queue_.push_back(avatarItemId);
                    StartWorkerLocked();
                    wake_.notify_one();
                    return {};
                }
                if (!read->second.done) return {};
                if (!read->second.image) return {ImTextureID_Invalid, true};
                // Kept as pixels until uploaded, so a device change can upload it again.
                image = read->second.image;
            }
            OverlayTexture texture = OverlayTexture::Create(image->pixels.data(), image->width, image->height);
            if (!texture) return {ImTextureID_Invalid, true};
            return {textures_.emplace(avatarItemId, std::move(texture)).first->second.Id(), false};
        }

    private:
        // The thread keeps the module loaded while it runs and lets go as it exits, so nothing ever waits for it:
        // an unload or exit would wait under the loader lock, which the thread needs to exit.
        void StartWorkerLocked() {
            if (running_) return;
            HMODULE module = nullptr;
            if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(&Thread), &module)) return;
            if (HANDLE thread = CreateThread(nullptr, 0, &Thread, module, 0, nullptr)) {
                SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL);
                CloseHandle(thread);
                running_ = true;
            } else {
                FreeLibrary(module);
            }
        }

        static DWORD WINAPI Thread(void* module);

        void Work() {
            UpkTool::Tables tables;
            for (;;) {
                unsigned avatarItemId = 0;
                {
                    std::unique_lock lock(mutex_);
                    if (!wake_.wait_for(lock, kKeepTablesOpen, [this] { return !queue_.empty(); })) {
                        running_ = false;
                        return;
                    }
                    avatarItemId = queue_.front();
                    queue_.pop_front();
                }

                std::optional<GamePackage::Image> image = ReadAvatar(tables, avatarItemId);

                std::scoped_lock lock(mutex_);
                Read& read = reads_[avatarItemId];
                read.done = true;
                read.image = std::move(image);
            }
        }

        // Worker thread only, from here down.
        std::optional<GamePackage::Image> ReadAvatar(UpkTool::Tables& tables, const unsigned avatarItemId) {
            LoadKnown();
            std::optional<std::string> texture;
            if (const auto known = known_.find(avatarItemId); known != known_.end()) {
                texture = known->second;
            } else {
                texture = Resolve(tables, avatarItemId);
                if (texture) {
                    known_.emplace(avatarItemId, *texture);
                    SaveKnown();
                }
            }
            if (!texture) return std::nullopt;
            auto images = GamePackage::ReadTextures(UpkTool::CookedFolder() / kPackage, std::span(&*texture, 1));
            const auto found = images.find(*texture);
            if (found == images.end()) return std::nullopt;
            return std::move(found->second);
        }

        // DATA_SET_ITEMS names the avatar's icon, the icon its movie (and the movie's resource), and the movie its art.
        std::optional<std::string> Resolve(UpkTool::Tables& tables, const unsigned avatarItemId) {
            const Json item = RowWhere(tables, "DATA_SET_ITEMS", "ITEM_ID", avatarItemId);
            if (!item.is_object()) return std::nullopt;
            const Json icon = RowWhere(tables, "DATA_SET_ICONS", "ICON_ID", UnsignedOf(item, "ICON_ID"));
            if (!icon.is_object()) return std::nullopt;
            std::string resource;
            if (const unsigned resourceId = UnsignedOf(icon, "TEXTURE_RES_ID")) {
                const Json named = RowWhere(tables, "DATA_SET_RESOURCES", "RES_ID", resourceId);
                if (named.is_object()) resource = StringOf(named, "NAME");
            }
            return TextureOf(Textures(), MovieNames(StringOf(icon, "NAME"), resource));
        }

        const std::vector<std::string>& Textures() {
            if (textures_listed_) return textures_list_;
            textures_listed_ = true;
            GamePackage::Package package;
            if (!package.Open(UpkTool::CookedFolder() / kPackage)) return textures_list_;
            for (const GamePackage::Export& entry : package.exports) {
                if (entry.classIndex >= 0 || package.ClassName(entry) != "texture2d") continue;
                std::string path = package.ObjectPath(entry);
                if (Lower(path).starts_with("avatars.")) textures_list_.push_back(std::move(path));
            }
            return textures_list_;
        }

        // Which texture each avatar is, kept for the game's current files: a session after the first needs no tables.
        void LoadKnown() {
            if (stamp_) return;
            stamp_ = GameStamp();
            const fs::path file = CacheFile();
            if (stamp_->empty() || file.empty()) return;
            std::ifstream in(file, std::ios::binary);
            const Json root = Json::parse(in, nullptr, false);
            if (!root.is_object() || root.value("stamp", std::string()) != *stamp_) return;
            const auto textures = root.find("textures");
            if (textures == root.end() || !textures->is_object()) return;
            for (const auto& [id, texture] : textures->items()) {
                char* end = nullptr;
                const unsigned long avatarItemId = std::strtoul(id.c_str(), &end, 10);
                if (end != id.c_str() && *end == '\0' && texture.is_string()) known_.emplace(static_cast<unsigned>(avatarItemId), texture.get<std::string>());
            }
        }

        void SaveKnown() {
            const fs::path file = CacheFile();
            if (!stamp_ || stamp_->empty() || file.empty()) return;
            Json textures = Json::object();
            for (const auto& [id, texture] : known_)
                textures[std::to_string(id)] = texture;
            std::error_code error;
            fs::create_directories(file.parent_path(), error);
            fs::path partial = file;
            partial += L".part";
            {
                std::ofstream out(partial, std::ios::binary | std::ios::trunc);
                out << Json{{"stamp", *stamp_}, {"textures", std::move(textures)}}.dump();
                if (!out) return;
            }
            if (!MoveFileExW(partial.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) fs::remove(partial, error);
        }

        // Presentation thread only.
        std::unordered_map<unsigned, OverlayTexture> textures_;
        IUnknown* device_ = nullptr;

        std::mutex mutex_;
        std::condition_variable wake_;
        std::unordered_map<unsigned, Read> reads_;
        std::deque<unsigned> queue_;
        bool running_ = false;

        std::optional<std::string> stamp_;
        std::unordered_map<unsigned, std::string> known_;
        bool textures_listed_ = false;
        std::vector<std::string> textures_list_;
    };

    // Never destroyed, as its thread can outlast every destructor.
    Avatars& Instance() {
        static Avatars& avatars = *new Avatars;
        return avatars;
    }

    DWORD WINAPI Avatars::Thread(void* module) {
        Instance().Work();
        FreeLibraryAndExitThread(static_cast<HMODULE>(module), 0);
    }
} // namespace

namespace PlayerAvatars {
    Avatar Get(const unsigned avatarItemId) {
        return Instance().Get(avatarItemId);
    }
} // namespace PlayerAvatars
