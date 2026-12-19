#pragma once

#include "ext/json.hpp"

namespace Settings {
    using Json = nlohmann::json;
    using ResetProductFn = void (*)();
    using LoadProductFn = void (*)(const Json&);
    using SaveProductFn = void (*)(Json& root, Json& features, Json& keybinds);

    struct ProductProvider {
        ResetProductFn reset = nullptr;
        LoadProductFn load = nullptr;
        SaveProductFn save = nullptr;
    };

    void RegisterProduct(ProductProvider provider);
} // namespace Settings

void InitializeSettings(bool ownsOverlayRuntime);
void LoadSettings();
void RefreshSettingsStorage();
void SaveSettings();
