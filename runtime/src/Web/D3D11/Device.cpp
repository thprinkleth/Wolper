#include "src/Web/D3D11/D3D11Web.h"

#include <emscripten/threading.h>

#include <algorithm>
#include <cstring>

#include "src/Web/D3D11/Context.h"
#include "src/Web/D3D11/Objects.h"
#include "src/Web/WebHost.h"

namespace D3D11Web {
    namespace {
        std::atomic<std::uint64_t> nextId{1};

        std::uint32_t FullMips(std::uint32_t width, std::uint32_t height) {
            std::uint32_t levels = 1;
            while ((width | height) >> levels)
                ++levels;
            return levels;
        }

        std::uint32_t MipSize(std::uint32_t size, std::uint32_t mip) {
            return std::max(1u, size >> mip);
        }

        WGPUAddressMode AddressOf(D3D11_TEXTURE_ADDRESS_MODE mode) {
            switch (mode) {
                case D3D11_TEXTURE_ADDRESS_WRAP:
                    return WGPUAddressMode_Repeat;
                case D3D11_TEXTURE_ADDRESS_MIRROR:
                case D3D11_TEXTURE_ADDRESS_MIRROR_ONCE:
                    return WGPUAddressMode_MirrorRepeat;
                default:
                    return WGPUAddressMode_ClampToEdge;
            }
        }

        WGPUCompareFunction CompareOf(D3D11_COMPARISON_FUNC function) {
            switch (function) {
                case D3D11_COMPARISON_NEVER:
                    return WGPUCompareFunction_Never;
                case D3D11_COMPARISON_LESS:
                    return WGPUCompareFunction_Less;
                case D3D11_COMPARISON_EQUAL:
                    return WGPUCompareFunction_Equal;
                case D3D11_COMPARISON_LESS_EQUAL:
                    return WGPUCompareFunction_LessEqual;
                case D3D11_COMPARISON_GREATER:
                    return WGPUCompareFunction_Greater;
                case D3D11_COMPARISON_NOT_EQUAL:
                    return WGPUCompareFunction_NotEqual;
                case D3D11_COMPARISON_GREATER_EQUAL:
                    return WGPUCompareFunction_GreaterEqual;
                default:
                    return WGPUCompareFunction_Always;
            }
        }

        Dxbc::Binding BufferBindingOf(DXGI_FORMAT format) {
            switch (format) {
                case DXGI_FORMAT_R32G32B32A32_UINT:
                    return Dxbc::Binding::BufferUint4;
                case DXGI_FORMAT_R32_FLOAT:
                    return Dxbc::Binding::BufferFloat;
                case DXGI_FORMAT_R32_UINT:
                    return Dxbc::Binding::BufferUint;
                default:
                    return Dxbc::Binding::BufferFloat4;
            }
        }

        Texture* TextureOf(ID3D11Resource* resource) {
            if (!resource) return nullptr;
            D3D11_RESOURCE_DIMENSION dimension{};
            resource->GetType(&dimension);
            return dimension == D3D11_RESOURCE_DIMENSION_TEXTURE2D ? static_cast<Texture*>(static_cast<ID3D11Texture2D*>(resource)) : nullptr;
        }

        Buffer* BufferOf(ID3D11Resource* resource) {
            if (!resource) return nullptr;
            D3D11_RESOURCE_DIMENSION dimension{};
            resource->GetType(&dimension);
            return dimension == D3D11_RESOURCE_DIMENSION_BUFFER ? static_cast<Buffer*>(static_cast<ID3D11Buffer*>(resource)) : nullptr;
        }

        template<class Made, class Interface>
        HRESULT Hand(Made* made, Interface** out) {
            if (!out) {
                made->Release();
                return S_FALSE;
            }
            *out = made;
            return S_OK;
        }

        Device* theDevice = nullptr;
    } // namespace

    bool OnMainThread() {
        return emscripten_is_main_browser_thread();
    }

    std::uint64_t NextObjectId() {
        return nextId++;
    }

    // ----- buffers -----

    Buffer::Buffer(Device* device, const D3D11_BUFFER_DESC& description, const void* data) : Child(device), description_(description) {
        shadow.resize((description.ByteWidth + 3u) & ~3u);
        if (data) std::memcpy(shadow.data(), data, description.ByteWidth);
        if ((description.BindFlags & D3D11_BIND_INDEX_BUFFER) && !Ringed()) NoteIndices();
        if (!Ringed() && OnMainThread()) Own();
    }

