#include "src/Web/WebTexture.h"

#include <utility>

#include "src/Web/WebHost.h"

namespace Web {
    Texture::~Texture() {
        Release();
    }

    Texture::Texture(Texture&& other) noexcept : texture_(std::exchange(other.texture_, nullptr)), view_(std::exchange(other.view_, nullptr)) {}

    Texture& Texture::operator=(Texture&& other) noexcept {
        if (this != &other) {
            Release();
            texture_ = std::exchange(other.texture_, nullptr);
            view_ = std::exchange(other.view_, nullptr);
        }
        return *this;
    }

    void Texture::Release() {
        if (view_) wgpuTextureViewRelease(view_);
        if (texture_) wgpuTextureRelease(texture_);
        view_ = nullptr;
        texture_ = nullptr;
    }

    Texture Texture::FromRgba(const void* pixels, unsigned width, unsigned height) {
        Texture made;
        const WGPUDevice device = Device();
        if (!device || !pixels || !width || !height) return made;

        WGPUTextureDescriptor description{};
        description.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
        description.dimension = WGPUTextureDimension_2D;
        description.size = {width, height, 1};
        description.format = WGPUTextureFormat_RGBA8Unorm;
        description.mipLevelCount = 1;
        description.sampleCount = 1;
        made.texture_ = wgpuDeviceCreateTexture(device, &description);
        if (!made.texture_) return made;

        WGPUTexelCopyTextureInfo destination{};
        destination.texture = made.texture_;
        destination.aspect = WGPUTextureAspect_All;
        WGPUTexelCopyBufferLayout layout{};
        layout.bytesPerRow = width * 4;
        layout.rowsPerImage = height;
        const WGPUExtent3D extent{width, height, 1};
        wgpuQueueWriteTexture(Queue(), &destination, pixels, static_cast<std::size_t>(width) * height * 4, &layout, &extent);
        made.view_ = wgpuTextureCreateView(made.texture_, nullptr);
        return made;
    }
} // namespace Web
