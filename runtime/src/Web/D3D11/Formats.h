#pragma once

#include <webgpu/webgpu.h>

#include <cstdint>
#include <vector>

#include "dxgiformat.h"

namespace D3D11Web {
    // How texels a DXGI format names are kept on WebGPU: as they are, or converted on upload where WebGPU has no such format.
    enum class Conversion : std::uint8_t {
        None,
        Unorm16ToHalf, // R16, RG16, RGBA16 UNORM as the same channels in half floats.
        Rgb32ToRgba32  // R32G32B32 as RGBA with alpha 1.
    };

    struct FormatInfo {
        WGPUTextureFormat format = WGPUTextureFormat_Undefined;
        WGPUTextureFormat srgbPair = WGPUTextureFormat_Undefined; // The view format it also takes (sRGB or not).
        std::uint32_t blockBytes = 0;                             // Per texel, or per 4x4 block when compressed.
        std::uint32_t sourceBytes = 0;                            // Per texel or block as Direct3D lays it out, before a conversion.
        bool compressed = false;
        bool depth = false;
        bool stencil = false;
        Conversion conversion = Conversion::None;
    };

    // The texture format a resource of this DXGI format is made in. Undefined when WebGPU can't hold it.
    FormatInfo TextureFormat(DXGI_FORMAT format, bool depthBinding, bool unorm16);
    // The view format and aspect a view of this DXGI format reads or draws.
    struct ViewFormat {
        WGPUTextureFormat format = WGPUTextureFormat_Undefined;
        WGPUTextureAspect aspect = WGPUTextureAspect_All;
    };
    ViewFormat ViewFormatOf(DXGI_FORMAT format, const FormatInfo& texture);
    bool Renderable(WGPUTextureFormat format);
    bool Filterable(WGPUTextureFormat format, bool float32Filterable);
    bool Blendable(WGPUTextureFormat format, bool float32Blendable);
    bool IntegerFormat(WGPUTextureFormat format, bool& isUnsigned);
    WGPUVertexFormat VertexFormatOf(DXGI_FORMAT format);
    // 'f', 'u' or 'i': the shader type an attribute of this format arrives as.
    char VertexClassOf(DXGI_FORMAT format);
    std::uint32_t VertexFormatBytes(DXGI_FORMAT format);
    // Rewrites rows of one subresource as WebGPU keeps them. Returns the new row pitch.
    std::uint32_t Convert(Conversion conversion, const std::uint8_t* source, std::uint32_t sourcePitch, std::uint32_t width, std::uint32_t rows, std::vector<std::uint8_t>& out, std::uint32_t channels);
    std::uint32_t ChannelsOf(DXGI_FORMAT format);
} // namespace D3D11Web