    void Buffer::NoteIndices() {
        for (std::size_t wide = 0; wide < 2; ++wide) {
            const std::size_t bytes = wide ? 4 : 2;
            const std::size_t count = std::min<std::size_t>(description_.ByteWidth, shadow.size()) / bytes;
            std::vector<std::uint32_t>& highs = indexHighs[wide];
            highs.assign((count + IndexRun - 1) / IndexRun, 0);
            std::uint32_t high = 0;
            for (std::size_t k = 0; k < count; ++k) {
                std::uint32_t index = 0;
                std::memcpy(&index, shadow.data() + k * bytes, bytes);
                high = std::max(high, index);
                highs[k / IndexRun] = high;
            }
        }
    }

    Buffer::~Buffer() {
        Device* device = device_;
        if (WGPUBuffer buffer = own) device_->ReleaseOnMain([device, buffer] { device->context->DestroyLater(buffer); });
    }

    WGPUBuffer Buffer::Own() {
        if (own) return own;
        WGPUBufferUsage usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc;
        if (description_.BindFlags & D3D11_BIND_VERTEX_BUFFER) usage |= WGPUBufferUsage_Vertex;
        if (description_.BindFlags & D3D11_BIND_INDEX_BUFFER) usage |= WGPUBufferUsage_Index;
        if (description_.BindFlags & D3D11_BIND_SHADER_RESOURCE) usage |= WGPUBufferUsage_Storage;
        if (description_.BindFlags & D3D11_BIND_CONSTANT_BUFFER) usage |= WGPUBufferUsage_Uniform;
        WGPUBufferDescriptor descriptor = WGPU_BUFFER_DESCRIPTOR_INIT;
        descriptor.size = std::max<std::uint64_t>(shadow.size(), 4);
        descriptor.usage = usage;
        descriptor.mappedAtCreation = true;
        own = wgpuDeviceCreateBuffer(device_->gpu, &descriptor);
        if (void* mapped = wgpuBufferGetMappedRange(own, 0, descriptor.size)) std::memcpy(mapped, shadow.data(), shadow.size());
        wgpuBufferUnmap(own);
        if (description_.Usage == D3D11_USAGE_IMMUTABLE) std::vector<std::uint8_t>().swap(shadow);
        return own;
    }

    // ----- textures -----

    Texture::Texture(Device* device, const D3D11_TEXTURE2D_DESC& description, const FormatInfo& info, const D3D11_SUBRESOURCE_DATA* data) : Child(device), description_(description), format(info) {
        if (!description_.MipLevels) description_.MipLevels = FullMips(description.Width, description.Height);
        if (!data) return;
        const std::uint32_t count = Subresources();
        initial_.resize(count);
        for (std::uint32_t k = 0; k < count; ++k) {
            const std::uint32_t mip = k % description_.MipLevels;
            const std::uint32_t width = MipSize(description_.Width, mip), height = MipSize(description_.Height, mip);
            const std::uint32_t rows = format.compressed ? (height + 3) / 4 : height;
            const std::uint32_t across = format.compressed ? (width + 3) / 4 : width;
            const auto* source = static_cast<const std::uint8_t*>(data[k].pSysMem);
            if (!source) continue;
            Initial& kept = initial_[k];
            if (format.conversion != Conversion::None) {
                kept.pitch = Convert(format.conversion, source, data[k].SysMemPitch, width, rows, kept.bytes, ChannelsOf(description_.Format));
                continue;
            }
            const std::uint32_t rowBytes = across * format.sourceBytes;
            const std::uint32_t pitch = data[k].SysMemPitch ? data[k].SysMemPitch : rowBytes;
            kept.pitch = rowBytes;
            kept.bytes.resize(static_cast<std::size_t>(rowBytes) * rows);
            for (std::uint32_t y = 0; y < rows; ++y)
                std::memcpy(kept.bytes.data() + static_cast<std::size_t>(y) * rowBytes, source + static_cast<std::size_t>(y) * pitch, rowBytes);
        }
        if (OnMainThread()) Get();
    }

