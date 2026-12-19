#pragma once

#include "ext/imgui/imgui.h"

namespace MenuLogo {
    ImTextureID Get(int* outWidth = nullptr, int* outHeight = nullptr);
    void Shutdown();
} // namespace MenuLogo
