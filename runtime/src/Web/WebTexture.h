#pragma once

#include <webgpu/webgpu.h>

#include "ext/imgui/imgui.h"

namespace Web {
    // An RGBA8 image on the page's device that ImGui draws by its view. Browser main thread.
    class Texture {
    public:
        Texture() = default;
        ~Texture();
        Texture(Texture&& other) noexcept;
        Texture& operator=(Texture&& other) noexcept;
        Texture(const Texture&) = delete;
        Texture& operator=(const Texture&) = delete;

        // Tightly packed RGBA8 pixels. Empty before the device is ready.
        static Texture FromRgba(const void* pixels, unsigned width, unsigned height);

        ImTextureID Id() const {
            return view_ ? reinterpret_cast<ImTextureID>(view_) : ImTextureID_Invalid;
        }

    private:
        void Release();

        WGPUTexture texture_ = nullptr;
        WGPUTextureView view_ = nullptr;
    };
} // namespace Web