    Texture::~Texture() {
        WGPUTexture texture = texture_;
        std::vector<WGPUTextureView> views;
        for (const auto& [key, view] : views_)
            views.push_back(view);
        if (!texture && views.empty()) return;
        Device* device = device_;
        device_->ReleaseOnMain([device, texture, views] {
            for (WGPUTextureView view : views)
                wgpuTextureViewRelease(view);
            if (texture) device->context->DestroyLater(texture);
        });
    }

    WGPUTexture Texture::Get() {
        if (texture_) return texture_;
        WGPUTextureDescriptor descriptor = WGPU_TEXTURE_DESCRIPTOR_INIT;
        descriptor.dimension = WGPUTextureDimension_2D;
        descriptor.size = {description_.Width, description_.Height, description_.ArraySize};
        descriptor.format = format.format;
        descriptor.mipLevelCount = description_.MipLevels;
        descriptor.sampleCount = std::max(1u, description_.SampleDesc.Count);
        descriptor.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopySrc | WGPUTextureUsage_CopyDst;
        // Resolve targets and copies of the picture need attachments that Direct3D's descriptions don't ask for.
        if (format.depth || Renderable(format.format)) descriptor.usage |= WGPUTextureUsage_RenderAttachment;
        if (format.srgbPair != WGPUTextureFormat_Undefined) {
            descriptor.viewFormatCount = 1;
            descriptor.viewFormats = &format.srgbPair;
        }
        texture_ = wgpuDeviceCreateTexture(device_->gpu, &descriptor);
        for (std::uint32_t k = 0; k < initial_.size(); ++k) {
            if (initial_[k].bytes.empty()) continue;
            const std::uint32_t mip = k % description_.MipLevels, slice = k / description_.MipLevels;
            const std::uint32_t width = MipSize(description_.Width, mip), height = MipSize(description_.Height, mip);
            WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
            destination.texture = texture_;
            destination.mipLevel = mip;
            destination.origin = {0, 0, slice};
            WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
            layout.bytesPerRow = initial_[k].pitch;
            layout.rowsPerImage = format.compressed ? (height + 3) / 4 : height;
            const WGPUExtent3D size = format.compressed ? WGPUExtent3D{(width + 3) & ~3u, (height + 3) & ~3u, 1} : WGPUExtent3D{width, height, 1};
            wgpuQueueWriteTexture(device_->queue, &destination, initial_[k].bytes.data(), initial_[k].bytes.size(), &layout, &size);
        }
        std::vector<Initial>().swap(initial_);
        return texture_;
    }

    WGPUTextureView Texture::SubresourceView(WGPUTextureFormat viewFormat, WGPUTextureAspect aspect, std::uint32_t mip, std::uint32_t slice) {
        const std::uint64_t key = static_cast<std::uint64_t>(viewFormat) << 40 | static_cast<std::uint64_t>(aspect) << 32 | static_cast<std::uint64_t>(mip) << 16 | slice;
        if (const auto found = views_.find(key); found != views_.end()) return found->second;
        WGPUTextureViewDescriptor descriptor = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        descriptor.format = viewFormat;
        descriptor.dimension = WGPUTextureViewDimension_2D;
        descriptor.baseMipLevel = mip;
        descriptor.mipLevelCount = 1;
        descriptor.baseArrayLayer = slice;
        descriptor.arrayLayerCount = 1;
        descriptor.aspect = aspect;
        WGPUTextureView view = wgpuTextureCreateView(Get(), &descriptor);
        views_.emplace(key, view);
        return view;
    }

    void Texture::Write(std::uint32_t subresource, const D3D11_BOX* box, const void* data, std::uint32_t rowPitch) {
        const std::uint32_t mip = subresource % description_.MipLevels, slice = subresource / description_.MipLevels;
        const std::uint32_t mipWidth = MipSize(description_.Width, mip), mipHeight = MipSize(description_.Height, mip);
        const std::uint32_t left = box ? box->left : 0, top = box ? box->top : 0;
        const std::uint32_t width = box ? box->right - box->left : mipWidth, height = box ? box->bottom - box->top : mipHeight;
        if (!width || !height) return;
        const std::uint32_t rows = format.compressed ? (height + 3) / 4 : height;
        const std::uint32_t across = format.compressed ? (width + 3) / 4 : width;
        const auto* source = static_cast<const std::uint8_t*>(data);
        std::vector<std::uint8_t> converted;
        std::uint32_t pitch = rowPitch ? rowPitch : across * format.sourceBytes;
        if (format.conversion != Conversion::None) {
            pitch = Convert(format.conversion, source, pitch, width, rows, converted, ChannelsOf(description_.Format));
            source = converted.data();
        }
        WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        destination.texture = Get();
        destination.mipLevel = mip;
        destination.origin = {left, top, slice};
        WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
        layout.bytesPerRow = pitch;
        layout.rowsPerImage = rows;
        const bool wholeBlocks = format.compressed && left + width == mipWidth && top + height == mipHeight;
        const WGPUExtent3D size = wholeBlocks ? WGPUExtent3D{(width + 3) & ~3u, (height + 3) & ~3u, 1} : WGPUExtent3D{width, height, 1};
        const std::size_t bytes = static_cast<std::size_t>(pitch) * (rows - 1) + static_cast<std::size_t>(across) * format.blockBytes;
        wgpuQueueWriteTexture(device_->queue, &destination, source, bytes, &layout, &size);
    }

