#include "OverlayTexture.h"

#include <cstdint>
#include <cstring>
#include <d3d11.h>
#include <d3d9.h>
#include <utility>
#include <wrl/client.h>

#include "src/Runtime/ProductExtension.h"

namespace {
    using Microsoft::WRL::ComPtr;

    IUnknown* CreateD3D11(ID3D11Device* device, const void* rgbaPixels, unsigned width, unsigned height) {
        D3D11_TEXTURE2D_DESC description{};
        description.Width = width;
        description.Height = height;
        description.MipLevels = 1;
        description.ArraySize = 1;
        description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        description.SampleDesc.Count = 1;
        description.Usage = D3D11_USAGE_IMMUTABLE;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA imageData{rgbaPixels, width * 4, 0};

        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> view;
        if (FAILED(device->CreateTexture2D(&description, &imageData, &texture))) return nullptr;
        if (FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, &view))) return nullptr;
        return view.Detach();
    }

    IUnknown* CreateD3D9(IDirect3DDevice9* device, const void* rgbaPixels, unsigned width, unsigned height) {
        ComPtr<IDirect3DTexture9> texture;
        if (FAILED(device->CreateTexture(width, height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &texture, nullptr))) return nullptr;
        D3DLOCKED_RECT locked{};
        if (FAILED(texture->LockRect(0, &locked, nullptr, 0))) return nullptr;
        // A8R8G8B8 stores each pixel as B, G, R, A bytes.
        const auto* source = static_cast<const std::uint8_t*>(rgbaPixels);
        for (unsigned y = 0; y < height; ++y) {
            auto* row = static_cast<std::uint8_t*>(locked.pBits) + static_cast<std::size_t>(y) * locked.Pitch;
            for (unsigned x = 0; x < width; ++x, source += 4) {
                row[x * 4 + 0] = source[2];
                row[x * 4 + 1] = source[1];
                row[x * 4 + 2] = source[0];
                row[x * 4 + 3] = source[3];
            }
        }
        texture->UnlockRect(0);
        return texture.Detach();
    }
} // namespace

OverlayTexture::~OverlayTexture() {
    Reset();
}

OverlayTexture::OverlayTexture(OverlayTexture&& other) noexcept : resource_(std::exchange(other.resource_, nullptr)) {}

OverlayTexture& OverlayTexture::operator=(OverlayTexture&& other) noexcept {
    if (this != &other) {
        Reset();
        resource_ = std::exchange(other.resource_, nullptr);
    }
    return *this;
}

void OverlayTexture::Reset() {
    if (resource_) std::exchange(resource_, nullptr)->Release();
}

OverlayTexture OverlayTexture::Create(const void* rgbaPixels, unsigned width, unsigned height) {
    if (!rgbaPixels || width == 0 || height == 0) return {};
    const ProductGraphicsDevice graphics = ProductExtension::GraphicsDevice();
    if (!graphics.device) return {};
    switch (graphics.renderer) {
        case ProductRenderer::D3D11:
            return OverlayTexture(CreateD3D11(static_cast<ID3D11Device*>(graphics.device), rgbaPixels, width, height));
        case ProductRenderer::D3D9:
            return OverlayTexture(CreateD3D9(static_cast<IDirect3DDevice9*>(graphics.device), rgbaPixels, width, height));
        default:
            return {};
    }
}

IUnknown* OverlayTexture::CurrentDevice() {
    return ProductExtension::GraphicsDevice().device;
}
