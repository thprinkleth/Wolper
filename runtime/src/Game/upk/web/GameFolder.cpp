// The game's folder in the browser's reader: a read-only WasmFS backend whose reads are proxied to one thread,
// where GameFolder.js gets the bytes from the folder the viewer picked (its handle kept in IndexedDB), or from the
// page's own /game/ over HTTP range requests on a development server. Modelled on emscripten's fetch backend,
// without its cache of every chunk ever read.

#include "src/Game/upk/web/GameFolder.h"

#include <emscripten/wasmfs.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <sstream>
#include <string>

#include "backend.h"
#include "paths.h"
#include "proxied_async_js_impl_backend.h"
#include "virtual.h"
#include "wasmfs.h"

extern "C" void _game_folder_setup_js(wasmfs::backend_t backend);

namespace {
    class GameFile : public wasmfs::ProxiedAsyncJSImplFile {
    public:
        GameFile(std::string path, mode_t mode, wasmfs::backend_t backend, emscripten::ProxyWorker& proxy) : ProxiedAsyncJSImplFile(mode, backend, proxy), path_(std::move(path)) {}

        const std::string& Path() const {
            return path_;
        }

        void SetSize(off_t size) {
            size_ = size;
        }

    private:
        // As the folder's listing has it: asking the proxy thread would be a trip there for every open and stat.
        off_t getSize() override {
            return size_;
        }

        std::string path_;
        off_t size_ = 0;
    };

    class GameDirectory : public wasmfs::MemoryDirectory {
    public:
        GameDirectory(std::string path, mode_t mode, wasmfs::backend_t backend, emscripten::ProxyWorker& proxy) : MemoryDirectory(mode, backend), path_(std::move(path)), proxy_(proxy) {}

        std::shared_ptr<wasmfs::DataFile> insertDataFile(const std::string& name, mode_t mode) override {
            auto child = std::make_shared<GameFile>(ChildPath(name), mode, getBackend(), proxy_);
            insertChild(name, child);
            return child;
        }

        std::shared_ptr<wasmfs::Directory> insertDirectory(const std::string& name, mode_t mode) override {
            auto child = std::make_shared<GameDirectory>(ChildPath(name), mode, getBackend(), proxy_);
            insertChild(name, child);
            return child;
        }

    private:
        std::string ChildPath(const std::string& name) const {
            return path_.empty() ? name : path_ + '/' + name;
        }

        std::string path_;
        emscripten::ProxyWorker& proxy_;
    };

    class GameBackend : public wasmfs::ProxiedAsyncJSBackend {
    public:
        GameBackend() : ProxiedAsyncJSBackend([](wasmfs::backend_t backend) { _game_folder_setup_js(backend); }) {}

        std::shared_ptr<wasmfs::DataFile> createFile(mode_t mode) override {
            return std::make_shared<GameFile>("", mode, this, proxy);
        }

        std::shared_ptr<wasmfs::Directory> createDirectory(mode_t mode) override {
            return std::make_shared<GameDirectory>("", mode, this, proxy);
        }
    };
} // namespace

extern "C" {
const char* _game_folder_file_path(void* file) {
    return static_cast<GameFile*>(file)->Path().c_str();
}

// Off the main browser thread, as the backend's proxy thread can't start synchronously there. Names are
// case-insensitive, as on Windows, which Match Ledger's requests rely on.
int game_folder_mount(const char* at) {
    const std::string root = at;
    const auto game = reinterpret_cast<backend_t>(wasmfs::wasmFS.addBackend(std::make_unique<GameBackend>()));
    const backend_t backend = wasmfs_create_icase_backend(game);
    // Writable only so the tree can be made; the backend refuses every write.
    if (wasmfs_create_directory(root.c_str(), 0777, backend) < 0) return -1;
    // `.list` is made up by GameFolder.js: one "path<TAB>size<TAB>modified" line per file.
    const int listed = wasmfs_create_file((root + "/.list").c_str(), 0444, backend);
    if (listed < 0) return -1;
    close(listed);

    FILE* list = std::fopen((root + "/.list").c_str(), "rb");
    if (!list) return -1;
    std::string text;
    char buffer[65536];
    for (std::size_t n; (n = std::fread(buffer, 1, sizeof(buffer), list)) > 0;)
        text.append(buffer, n);
    std::fclose(list);

    int files = 0;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        const auto tab = line.find('\t');
        if (tab == std::string::npos) continue;
        const std::string path = line.substr(0, tab);
        for (auto slash = path.find('/'); slash != std::string::npos; slash = path.find('/', slash + 1))
            wasmfs_create_directory((root + "/" + path.substr(0, slash)).c_str(), 0777, backend);
        const std::string full = root + "/" + path;
        const int made = wasmfs_create_file(full.c_str(), 0444, backend);
        if (made < 0) continue;
        close(made);
        ++files;
        auto parsed = wasmfs::path::parseFile(full);
        if (parsed.getError()) continue;
        auto file = parsed.getFile();
        std::static_pointer_cast<GameFile>(wasmfs::devirtualize(file))->SetSize(static_cast<off_t>(std::strtod(line.c_str() + tab + 1, nullptr)));
        // The file's own time, not the mount's: the reader keeps its package index across visits by size and time.
        if (const auto timeTab = line.find('\t', tab + 1); timeTab != std::string::npos) file->locked().setMTime(std::strtod(line.c_str() + timeTab + 1, nullptr));
    }
    return files;
}
}
