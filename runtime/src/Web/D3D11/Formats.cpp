#include "src/Web/D3D11/Formats.h"

#include <cstring>

namespace D3D11Web {
    namespace {
        FormatInfo Plain(WGPUTextureFormat format, std::uint32_t bytes, WGPUTextureFormat pair = WGPUTextureFormat_Undefined) {
            FormatInfo info;
            info.format = format;
            info.srgbPair = pair;
            info.blockBytes = bytes;
            info.sourceBytes = bytes;
            return info;
        }

        FormatInfo Block(WGPUTextureFormat format, std::uint32_t bytes, WGPUTextureFormat pair = WGPUTextureFormat_Undefined) {
            FormatInfo info = Plain(format, bytes, pair);
            info.compressed = true;
            return info;
        }

        FormatInfo Depth(WGPUTextureFormat format, std::uint32_t bytes, bool stencil) {
            FormatInfo info = Plain(format, bytes);
            info.depth = true;
            info.stencil = stencil;
            return info;
        }

        FormatInfo Converted(WGPUTextureFormat format, std::uint32_t bytes, std::uint32_t sourceBytes, Conversion conversion) {
            FormatInfo info = Plain(format, bytes);
            info.sourceBytes = sourceBytes;
            info.conversion = conversion;
            return info;
        }