    // ----- views -----

    ShaderResourceView::ShaderResourceView(Device* device, ID3D11Resource* resource, const D3D11_SHADER_RESOURCE_VIEW_DESC& description) : Child(device), description_(description) {
        if (Buffer* owner = BufferOf(resource)) {
            buffer = owner;
            binding = BufferBindingOf(description.Format);
            return;
        }
        texture = TextureOf(resource);
        const D3D11_TEXTURE2D_DESC& made = texture->description_;
        multisampled = made.SampleDesc.Count > 1;
        format_ = ViewFormatOf(description.Format, texture->format);
        switch (description.ViewDimension) {
            case D3D11_SRV_DIMENSION_TEXTURE2D:
                firstMip_ = description.Texture2D.MostDetailedMip;
                mips_ = description.Texture2D.MipLevels;
                break;
            case D3D11_SRV_DIMENSION_TEXTURE2DARRAY:
                dimension = WGPUTextureViewDimension_2DArray;
                firstMip_ = description.Texture2DArray.MostDetailedMip;
                mips_ = description.Texture2DArray.MipLevels;
                firstSlice_ = description.Texture2DArray.FirstArraySlice;
                slices_ = description.Texture2DArray.ArraySize;
                break;
            case D3D11_SRV_DIMENSION_TEXTURECUBE:
                dimension = WGPUTextureViewDimension_Cube;
                firstMip_ = description.TextureCube.MostDetailedMip;
                mips_ = description.TextureCube.MipLevels;
                slices_ = 6;
                break;
            case D3D11_SRV_DIMENSION_TEXTURE2DMS:
                mips_ = 1;
                break;
            default:
                break;
        }
        if (mips_ == 0xffffffffu || mips_ == 0 || firstMip_ + mips_ > made.MipLevels) mips_ = made.MipLevels - std::min(firstMip_, made.MipLevels - 1);
        if (firstSlice_ + slices_ > made.ArraySize) slices_ = made.ArraySize - std::min(firstSlice_, made.ArraySize - 1);

        bool isUnsigned = false;
        if (format_.aspect == WGPUTextureAspect_StencilOnly)
            binding = Dxbc::Binding::Stencil;
        else if (texture->format.depth)
            binding = Dxbc::Binding::Depth;
        else if (IntegerFormat(format_.format, isUnsigned))
            binding = isUnsigned ? Dxbc::Binding::Uint : Dxbc::Binding::Sint;
        else if (multisampled || !Filterable(format_.format, device->features.float32Filterable))
            binding = Dxbc::Binding::UnfilterableFloat;
        else
            binding = Dxbc::Binding::Float;
    }

    ShaderResourceView::~ShaderResourceView() {
        if (!view_) return;
        WGPUTextureView view = view_;
        if (!shownByImGui) {
            device_->ReleaseOnMain([view] { wgpuTextureViewRelease(view); });
            return;
        }
        // ImGui may still draw it in the frame being built.
        device_->ReleaseOnMain([view] { wgpuTextureViewRelease(view); }, true);
    }

    WGPUTextureView ShaderResourceView::View() {
        if (view_ || !texture) return view_;
        WGPUTextureViewDescriptor descriptor = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        descriptor.format = format_.format;
        descriptor.dimension = dimension;
        descriptor.baseMipLevel = firstMip_;
        descriptor.mipLevelCount = mips_;
        descriptor.baseArrayLayer = firstSlice_;
        descriptor.arrayLayerCount = slices_;
        descriptor.aspect = format_.aspect;
        view_ = wgpuTextureCreateView(texture->Get(), &descriptor);
        return view_;
    }

