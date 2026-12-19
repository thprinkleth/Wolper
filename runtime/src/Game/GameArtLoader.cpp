#include "GameArtLoader.h"

#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {
    std::filesystem::path CookedPackageDirectory() {
#ifdef _WIN32
        std::wstring path(32768, L'\0');
        const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
        if (length == 0 || length >= path.size()) return {};
        path.resize(length);
        // The game runs from <install>\Binaries\Win64.
        return std::filesystem::path(path).parent_path().parent_path().parent_path() / L"ChaosGame" / L"CookedPCConsole";
#else
        // Where the browser viewer mounts the game's folder (src/Game/upk/web/GameFolder.h).
        return "/game/ChaosGame/CookedPCConsole";
#endif
    }

    struct Request {
        std::string key;
        std::string package;
        std::string texture;
        GameArtLoader::Transform transform;
    };

    class Loader {
    public:
        Loader() = default;
        Loader(const Loader&) = delete;
        Loader& operator=(const Loader&) = delete;

        ~Loader() {
            {
                std::scoped_lock lock(mutex_);
                stopping_ = true;
            }
            if (worker_.joinable()) worker_.join();
        }

        void Add(Request request) {
            std::scoped_lock lock(mutex_);
            if (done_.contains(request.key) || !queued_.insert(request.key).second) return;
            pending_.push_back(std::move(request));
            StartWorkerLocked();
        }

        std::optional<GamePackage::Image> Take(const std::string& key) {
            std::scoped_lock lock(mutex_);
            const auto done = done_.find(key);
            if (done == done_.end()) return std::nullopt;
            GamePackage::Image image = std::move(done->second);
            done_.erase(done);
            return image;
        }

    private:
        void StartWorkerLocked() {
            if (running_ || stopping_) return;
            // A finished worker only has to leave Run, which needs no lock.
            if (worker_.joinable()) worker_.join();
            running_ = true;
            worker_ = std::thread([this] { Run(); });
        }

        void Run() {
            const std::filesystem::path directory = CookedPackageDirectory();
            while (true) {
                std::vector<Request> batch;
                {
                    std::scoped_lock lock(mutex_);
                    if (stopping_ || pending_.empty()) {
                        running_ = false;
                        return;
                    }
                    const std::string package = pending_.front().package;
                    for (auto request = pending_.begin(); request != pending_.end();) {
                        if (request->package != package) {
                            ++request;
                            continue;
                        }
                        batch.push_back(std::move(*request));
                        request = pending_.erase(request);
                    }
                }

                std::vector<std::string> textures;
                for (const Request& request : batch)
                    textures.push_back(request.texture);
                std::unordered_map<std::string, GamePackage::Image> images;
                if (!directory.empty()) images = GamePackage::ReadTextures(directory / (batch.front().package + ".upk"), textures);

                std::vector<std::pair<std::string, GamePackage::Image>> results;
                for (Request& request : batch) {
                    const auto image = images.find(request.texture);
                    GamePackage::Image result = image != images.end() ? image->second : GamePackage::Image{};
                    if (request.transform && !result.pixels.empty()) result = request.transform(std::move(result));
                    results.emplace_back(std::move(request.key), std::move(result));
                }

                std::scoped_lock lock(mutex_);
                for (auto& [key, image] : results) {
                    queued_.erase(key);
                    done_[key] = std::move(image);
                }
            }
        }

        std::mutex mutex_;
        std::deque<Request> pending_;
        std::unordered_set<std::string> queued_;
        std::unordered_map<std::string, GamePackage::Image> done_;
        std::thread worker_;
        bool running_ = false;
        bool stopping_ = false;
    };

    Loader g_loader;
} // namespace

namespace GameArtLoader {
    void Request(const std::string& key, const std::string& package, const std::string& texture, Transform transform) {
        g_loader.Add({key, package, texture, std::move(transform)});
    }

    std::optional<GamePackage::Image> Take(const std::string& key) {
        return g_loader.Take(key);
    }

    std::optional<GamePackage::Image> Take(const std::string& package, const std::string& texture) {
        const std::string key = package + '/' + texture;
        std::optional<GamePackage::Image> image = g_loader.Take(key);
        if (!image) Request(key, package, texture);
        return image;
    }
} // namespace GameArtLoader
