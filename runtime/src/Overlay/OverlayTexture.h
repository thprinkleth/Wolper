#pragma once

#include <unknwn.h>

#include "ext/imgui/imgui.h"

// An image that ImGui draws, uploaded to the game's graphics device: a shader
// resource view with D3D11, a managed-pool texture (which survives device
// resets) with D3D9. Create and draw textures only on the presentation thread.
class OverlayTexture {
public:
    OverlayTexture() = default;
    ~OverlayTexture();
    OverlayTexture(OverlayTexture&& other) noexcept;
    OverlayTexture& operator=(OverlayTexture&& other) noexcept;
    OverlayTexture(const OverlayTexture&) = delete;
    OverlayTexture& operator=(const OverlayTexture&) = delete;

    // Uploads tightly packed RGBA8 pixels. Empty before the overlay owner's
    // first Present or when the device rejects the texture.
    static OverlayTexture Create(const void* rgbaPixels, unsigned width, unsigned height);
    // The device new textures are created on. A cache drops its textures
    // when this changes.
    static IUnknown* CurrentDevice();

    // ImTextureID_Invalid when empty.
    ImTextureID Id() const {
        return reinterpret_cast<ImTextureID>(resource_);
    }
    explicit operator bool() const {
        return resource_ != nullptr;
    }
    void Reset();

private:
    explicit OverlayTexture(IUnknown* resource) : resource_(resource) {}

    // ID3D11ShaderResourceView or IDirect3DTexture9, as the ImGui renderer
    // backend expects for an ImTextureID.
    IUnknown* resource_ = nullptr;
};