    bool ShaderResourceView::Covers(const ViewTarget& target) const {
        return texture.Get() == target.texture && target.mip >= firstMip_ && target.mip < firstMip_ + mips_ && target.slice >= firstSlice_ && target.slice < firstSlice_ + slices_;
    }

    void ShaderResourceView::GetResource(ID3D11Resource** resource) {
        ID3D11Resource* held = texture ? static_cast<ID3D11Resource*>(texture.Get()) : static_cast<ID3D11Resource*>(buffer.Get());
        held->AddRef();
        *resource = held;
    }

    RenderTargetView::RenderTargetView(Device* device, Texture* texture, const D3D11_RENDER_TARGET_VIEW_DESC& description) : Child(device), description_(description), owner(texture) {
        target.texture = texture;
        if (description.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D) target.mip = description.Texture2D.MipSlice;
        if (description.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2DARRAY) {
            target.mip = description.Texture2DArray.MipSlice;
            target.slice = description.Texture2DArray.FirstArraySlice;
        }
        format = ViewFormatOf(description.Format, texture->format).format;
    }

    void RenderTargetView::GetResource(ID3D11Resource** resource) {
        owner->AddRef();
        *resource = owner.Get();
    }

    DepthStencilView::DepthStencilView(Device* device, Texture* texture, const D3D11_DEPTH_STENCIL_VIEW_DESC& description) : Child(device), description_(description), owner(texture) {
        target.texture = texture;
        if (description.ViewDimension == D3D11_DSV_DIMENSION_TEXTURE2D) target.mip = description.Texture2D.MipSlice;
        if (description.ViewDimension == D3D11_DSV_DIMENSION_TEXTURE2DARRAY) {
            target.mip = description.Texture2DArray.MipSlice;
            target.slice = description.Texture2DArray.FirstArraySlice;
        }
        format = texture->format.format;
        hasStencil = texture->format.stencil;
        readOnlyDepth = (description.Flags & D3D11_DSV_READ_ONLY_DEPTH) != 0;
        readOnlyStencil = (description.Flags & D3D11_DSV_READ_ONLY_STENCIL) != 0;
    }

    void DepthStencilView::GetResource(ID3D11Resource** resource) {
        owner->AddRef();
        *resource = owner.Get();
    }

    // ----- states -----

    SamplerState::~SamplerState() {
        WGPUSampler sampler = sampler_, nearest = nearest_;
        if (sampler || nearest)
            device_->ReleaseOnMain([sampler, nearest] {
                if (sampler) wgpuSamplerRelease(sampler);
                if (nearest) wgpuSamplerRelease(nearest);
            });
    }

    WGPUSampler SamplerState::Get(bool nearest) {
        WGPUSampler& made = nearest ? nearest_ : sampler_;
        if (made) return made;
        const D3D11_SAMPLER_DESC& d = description_;
        const bool anisotropic = (d.Filter & 0x40) != 0 && !nearest;
        WGPUSamplerDescriptor descriptor = WGPU_SAMPLER_DESCRIPTOR_INIT;
        descriptor.addressModeU = AddressOf(d.AddressU);
        descriptor.addressModeV = AddressOf(d.AddressV);
        descriptor.addressModeW = AddressOf(d.AddressW);
        const bool linearMip = !nearest && (anisotropic || (d.Filter & 0x1));
        const bool linearMag = !nearest && (anisotropic || (d.Filter & 0x4));
        const bool linearMin = !nearest && (anisotropic || (d.Filter & 0x10));
        descriptor.magFilter = linearMag ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
        descriptor.minFilter = linearMin ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
        descriptor.mipmapFilter = linearMip ? WGPUMipmapFilterMode_Linear : WGPUMipmapFilterMode_Nearest;
        descriptor.lodMinClamp = std::max(0.0f, d.MinLOD);
        descriptor.lodMaxClamp = std::max(descriptor.lodMinClamp, std::min(d.MaxLOD, 1000.0f));
        descriptor.maxAnisotropy = anisotropic ? static_cast<std::uint16_t>(std::clamp(d.MaxAnisotropy, 1u, 16u)) : 1;
        if (Comparison()) descriptor.compare = CompareOf(d.ComparisonFunc);
        made = wgpuDeviceCreateSampler(device_->gpu, &descriptor);
        return made;
    }

