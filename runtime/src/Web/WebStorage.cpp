#include "src/Web/WebStorage.h"

#include <emscripten/wasmfs.h>

#include <system_error>
#include <filesystem>

namespace Web {
    bool MountPageStorage(const char* at) {
        if (backend_t storage = wasmfs_create_opfs_backend(); storage && wasmfs_create_directory(at, 0777, storage) == 0) return true;
        std::error_code ignored;
        std::filesystem::create_directories(at, ignored);
        return false;
    }
} // namespace Web