        std::uint16_t Half(float value) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &value, 4);
            const std::uint32_t sign = (bits >> 16) & 0x8000u;
            const std::int32_t exponent = static_cast<std::int32_t>((bits >> 23) & 0xff) - 127 + 15;
            const std::uint32_t mantissa = bits & 0x7fffffu;
            if (exponent <= 0) return static_cast<std::uint16_t>(sign);
            if (exponent >= 31) return static_cast<std::uint16_t>(sign | 0x7c00u);
            return static_cast<std::uint16_t>(sign | static_cast<std::uint32_t>(exponent) << 10 | (mantissa + 0x1000u) >> 13);
        }
    } // namespace

    FormatInfo TextureFormat(DXGI_FORMAT format, bool depthBinding, bool unorm16) {
        switch (format) {
            case DXGI_FORMAT_R32G32B32A32_TYPELESS:
            case DXGI_FORMAT_R32G32B32A32_FLOAT:
                return Plain(WGPUTextureFormat_RGBA32Float, 16);
            case DXGI_FORMAT_R32G32B32A32_UINT:
                return Plain(WGPUTextureFormat_RGBA32Uint, 16);
            case DXGI_FORMAT_R32G32B32A32_SINT:
                return Plain(WGPUTextureFormat_RGBA32Sint, 16);
            case DXGI_FORMAT_R32G32B32_TYPELESS:
            case DXGI_FORMAT_R32G32B32_FLOAT:
                return Converted(WGPUTextureFormat_RGBA32Float, 16, 12, Conversion::Rgb32ToRgba32);
            case DXGI_FORMAT_R16G16B16A16_TYPELESS:
            case DXGI_FORMAT_R16G16B16A16_FLOAT:
                return Plain(WGPUTextureFormat_RGBA16Float, 8);
            case DXGI_FORMAT_R16G16B16A16_UNORM:
                return unorm16 ? Plain(WGPUTextureFormat_RGBA16Unorm, 8) : Converted(WGPUTextureFormat_RGBA16Float, 8, 8, Conversion::Unorm16ToHalf);
            case DXGI_FORMAT_R16G16B16A16_UINT:
                return Plain(WGPUTextureFormat_RGBA16Uint, 8);
            case DXGI_FORMAT_R16G16B16A16_SINT:
                return Plain(WGPUTextureFormat_RGBA16Sint, 8);
            case DXGI_FORMAT_R32G32_TYPELESS:
            case DXGI_FORMAT_R32G32_FLOAT:
                return Plain(WGPUTextureFormat_RG32Float, 8);
            case DXGI_FORMAT_R32G32_UINT:
                return Plain(WGPUTextureFormat_RG32Uint, 8);
            case DXGI_FORMAT_R10G10B10A2_TYPELESS:
            case DXGI_FORMAT_R10G10B10A2_UNORM:
                return Plain(WGPUTextureFormat_RGB10A2Unorm, 4);
            case DXGI_FORMAT_R10G10B10A2_UINT:
                return Plain(WGPUTextureFormat_RGB10A2Uint, 4);
            case DXGI_FORMAT_R11G11B10_FLOAT:
                return Plain(WGPUTextureFormat_RG11B10Ufloat, 4);
            case DXGI_FORMAT_R8G8B8A8_TYPELESS:
            case DXGI_FORMAT_R8G8B8A8_UNORM:
                return Plain(WGPUTextureFormat_RGBA8Unorm, 4, WGPUTextureFormat_RGBA8UnormSrgb);
            case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
                return Plain(WGPUTextureFormat_RGBA8UnormSrgb, 4, WGPUTextureFormat_RGBA8Unorm);
            case DXGI_FORMAT_R8G8B8A8_UINT:
                return Plain(WGPUTextureFormat_RGBA8Uint, 4);
            case DXGI_FORMAT_R8G8B8A8_SNORM:
                return Plain(WGPUTextureFormat_RGBA8Snorm, 4);
            case DXGI_FORMAT_R8G8B8A8_SINT:
                return Plain(WGPUTextureFormat_RGBA8Sint, 4);
            case DXGI_FORMAT_R16G16_TYPELESS:
            case DXGI_FORMAT_R16G16_FLOAT:
                return Plain(WGPUTextureFormat_RG16Float, 4);
            case DXGI_FORMAT_R16G16_UNORM:
                return unorm16 ? Plain(WGPUTextureFormat_RG16Unorm, 4) : Converted(WGPUTextureFormat_RG16Float, 4, 4, Conversion::Unorm16ToHalf);
            case DXGI_FORMAT_R16G16_UINT:
                return Plain(WGPUTextureFormat_RG16Uint, 4);
            case DXGI_FORMAT_R32_TYPELESS:
                return depthBinding ? Depth(WGPUTextureFormat_Depth32Float, 4, false) : Plain(WGPUTextureFormat_R32Float, 4);
            case DXGI_FORMAT_D32_FLOAT:
                return Depth(WGPUTextureFormat_Depth32Float, 4, false);
            case DXGI_FORMAT_R32_FLOAT:
                return Plain(WGPUTextureFormat_R32Float, 4);
            case DXGI_FORMAT_R32_UINT:
                return Plain(WGPUTextureFormat_R32Uint, 4);
            case DXGI_FORMAT_R32_SINT:
                return Plain(WGPUTextureFormat_R32Sint, 4);
            case DXGI_FORMAT_R24G8_TYPELESS:
            case DXGI_FORMAT_D24_UNORM_S8_UINT:
                return Depth(WGPUTextureFormat_Depth24PlusStencil8, 4, true);
            case DXGI_FORMAT_R8G8_TYPELESS:
            case DXGI_FORMAT_R8G8_UNORM:
                return Plain(WGPUTextureFormat_RG8Unorm, 2);
            case DXGI_FORMAT_R8G8_UINT:
                return Plain(WGPUTextureFormat_RG8Uint, 2);
            case DXGI_FORMAT_R8G8_SNORM:
                return Plain(WGPUTextureFormat_RG8Snorm, 2);
            case DXGI_FORMAT_R16_TYPELESS:
                return depthBinding ? Depth(WGPUTextureFormat_Depth16Unorm, 2, false) : Plain(WGPUTextureFormat_R16Uint, 2);
            case DXGI_FORMAT_D16_UNORM:
                return Depth(WGPUTextureFormat_Depth16Unorm, 2, false);
            case DXGI_FORMAT_R16_FLOAT:
                return Plain(WGPUTextureFormat_R16Float, 2);
            case DXGI_FORMAT_R16_UNORM:
                return unorm16 ? Plain(WGPUTextureFormat_R16Unorm, 2) : Converted(WGPUTextureFormat_R16Float, 2, 2, Conversion::Unorm16ToHalf);
            case DXGI_FORMAT_R16_UINT:
                return Plain(WGPUTextureFormat_R16Uint, 2);
            case DXGI_FORMAT_R16_SINT:
                return Plain(WGPUTextureFormat_R16Sint, 2);
            case DXGI_FORMAT_R8_TYPELESS:
            case DXGI_FORMAT_R8_UNORM:
                return Plain(WGPUTextureFormat_R8Unorm, 1);
            case DXGI_FORMAT_R8_UINT:
                return Plain(WGPUTextureFormat_R8Uint, 1);
            case DXGI_FORMAT_R8_SNORM:
                return Plain(WGPUTextureFormat_R8Snorm, 1);
            case DXGI_FORMAT_BC1_TYPELESS:
            case DXGI_FORMAT_BC1_UNORM:
                return Block(WGPUTextureFormat_BC1RGBAUnorm, 8, WGPUTextureFormat_BC1RGBAUnormSrgb);
            case DXGI_FORMAT_BC1_UNORM_SRGB:
                return Block(WGPUTextureFormat_BC1RGBAUnormSrgb, 8, WGPUTextureFormat_BC1RGBAUnorm);
            case DXGI_FORMAT_BC2_TYPELESS:
            case DXGI_FORMAT_BC2_UNORM:
                return Block(WGPUTextureFormat_BC2RGBAUnorm, 16, WGPUTextureFormat_BC2RGBAUnormSrgb);
            case DXGI_FORMAT_BC2_UNORM_SRGB:
                return Block(WGPUTextureFormat_BC2RGBAUnormSrgb, 16, WGPUTextureFormat_BC2RGBAUnorm);
            case DXGI_FORMAT_BC3_TYPELESS:
            case DXGI_FORMAT_BC3_UNORM:
                return Block(WGPUTextureFormat_BC3RGBAUnorm, 16, WGPUTextureFormat_BC3RGBAUnormSrgb);
            case DXGI_FORMAT_BC3_UNORM_SRGB:
                return Block(WGPUTextureFormat_BC3RGBAUnormSrgb, 16, WGPUTextureFormat_BC3RGBAUnorm);
            case DXGI_FORMAT_BC4_TYPELESS:
            case DXGI_FORMAT_BC4_UNORM:
                return Block(WGPUTextureFormat_BC4RUnorm, 8);
            case DXGI_FORMAT_BC4_SNORM:
                return Block(WGPUTextureFormat_BC4RSnorm, 8);
            case DXGI_FORMAT_BC5_TYPELESS:
            case DXGI_FORMAT_BC5_UNORM:
                return Block(WGPUTextureFormat_BC5RGUnorm, 16);
            case DXGI_FORMAT_BC5_SNORM:
                return Block(WGPUTextureFormat_BC5RGSnorm, 16);
            case DXGI_FORMAT_BC6H_TYPELESS:
            case DXGI_FORMAT_BC6H_UF16:
                return Block(WGPUTextureFormat_BC6HRGBUfloat, 16);
            case DXGI_FORMAT_BC6H_SF16:
                return Block(WGPUTextureFormat_BC6HRGBFloat, 16);
            case DXGI_FORMAT_BC7_TYPELESS:
            case DXGI_FORMAT_BC7_UNORM:
                return Block(WGPUTextureFormat_BC7RGBAUnorm, 16, WGPUTextureFormat_BC7RGBAUnormSrgb);
            case DXGI_FORMAT_BC7_UNORM_SRGB:
                return Block(WGPUTextureFormat_BC7RGBAUnormSrgb, 16, WGPUTextureFormat_BC7RGBAUnorm);
            case DXGI_FORMAT_B8G8R8A8_TYPELESS:
            case DXGI_FORMAT_B8G8R8A8_UNORM:
            case DXGI_FORMAT_B8G8R8X8_UNORM:
                return Plain(WGPUTextureFormat_BGRA8Unorm, 4, WGPUTextureFormat_BGRA8UnormSrgb);
            case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
            case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
                return Plain(WGPUTextureFormat_BGRA8UnormSrgb, 4, WGPUTextureFormat_BGRA8Unorm);
            default:
                return {};
        }
    }

    ViewFormat ViewFormatOf(DXGI_FORMAT format, const FormatInfo& texture) {
        switch (format) {
            case DXGI_FORMAT_UNKNOWN:
                return {texture.format, WGPUTextureAspect_All};
            case DXGI_FORMAT_R24_UNORM_X8_TYPELESS:
            case DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS:
                return {WGPUTextureFormat_Depth24Plus, WGPUTextureAspect_DepthOnly};
            case DXGI_FORMAT_X24_TYPELESS_G8_UINT:
            case DXGI_FORMAT_X32_TYPELESS_G8X24_UINT:
                return {WGPUTextureFormat_Stencil8, WGPUTextureAspect_StencilOnly};
            case DXGI_FORMAT_D24_UNORM_S8_UINT:
            case DXGI_FORMAT_D16_UNORM:
            case DXGI_FORMAT_D32_FLOAT:
                return {texture.format, WGPUTextureAspect_All};
            default:
                break;
        }
        if (texture.depth) return texture.stencil ? ViewFormat{WGPUTextureFormat_Depth24Plus, WGPUTextureAspect_DepthOnly} : ViewFormat{texture.format, WGPUTextureAspect_All};
        // Typeless textures take the sRGB or plain view of their format; anything else reads as the texture is kept.
        const FormatInfo own = TextureFormat(format, false, true);
        if (own.format != WGPUTextureFormat_Undefined && own.format == texture.srgbPair) return {own.format, WGPUTextureAspect_All};
        return {texture.format, WGPUTextureAspect_All};
    }

    bool Renderable(WGPUTextureFormat format) {
        switch (format) {
            case WGPUTextureFormat_R8Snorm:
            case WGPUTextureFormat_RG8Snorm:
            case WGPUTextureFormat_RGBA8Snorm:
            case WGPUTextureFormat_RGB9E5Ufloat:
            case WGPUTextureFormat_RG11B10Ufloat:
            case WGPUTextureFormat_R16Unorm:
            case WGPUTextureFormat_RG16Unorm:
            case WGPUTextureFormat_RGBA16Unorm:
                return false;
            default:
                return format < WGPUTextureFormat_BC1RGBAUnorm;
        }
    }

    bool Filterable(WGPUTextureFormat format, bool float32Filterable) {
        switch (format) {
            case WGPUTextureFormat_R32Float:
            case WGPUTextureFormat_RG32Float:
            case WGPUTextureFormat_RGBA32Float:
                return float32Filterable;
            default:
                break;
        }
        bool isUnsigned = false;
        return !IntegerFormat(format, isUnsigned);
    }

    bool Blendable(WGPUTextureFormat format, bool float32Blendable) {
        switch (format) {
            case WGPUTextureFormat_R32Float:
            case WGPUTextureFormat_RG32Float:
            case WGPUTextureFormat_RGBA32Float:
                return float32Blendable;
            default:
                break;
        }
        bool isUnsigned = false;
        return !IntegerFormat(format, isUnsigned);
    }

    bool IntegerFormat(WGPUTextureFormat format, bool& isUnsigned) {
        switch (format) {
            case WGPUTextureFormat_R8Uint:
            case WGPUTextureFormat_R16Uint:
            case WGPUTextureFormat_RG8Uint:
            case WGPUTextureFormat_R32Uint:
            case WGPUTextureFormat_RG16Uint:
            case WGPUTextureFormat_RGBA8Uint:
            case WGPUTextureFormat_RGB10A2Uint:
            case WGPUTextureFormat_RG32Uint:
            case WGPUTextureFormat_RGBA16Uint:
            case WGPUTextureFormat_RGBA32Uint:
            case WGPUTextureFormat_Stencil8:
                isUnsigned = true;
                return true;
            case WGPUTextureFormat_R8Sint:
            case WGPUTextureFormat_R16Sint:
            case WGPUTextureFormat_RG8Sint:
            case WGPUTextureFormat_R32Sint:
            case WGPUTextureFormat_RG16Sint:
            case WGPUTextureFormat_RGBA8Sint:
            case WGPUTextureFormat_RG32Sint:
            case WGPUTextureFormat_RGBA16Sint:
            case WGPUTextureFormat_RGBA32Sint:
                isUnsigned = false;
                return true;
            default:
                return false;
        }
    }

    WGPUVertexFormat VertexFormatOf(DXGI_FORMAT format) {
        switch (format) {
            case DXGI_FORMAT_R32G32B32A32_FLOAT:
                return WGPUVertexFormat_Float32x4;
            case DXGI_FORMAT_R32G32B32_FLOAT:
                return WGPUVertexFormat_Float32x3;
            case DXGI_FORMAT_R32G32_FLOAT:
                return WGPUVertexFormat_Float32x2;
            case DXGI_FORMAT_R32_FLOAT:
                return WGPUVertexFormat_Float32;
            case DXGI_FORMAT_R32G32B32A32_UINT:
                return WGPUVertexFormat_Uint32x4;
            case DXGI_FORMAT_R32G32B32_UINT:
                return WGPUVertexFormat_Uint32x3;
            case DXGI_FORMAT_R32G32_UINT:
                return WGPUVertexFormat_Uint32x2;
            case DXGI_FORMAT_R32_UINT:
                return WGPUVertexFormat_Uint32;
            case DXGI_FORMAT_R32G32B32A32_SINT:
                return WGPUVertexFormat_Sint32x4;
            case DXGI_FORMAT_R32_SINT:
                return WGPUVertexFormat_Sint32;
            case DXGI_FORMAT_R16G16B16A16_FLOAT:
                return WGPUVertexFormat_Float16x4;
            case DXGI_FORMAT_R16G16_FLOAT:
                return WGPUVertexFormat_Float16x2;
            case DXGI_FORMAT_R16G16B16A16_UNORM:
                return WGPUVertexFormat_Unorm16x4;
            case DXGI_FORMAT_R16G16_UNORM:
                return WGPUVertexFormat_Unorm16x2;
            case DXGI_FORMAT_R16G16B16A16_SNORM:
                return WGPUVertexFormat_Snorm16x4;
            case DXGI_FORMAT_R16G16_SNORM:
                return WGPUVertexFormat_Snorm16x2;
            case DXGI_FORMAT_R16G16B16A16_UINT:
                return WGPUVertexFormat_Uint16x4;
            case DXGI_FORMAT_R16G16_UINT:
                return WGPUVertexFormat_Uint16x2;
            case DXGI_FORMAT_R8G8B8A8_UNORM:
                return WGPUVertexFormat_Unorm8x4;
            case DXGI_FORMAT_B8G8R8A8_UNORM:
                return WGPUVertexFormat_Unorm8x4BGRA;
            case DXGI_FORMAT_R8G8B8A8_SNORM:
                return WGPUVertexFormat_Snorm8x4;
            case DXGI_FORMAT_R8G8B8A8_UINT:
                return WGPUVertexFormat_Uint8x4;
            case DXGI_FORMAT_R8G8B8A8_SINT:
                return WGPUVertexFormat_Sint8x4;
            case DXGI_FORMAT_R8G8_UNORM:
                return WGPUVertexFormat_Unorm8x2;
            case DXGI_FORMAT_R8G8_SNORM:
                return WGPUVertexFormat_Snorm8x2;
            case DXGI_FORMAT_R10G10B10A2_UNORM:
                return WGPUVertexFormat_Unorm10_10_10_2;
            default:
                return WGPUVertexFormat_Force32;
        }
    }

    char VertexClassOf(DXGI_FORMAT format) {
        switch (VertexFormatOf(format)) {
            case WGPUVertexFormat_Uint32x4:
            case WGPUVertexFormat_Uint32x3:
            case WGPUVertexFormat_Uint32x2:
            case WGPUVertexFormat_Uint32:
            case WGPUVertexFormat_Uint16x4:
            case WGPUVertexFormat_Uint16x2:
            case WGPUVertexFormat_Uint8x4:
                return 'u';
            case WGPUVertexFormat_Sint32x4:
            case WGPUVertexFormat_Sint32:
            case WGPUVertexFormat_Sint8x4:
                return 'i';
            default:
                return 'f';
        }
    }

    std::uint32_t VertexFormatBytes(DXGI_FORMAT format) {
        switch (format) {
            case DXGI_FORMAT_R32G32B32A32_FLOAT:
            case DXGI_FORMAT_R32G32B32A32_UINT:
            case DXGI_FORMAT_R32G32B32A32_SINT:
                return 16;
            case DXGI_FORMAT_R32G32B32_FLOAT:
            case DXGI_FORMAT_R32G32B32_UINT:
                return 12;
            case DXGI_FORMAT_R32G32_FLOAT:
            case DXGI_FORMAT_R32G32_UINT:
            case DXGI_FORMAT_R16G16B16A16_FLOAT:
            case DXGI_FORMAT_R16G16B16A16_UNORM:
            case DXGI_FORMAT_R16G16B16A16_SNORM:
            case DXGI_FORMAT_R16G16B16A16_UINT:
                return 8;
            case DXGI_FORMAT_R8G8_UNORM:
            case DXGI_FORMAT_R8G8_SNORM:
                return 2;
            default:
                return 4;
        }
    }

    std::uint32_t ChannelsOf(DXGI_FORMAT format) {
        switch (format) {
            case DXGI_FORMAT_R16_UNORM:
                return 1;
            case DXGI_FORMAT_R16G16_UNORM:
                return 2;
            default:
                return 4;
        }
    }

    std::uint32_t Convert(Conversion conversion, const std::uint8_t* source, std::uint32_t sourcePitch, std::uint32_t width, std::uint32_t rows, std::vector<std::uint8_t>& out, std::uint32_t channels) {
        if (conversion == Conversion::Unorm16ToHalf) {
            const std::uint32_t pitch = width * channels * 2;
            out.resize(static_cast<std::size_t>(pitch) * rows);
            for (std::uint32_t y = 0; y < rows; ++y) {
                const std::uint8_t* from = source + static_cast<std::size_t>(y) * sourcePitch;
                std::uint8_t* to = out.data() + static_cast<std::size_t>(y) * pitch;
                for (std::uint32_t k = 0; k < width * channels; ++k) {
                    std::uint16_t value = 0;
                    std::memcpy(&value, from + k * 2, 2);
                    const std::uint16_t half = Half(static_cast<float>(value) / 65535.0f);
                    std::memcpy(to + k * 2, &half, 2);
                }
            }
            return pitch;
        }
        const std::uint32_t pitch = width * 16;
        out.resize(static_cast<std::size_t>(pitch) * rows);
        for (std::uint32_t y = 0; y < rows; ++y) {
            const std::uint8_t* from = source + static_cast<std::size_t>(y) * sourcePitch;
            std::uint8_t* to = out.data() + static_cast<std::size_t>(y) * pitch;
            for (std::uint32_t x = 0; x < width; ++x) {
                std::memcpy(to + x * 16, from + x * 12, 12);
                const float one = 1;
                std::memcpy(to + x * 16 + 12, &one, 4);
            }
        }
        return pitch;
    }
} // namespace D3D11Web