    UINT Query::GetDataSize() {
        switch (description_.Query) {
            case D3D11_QUERY_OCCLUSION:
            case D3D11_QUERY_TIMESTAMP:
                return 8;
            case D3D11_QUERY_TIMESTAMP_DISJOINT:
                return sizeof(D3D11_QUERY_DATA_TIMESTAMP_DISJOINT);
            case D3D11_QUERY_PIPELINE_STATISTICS:
                return sizeof(D3D11_QUERY_DATA_PIPELINE_STATISTICS);
            default:
                return sizeof(BOOL);
        }
    }

    ContextState::ContextState(Device* device) : Child(device), state(std::make_unique<BoundState>()) {}
    ContextState::~ContextState() = default;

    // ----- the device -----

    Device::Device(WGPUDevice device) : gpu(device), queue(wgpuDeviceGetQueue(device)) {
        features.compressed = wgpuDeviceHasFeature(device, WGPUFeatureName_TextureCompressionBC);
        features.float32Filterable = wgpuDeviceHasFeature(device, WGPUFeatureName_Float32Filterable);
        features.float32Blendable = wgpuDeviceHasFeature(device, WGPUFeatureName_Float32Blendable);
        features.depthClipControl = wgpuDeviceHasFeature(device, WGPUFeatureName_DepthClipControl);
        features.unorm16 = wgpuDeviceHasFeature(device, WGPUFeatureName_TextureFormatsTier1) || wgpuDeviceHasFeature(device, WGPUFeatureName_Unorm16TextureFormats);
        features.limits = WGPU_LIMITS_INIT;
        wgpuDeviceGetLimits(device, &features.limits);
        context = std::make_unique<Context>(this);
    }

    void Device::ReleaseOnMain(std::function<void()> release, bool nextFrame) {
        if (!nextFrame && OnMainThread()) {
            release();
            return;
        }
        std::scoped_lock hold(releaseLock_);
        releases_.push_back(std::move(release));
    }

    void Device::BeginFrame() {
        std::vector<std::function<void()>> due;
        {
            std::scoped_lock hold(releaseLock_);
            due.swap(releases_);
        }
        for (auto& release : due)
            release();
    }

    HRESULT Device::CreateBuffer(const D3D11_BUFFER_DESC* description, const D3D11_SUBRESOURCE_DATA* data, ID3D11Buffer** buffer) {
        if (!description || !description->ByteWidth) return E_INVALIDARG;
        if (description->Usage == D3D11_USAGE_IMMUTABLE && !data) return E_INVALIDARG;
        return Hand(new Buffer(this, *description, data ? data->pSysMem : nullptr), buffer);
    }

    HRESULT Device::CreateTexture2D(const D3D11_TEXTURE2D_DESC* description, const D3D11_SUBRESOURCE_DATA* data, ID3D11Texture2D** texture) {
        if (!description || !description->Width || !description->Height) return E_INVALIDARG;
        const FormatInfo info = TextureFormat(description->Format, (description->BindFlags & D3D11_BIND_DEPTH_STENCIL) != 0, features.unorm16);
        if (info.format == WGPUTextureFormat_Undefined) {
            Log("a texture format WebGPU can't hold: " + std::to_string(description->Format));
            return E_INVALIDARG;
        }
        if (info.compressed && !features.compressed) return E_INVALIDARG;
        const std::uint32_t samples = std::max(1u, description->SampleDesc.Count);
        if (samples != 1 && samples != 4) return E_INVALIDARG;
        if (description->Usage == D3D11_USAGE_IMMUTABLE && !data) return E_INVALIDARG;
        return Hand(new Texture(this, *description, info, data), texture);
    }

