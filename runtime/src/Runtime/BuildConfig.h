#pragma once

#include <cstdint>

// Each product DLL defines these in the ProductInfo.cpp that
// wolper_add_product() generates, so the shared runtime compiles once.
namespace BuildConfig {
    extern const wchar_t* const ProductName;
    // The VERSION its manifest gives wolper_add_product(); every product has its own.
    extern const char* const ProductVersion;
    extern const wchar_t* const SettingsFileName;
    extern const char* const MenuWindowId;
    // This product's bit in ProductExtensionApi::productFlag.
    extern const std::uint32_t ProductFlag;
    // This product's menu tab, or -1 when it has none.
    extern const int ProductTab;
    // Written as InputBinding stores them.
    inline constexpr int DefaultMenuKey = 0xA4;           // Left Alt
    inline constexpr int DefaultSearchKey = 0x1000 | 'F'; // Ctrl+F
} // namespace BuildConfig
