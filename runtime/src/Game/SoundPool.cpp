#include "SoundPool.h"

#include <cstddef>
#include <cstdint>
#include <cstring>

#include <windows.h>

#include "src/Platform/DebugLog.h"

namespace SoundPool {
    namespace {
        constexpr std::uint32_t kEnlargedSize = 64u * 1024 * 1024;
        // The engine starts Wwise with these defaults unchanged; the default pool
        // size is the immediate of `mov dword [rcx+0xC], 0x1000000` at +9.
        constexpr char kDefaultInitSettingsExport[] = "?GetDefaultInitSettings@SoundEngine@AK@@YAXAEAUAkInitSettings@@@Z";
        constexpr char kIsInitializedExport[] = "?IsInitialized@SoundEngine@AK@@YA_NXZ";
        constexpr std::uint8_t kSizeStore[] = {0xC7, 0x41, 0x0C};
        constexpr std::uint32_t kOriginalSize = 16u * 1024 * 1024;
        constexpr std::ptrdiff_t kSizeStoreOffset = 9;
    } // namespace

    void EnlargeBeforeEngineStart() {
        const HMODULE game = GetModuleHandleW(L"Paladins.exe");
        if (!game) return;
        auto* const defaults = reinterpret_cast<std::uint8_t*>(GetProcAddress(game, kDefaultInitSettingsExport));
        const auto isInitialized = reinterpret_cast<bool (*)()>(GetProcAddress(game, kIsInitializedExport));
        if (!defaults || !isInitialized) {
            DebugLog::Print("sound pool size unchanged: Wwise export missing");
            return;
        }
        std::uint8_t* const store = defaults + kSizeStoreOffset;
        std::uint8_t* const size = store + sizeof(kSizeStore);
        std::uint32_t current = 0;
        std::memcpy(&current, size, sizeof(current));
        // Another module of this runtime may have been first.
        if (std::memcmp(store, kSizeStore, sizeof(kSizeStore)) == 0 && current == kEnlargedSize) return;
        if (isInitialized()) {
            DebugLog::Print("sound pool size unchanged: Wwise already started");
            return;
        }
        if (std::memcmp(store, kSizeStore, sizeof(kSizeStore)) != 0 || current != kOriginalSize) {
            DebugLog::Print("sound pool size unchanged: default settings differ");
            return;
        }

        DWORD protection = 0;
        if (!VirtualProtect(size, sizeof(kEnlargedSize), PAGE_EXECUTE_READWRITE, &protection)) {
            DebugLog::Print("sound pool size unchanged: code not writable (error %lu)", GetLastError());
            return;
        }
        std::memcpy(size, &kEnlargedSize, sizeof(kEnlargedSize));
        VirtualProtect(size, sizeof(kEnlargedSize), protection, &protection);
        FlushInstructionCache(GetCurrentProcess(), size, sizeof(kEnlargedSize));
        DebugLog::Print("sound pool: Wwise default pool set to %u MB", kEnlargedSize / (1024 * 1024));
    }
} // namespace SoundPool