    HRESULT Device::CreateShaderResourceView(ID3D11Resource* resource, const D3D11_SHADER_RESOURCE_VIEW_DESC* description, ID3D11ShaderResourceView** view) {
        if (!resource) return E_INVALIDARG;
        D3D11_SHADER_RESOURCE_VIEW_DESC full{};
        if (description) {
            full = *description;
        } else if (Texture* texture = TextureOf(resource)) {
            const D3D11_TEXTURE2D_DESC& made = texture->description_;
            full.Format = made.Format;
            if (made.SampleDesc.Count > 1) {
                full.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
            } else if (made.MiscFlags & D3D11_RESOURCE_MISC_TEXTURECUBE) {
                full.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBE;
                full.TextureCube.MipLevels = made.MipLevels;
            } else if (made.ArraySize > 1) {
                full.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
                full.Texture2DArray.MipLevels = made.MipLevels;
                full.Texture2DArray.ArraySize = made.ArraySize;
            } else {
                full.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                full.Texture2D.MipLevels = made.MipLevels;
            }
        } else {
            return E_INVALIDARG;
        }
        return Hand(new ShaderResourceView(this, resource, full), view);
    }

    HRESULT Device::CreateRenderTargetView(ID3D11Resource* resource, const D3D11_RENDER_TARGET_VIEW_DESC* description, ID3D11RenderTargetView** view) {
        Texture* texture = TextureOf(resource);
        if (!texture || !Renderable(texture->format.format)) return E_INVALIDARG;
        D3D11_RENDER_TARGET_VIEW_DESC full{};
        if (description) {
            full = *description;
        } else {
            full.Format = texture->description_.Format;
            full.ViewDimension = texture->description_.SampleDesc.Count > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
        }
        return Hand(new RenderTargetView(this, texture, full), view);
    }

    HRESULT Device::CreateDepthStencilView(ID3D11Resource* resource, const D3D11_DEPTH_STENCIL_VIEW_DESC* description, ID3D11DepthStencilView** view) {
        Texture* texture = TextureOf(resource);
        if (!texture || !texture->format.depth) return E_INVALIDARG;
        D3D11_DEPTH_STENCIL_VIEW_DESC full{};
        if (description) {
            full = *description;
        } else {
            full.Format = texture->description_.Format;
            full.ViewDimension = texture->description_.SampleDesc.Count > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;
        }
        return Hand(new DepthStencilView(this, texture, full), view);
    }

    HRESULT Device::CreateInputLayout(const D3D11_INPUT_ELEMENT_DESC* elements, UINT count, const void*, SIZE_T, ID3D11InputLayout** layout) {
        std::vector<LayoutElement> made;
        std::array<std::uint32_t, 32> ends{};
        for (UINT k = 0; k < count; ++k) {
            const D3D11_INPUT_ELEMENT_DESC& e = elements[k];
            if (e.InputSlot >= ends.size() || VertexFormatOf(e.Format) == WGPUVertexFormat_Force32) return E_INVALIDARG;
            LayoutElement element;
            element.semantic = e.SemanticName;
            element.index = e.SemanticIndex;
            element.format = e.Format;
            element.slot = e.InputSlot;
            element.offset = e.AlignedByteOffset == D3D11_APPEND_ALIGNED_ELEMENT ? ends[e.InputSlot] : e.AlignedByteOffset;
            element.perInstance = e.InputSlotClass == D3D11_INPUT_PER_INSTANCE_DATA;
            ends[e.InputSlot] = element.offset + VertexFormatBytes(e.Format);
            made.push_back(std::move(element));
        }
        return Hand(new InputLayout(this, std::move(made)), layout);
    }

    namespace {
        std::shared_ptr<const Dxbc::Shader> ParseShader(const void* code, SIZE_T size, Dxbc::Kind kind) {
            std::string error;
            auto shader = Dxbc::Shader::Parse({static_cast<const std::uint8_t*>(code), size}, error);
            if (!shader || shader->kind != kind) {
                Log("a shader can't be read: " + (error.empty() ? std::string("of another stage") : error));
                return nullptr;
            }
            return std::make_shared<const Dxbc::Shader>(std::move(*shader));
        }
    } // namespace

    HRESULT Device::CreateVertexShader(const void* code, SIZE_T size, ID3D11ClassLinkage*, ID3D11VertexShader** shader) {
        auto parsed = ParseShader(code, size, Dxbc::Kind::Vertex);
        if (!parsed) return E_INVALIDARG;
        return Hand(new VertexShader(this, std::move(parsed)), shader);
    }

    HRESULT Device::CreatePixelShader(const void* code, SIZE_T size, ID3D11ClassLinkage*, ID3D11PixelShader** shader) {
        auto parsed = ParseShader(code, size, Dxbc::Kind::Pixel);
        if (!parsed) return E_INVALIDARG;
        return Hand(new PixelShader(this, std::move(parsed)), shader);
    }

    HRESULT Device::CreateBlendState(const D3D11_BLEND_DESC* description, ID3D11BlendState** state) {
        if (!description) return E_INVALIDARG;
        return Hand(new BlendState(this, *description), state);
    }

    HRESULT Device::CreateDepthStencilState(const D3D11_DEPTH_STENCIL_DESC* description, ID3D11DepthStencilState** state) {
        if (!description) return E_INVALIDARG;
        return Hand(new DepthStencilState(this, *description), state);
    }

    HRESULT Device::CreateRasterizerState(const D3D11_RASTERIZER_DESC* description, ID3D11RasterizerState** state) {
        if (!description) return E_INVALIDARG;
        return Hand(new RasterizerState(this, *description), state);
    }

    HRESULT Device::CreateSamplerState(const D3D11_SAMPLER_DESC* description, ID3D11SamplerState** state) {
        if (!description) return E_INVALIDARG;
        return Hand(new SamplerState(this, *description), state);
    }

    HRESULT Device::CreateQuery(const D3D11_QUERY_DESC* description, ID3D11Query** query) {
        if (!description) return E_INVALIDARG;
        return Hand(new Query(this, *description), query);
    }

    HRESULT Device::CheckFormatSupport(DXGI_FORMAT format, UINT* support) {
        const FormatInfo info = TextureFormat(format, false, features.unorm16);
        *support = 0;
        if (info.format == WGPUTextureFormat_Undefined || (info.compressed && !features.compressed)) return E_FAIL;
        *support = D3D11_FORMAT_SUPPORT_TEXTURE2D | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
        if (Renderable(info.format)) *support |= D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET | D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE;
        if (Blendable(info.format, features.float32Blendable)) *support |= D3D11_FORMAT_SUPPORT_BLENDABLE;
        if (info.depth) *support |= D3D11_FORMAT_SUPPORT_DEPTH_STENCIL;
        return S_OK;
    }

    HRESULT Device::CheckMultisampleQualityLevels(DXGI_FORMAT format, UINT sampleCount, UINT* levels) {
        *levels = 0;
        const FormatInfo info = TextureFormat(format, true, features.unorm16);
        if (info.format == WGPUTextureFormat_Undefined) return E_INVALIDARG;
        // WebGPU multisamples with 4 samples only.
        if (sampleCount == 1 || (sampleCount == 4 && (info.depth || Renderable(info.format)))) *levels = 1;
        return S_OK;
    }

    HRESULT Device::CheckFeatureSupport(D3D11_FEATURE feature, void* data, UINT size) {
        if (feature != D3D11_FEATURE_THREADING || size < sizeof(D3D11_FEATURE_DATA_THREADING)) return E_INVALIDARG;
        // Any thread creates; the WebGPU objects follow on the main thread.
        auto* threading = static_cast<D3D11_FEATURE_DATA_THREADING*>(data);
        threading->DriverConcurrentCreates = TRUE;
        threading->DriverCommandLists = FALSE;
        return S_OK;
    }

    void Device::GetImmediateContext(ID3D11DeviceContext** out) {
        *out = context.get();
    }

    HRESULT Device::CreateDeviceContextState(UINT, const D3D_FEATURE_LEVEL*, UINT, UINT, REFIID, D3D_FEATURE_LEVEL* chosen, ID3DDeviceContextState** state) {
        if (chosen) *chosen = D3D_FEATURE_LEVEL_11_0;
        return Hand(new ContextState(this), state);
    }

    ID3D11Device* CreateDevice(WGPUDevice device) {
        if (theDevice) return theDevice;
        theDevice = new Device(device);
        Device* made = theDevice;
        Web::AddFrameHooks(
            [made] {
                made->BeginFrame();
                made->context->BeginFrame();
            },
            [made] { return made->context->EndFrame(); });
        return made;
    }

    WGPUTextureView ImGuiTexture(ID3D11ShaderResourceView* view) {
        if (!view) return nullptr;
        auto* own = static_cast<ShaderResourceView*>(view);
        own->shownByImGui = true;
        return own->View();
    }

    std::uint64_t DrawsOwed(ID3D11DeviceContext* context) {
        return static_cast<Context*>(context)->DrawsOwed();
    }
} // namespace D3D11Web
