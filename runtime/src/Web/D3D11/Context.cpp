#include "src/Web/D3D11/Context.h"

#include <emscripten/emscripten.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <format>

// wgpuRenderPassEncoderSetBindGroup hands the browser the whole heap to read the offsets from, and Firefox throws at
// a view of more than 2 GB, which a loaded replay's memory is. The throw ended the frames: the picture stopped for good.
EM_JS_DEPS(bind_group, "$WebGPU")
EM_JS(void, SetBindGroupAt, (WGPURenderPassEncoder pass, std::uint32_t index, WGPUBindGroup group, const std::uint32_t* offsets, std::size_t count), {
    const own = Module.bindGroupOffsets = Module.bindGroupOffsets || new Uint32Array(64);
    const from = offsets >>> 2;
    for (let i = 0; i < count; i++)
        own[i] = HEAPU32[from + i];
    WebGPU.getJsObject(pass >>> 0).setBindGroup(index, WebGPU.getJsObject(group >>> 0), own, 0, count);
});

namespace D3D11Web {
    namespace {
        constexpr std::uint64_t UniformRingBytes = 8u << 20;
        constexpr std::uint64_t UniformHomeBytes = 4u << 20;
        // Writes to a ring this close are joined into one, the bytes between sent too: each write has its own cost,
        // and those bytes are either not read or already there.
        constexpr std::uint64_t SendsJoinedWithin = 8u << 10;
        constexpr std::uint64_t DataRingBytes = 32u << 20;
        // Room past every region, as a stage may declare a constant buffer larger than the one bound.
        constexpr std::uint64_t RingTail = 64u << 10;
        constexpr std::uint32_t RingAlign = 256;
        constexpr std::uint32_t OcclusionQueries = 4096;
        // In seconds, not frames: a fast screen would otherwise drop what a slow one keeps. WebGPU frees a released
        // object only when the page's garbage collector finds it, so whatever is dropped and made again piles up
        // and is freed in one go, a stall of 40 to 90 ms in the browser's GPU process.
        constexpr double GroupsKeptSeconds = 30;
        constexpr double PipelinesKeptSeconds = 600;
        constexpr std::size_t SpareReadbacks = 4;
        // The keys of the layer's own shader modules, beside the hashes of translated ones.
        constexpr std::uint64_t EmptyPixelModule = 1, ClearModule = 2;

        struct Hash {
            std::uint64_t value = 0xcbf29ce484222325ull;

            void Bytes(const void* data, std::size_t size) {
                const auto* bytes = static_cast<const std::uint8_t*>(data);
                std::size_t k = 0;
                for (; k + 8 <= size; k += 8) {
                    std::uint64_t word;
                    std::memcpy(&word, bytes + k, 8);
                    Mix(word);
                }
                for (; k < size; ++k)
                    Mix(bytes[k]);
            }

            void Mix(std::uint64_t word) {
                value = (value ^ word) * 0x9e3779b97f4a7c15ull;
                value ^= value >> 29;
            }

            template<class T>
            void Add(const T& item) {
                Bytes(&item, sizeof(T));
            }
        };

        WGPUStringView Text(const char* text) {
            return {text, WGPU_STRLEN};
        }

        WGPUBlendFactor FactorOf(D3D11_BLEND blend) {
            switch (blend) {
                case D3D11_BLEND_ZERO:
                    return WGPUBlendFactor_Zero;
                case D3D11_BLEND_SRC_COLOR:
                    return WGPUBlendFactor_Src;
                case D3D11_BLEND_INV_SRC_COLOR:
                    return WGPUBlendFactor_OneMinusSrc;
                case D3D11_BLEND_SRC_ALPHA:
                    return WGPUBlendFactor_SrcAlpha;
                case D3D11_BLEND_INV_SRC_ALPHA:
                    return WGPUBlendFactor_OneMinusSrcAlpha;
                case D3D11_BLEND_DEST_ALPHA:
                    return WGPUBlendFactor_DstAlpha;
                case D3D11_BLEND_INV_DEST_ALPHA:
                    return WGPUBlendFactor_OneMinusDstAlpha;
                case D3D11_BLEND_DEST_COLOR:
                    return WGPUBlendFactor_Dst;
                case D3D11_BLEND_INV_DEST_COLOR:
                    return WGPUBlendFactor_OneMinusDst;
                case D3D11_BLEND_SRC_ALPHA_SAT:
                    return WGPUBlendFactor_SrcAlphaSaturated;
                case D3D11_BLEND_BLEND_FACTOR:
                    return WGPUBlendFactor_Constant;
                case D3D11_BLEND_INV_BLEND_FACTOR:
                    return WGPUBlendFactor_OneMinusConstant;
                default:
                    return WGPUBlendFactor_One;
            }
        }

        WGPUBlendOperation OperationOf(D3D11_BLEND_OP op) {
            switch (op) {
                case D3D11_BLEND_OP_SUBTRACT:
                    return WGPUBlendOperation_Subtract;
                case D3D11_BLEND_OP_REV_SUBTRACT:
                    return WGPUBlendOperation_ReverseSubtract;
                case D3D11_BLEND_OP_MIN:
                    return WGPUBlendOperation_Min;
                case D3D11_BLEND_OP_MAX:
                    return WGPUBlendOperation_Max;
                default:
                    return WGPUBlendOperation_Add;
            }
        }

        WGPUBlendComponent ComponentOf(D3D11_BLEND source, D3D11_BLEND destination, D3D11_BLEND_OP op) {
            const WGPUBlendOperation operation = OperationOf(op);
            // WebGPU's min and max take no factors.
            if (operation == WGPUBlendOperation_Min || operation == WGPUBlendOperation_Max) return {operation, WGPUBlendFactor_One, WGPUBlendFactor_One};
            return {operation, FactorOf(source), FactorOf(destination)};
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

        WGPUStencilOperation StencilOf(D3D11_STENCIL_OP op) {
            switch (op) {
                case D3D11_STENCIL_OP_ZERO:
                    return WGPUStencilOperation_Zero;
                case D3D11_STENCIL_OP_REPLACE:
                    return WGPUStencilOperation_Replace;
                case D3D11_STENCIL_OP_INCR_SAT:
                    return WGPUStencilOperation_IncrementClamp;
                case D3D11_STENCIL_OP_DECR_SAT:
                    return WGPUStencilOperation_DecrementClamp;
                case D3D11_STENCIL_OP_INVERT:
                    return WGPUStencilOperation_Invert;
                case D3D11_STENCIL_OP_INCR:
                    return WGPUStencilOperation_IncrementWrap;
                case D3D11_STENCIL_OP_DECR:
                    return WGPUStencilOperation_DecrementWrap;
                default:
                    return WGPUStencilOperation_Keep;
            }
        }

        WGPUStencilFaceState FaceOf(const D3D11_DEPTH_STENCILOP_DESC& face) {
            return {CompareOf(face.StencilFunc), StencilOf(face.StencilFailOp), StencilOf(face.StencilDepthFailOp), StencilOf(face.StencilPassOp)};
        }

        WGPUPrimitiveTopology TopologyOf(D3D11_PRIMITIVE_TOPOLOGY topology) {
            switch (topology) {
                case D3D11_PRIMITIVE_TOPOLOGY_POINTLIST:
                    return WGPUPrimitiveTopology_PointList;
                case D3D11_PRIMITIVE_TOPOLOGY_LINELIST:
                    return WGPUPrimitiveTopology_LineList;
                case D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP:
                    return WGPUPrimitiveTopology_LineStrip;
                case D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP:
                    return WGPUPrimitiveTopology_TriangleStrip;
                default:
                    return WGPUPrimitiveTopology_TriangleList;
            }
        }

        WGPUTextureSampleType SampleTypeOf(Dxbc::Binding binding) {
            switch (binding) {
                case Dxbc::Binding::Float:
                    return WGPUTextureSampleType_Float;
                case Dxbc::Binding::Depth:
                    return WGPUTextureSampleType_Depth;
                case Dxbc::Binding::Stencil:
                case Dxbc::Binding::Uint:
                    return WGPUTextureSampleType_Uint;
                case Dxbc::Binding::Sint:
                    return WGPUTextureSampleType_Sint;
                default:
                    return WGPUTextureSampleType_UnfilterableFloat;
            }
        }

        WGPUTextureViewDimension ViewDimensionOf(std::uint32_t dimension) {
            switch (dimension) {
                case Dxbc::Texture2DArray:
                    return WGPUTextureViewDimension_2DArray;
                case Dxbc::TextureCube:
                    return WGPUTextureViewDimension_Cube;
                case Dxbc::TextureCubeArray:
                    return WGPUTextureViewDimension_CubeArray;
                case Dxbc::Texture3D:
                    return WGPUTextureViewDimension_3D;
                default:
                    return WGPUTextureViewDimension_2D;
            }
        }

        bool Unfilterable(Dxbc::Binding binding) {
            return binding == Dxbc::Binding::UnfilterableFloat || binding == Dxbc::Binding::Uint || binding == Dxbc::Binding::Sint || binding == Dxbc::Binding::Stencil;
        }

        bool BufferBinding(Dxbc::Binding binding) {
            return binding == Dxbc::Binding::BufferFloat4 || binding == Dxbc::Binding::BufferUint4 || binding == Dxbc::Binding::BufferFloat || binding == Dxbc::Binding::BufferUint;
        }

        std::uint32_t ElementBytes(Dxbc::Binding binding) {
            return binding == Dxbc::Binding::BufferFloat || binding == Dxbc::Binding::BufferUint ? 4 : 16;
        }

        // What a slot with nothing usable bound reads as, from the shader's declaration.
        Dxbc::Binding Declared(const Dxbc::ResourceUse& use) {
            if (use.dimension == Dxbc::Buffer) return use.returnType == Dxbc::ReturnType::Uint ? Dxbc::Binding::BufferUint4 : Dxbc::Binding::BufferFloat4;
            if (use.compared) return Dxbc::Binding::Depth;
            if (use.returnType == Dxbc::ReturnType::Uint) return Dxbc::Binding::Uint;
            if (use.returnType == Dxbc::ReturnType::Sint) return Dxbc::Binding::Sint;
            return use.dimension == Dxbc::Texture2DMS ? Dxbc::Binding::UnfilterableFloat : Dxbc::Binding::Float;
        }

        Buffer* AsBuffer(ID3D11Resource* resource) {
            D3D11_RESOURCE_DIMENSION dimension{};
            resource->GetType(&dimension);
            return dimension == D3D11_RESOURCE_DIMENSION_BUFFER ? static_cast<Buffer*>(static_cast<ID3D11Buffer*>(resource)) : nullptr;
        }

        Texture* AsTexture(ID3D11Resource* resource) {
            D3D11_RESOURCE_DIMENSION dimension{};
            resource->GetType(&dimension);
            return dimension == D3D11_RESOURCE_DIMENSION_TEXTURE2D ? static_cast<Texture*>(static_cast<ID3D11Texture2D*>(resource)) : nullptr;
        }

        // Whether any slot changed.
        template<class Own, class Interface, std::size_t N>
        bool Set(std::array<ComPtr<Own>, N>& slots, UINT start, UINT count, Interface* const* items) {
            bool changed = false;
            for (UINT k = 0; k < count && start + k < N; ++k) {
                Own* item = items ? static_cast<Own*>(items[k]) : nullptr;
                if (slots[start + k].Get() == item) continue;
                slots[start + k] = item;
                changed = true;
            }
            return changed;
        }

        template<class Own, class Interface, std::size_t N>
        void Get(const std::array<ComPtr<Own>, N>& slots, UINT start, UINT count, Interface** items) {
            for (UINT k = 0; k < count; ++k) {
                Own* held = start + k < N ? slots[start + k].Get() : nullptr;
                if (held) held->AddRef();
                items[k] = held;
            }
        }

        struct ErrorNote {
            std::string what;
            std::string vertex;
            std::string pixel;
        };

        void OnScopeClosed(WGPUPopErrorScopeStatus, WGPUErrorType type, WGPUStringView message, void* userdata, void*) {
            std::unique_ptr<ErrorNote> note(static_cast<ErrorNote*>(userdata));
            if (type == WGPUErrorType_NoError) return;
            Log(std::format("{} failed: {}\n--- vertex WGSL ---\n{}\n--- pixel WGSL ---\n{}", note->what, std::string_view(message.data ? message.data : "", message.data ? message.length : 0), note->vertex, note->pixel));
        }

        struct Readback {
            WGPUBuffer buffer = nullptr;
            std::vector<std::pair<ComPtr<Query>, std::uint64_t>> owners;
            std::shared_ptr<std::vector<WGPUBuffer>> spares;
        };

        void OnReadback(WGPUMapAsyncStatus status, WGPUStringView, void* userdata, void*) {
            std::unique_ptr<Readback> readback(static_cast<Readback*>(userdata));
            const std::size_t count = readback->owners.size();
            const auto* values = status == WGPUMapAsyncStatus_Success ? static_cast<const std::uint64_t*>(wgpuBufferGetConstMappedRange(readback->buffer, 0, count * 8)) : nullptr;
            for (std::size_t k = 0; k < count; ++k) {
                auto& [query, generation] = readback->owners[k];
                if (query->generation != generation) continue;
                if (values) query->samples += values[k];
                if (query->owed) --query->owed;
            }
            if (values) wgpuBufferUnmap(readback->buffer);
            if (values && readback->spares->size() < SpareReadbacks) {
                readback->spares->push_back(readback->buffer);
                return;
            }
            wgpuBufferDestroy(readback->buffer);
            wgpuBufferRelease(readback->buffer);
        }
    } // namespace

    Context::Context(Device* device) : device_(device), active_(new ContextState(device)) {
        uniforms_.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
        uniforms_.homeBytes = UniformHomeBytes;
        data_.usage = WGPUBufferUsage_Vertex | WGPUBufferUsage_Index | WGPUBufferUsage_Storage | WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc;
        EnsureRing(uniforms_, UniformRingBytes);
        EnsureRing(data_, DataRingBytes);
        WGPUBindGroupLayoutDescriptor empty = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
        emptyLayout_ = wgpuDeviceCreateBindGroupLayout(device_->gpu, &empty);
        WGPUBindGroupDescriptor group = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        group.layout = emptyLayout_;
        emptyGroup_ = wgpuDeviceCreateBindGroup(device_->gpu, &group);
    }

    Context::~Context() = default;

    void Context::GetDevice(ID3D11Device** device) {
        *device = device_;
    }

    // ----- state -----

    void Context::VSSetConstantBuffers(UINT start, UINT count, ID3D11Buffer* const* buffers) {
        if (!Set(state_.vertex.constants, start, count, buffers)) return;
        constantsDirty_[0] = inputsDirty_ = true;
    }

    void Context::PSSetConstantBuffers(UINT start, UINT count, ID3D11Buffer* const* buffers) {
        if (!Set(state_.pixel.constants, start, count, buffers)) return;
        constantsDirty_[1] = inputsDirty_ = true;
    }

    void Context::VSSetShaderResources(UINT start, UINT count, ID3D11ShaderResourceView* const* views) {
        if (!Set(state_.vertex.views, start, count, views)) return;
        resourcesDirty_[0] = bindingsDirty_ = inputsDirty_ = true;
    }

    void Context::PSSetShaderResources(UINT start, UINT count, ID3D11ShaderResourceView* const* views) {
        if (!Set(state_.pixel.views, start, count, views)) return;
        resourcesDirty_[1] = bindingsDirty_ = inputsDirty_ = true;
    }

    void Context::VSSetSamplers(UINT start, UINT count, ID3D11SamplerState* const* samplers) {
        if (Set(state_.vertex.samplers, start, count, samplers)) resourcesDirty_[0] = true;
    }

    void Context::PSSetSamplers(UINT start, UINT count, ID3D11SamplerState* const* samplers) {
        if (Set(state_.pixel.samplers, start, count, samplers)) resourcesDirty_[1] = true;
    }

    void Context::VSSetShader(ID3D11VertexShader* shader, ID3D11ClassInstance* const*, UINT) {
        if (state_.vertexShader.Get() == shader) return;
        state_.vertexShader = static_cast<VertexShader*>(shader);
        pipelineDirty_ = inputsDirty_ = true;
    }

    void Context::PSSetShader(ID3D11PixelShader* shader, ID3D11ClassInstance* const*, UINT) {
        if (state_.pixelShader.Get() == shader) return;
        state_.pixelShader = static_cast<PixelShader*>(shader);
        pipelineDirty_ = inputsDirty_ = true;
    }

    void Context::GSSetShader(ID3D11GeometryShader* shader, ID3D11ClassInstance* const*, UINT) {
        if (shader) Log("geometry shaders are not supported");
    }

    void Context::IASetInputLayout(ID3D11InputLayout* layout) {
        if (state_.layout.Get() == layout) return;
        state_.layout = static_cast<InputLayout*>(layout);
        pipelineDirty_ = inputsDirty_ = true;
    }

    void Context::IASetVertexBuffers(UINT start, UINT count, ID3D11Buffer* const* buffers, const UINT* strides, const UINT* offsets) {
        for (UINT k = 0; k < count && start + k < VertexSlots; ++k) {
            const UINT stride = strides ? strides[k] : 0;
            pipelineDirty_ = pipelineDirty_ || stride != state_.strides[start + k];
            state_.vertexBuffers[start + k] = buffers ? static_cast<Buffer*>(buffers[k]) : nullptr;
            state_.strides[start + k] = stride;
            state_.offsets[start + k] = offsets ? offsets[k] : 0;
        }
        inputsDirty_ = true;
    }

    void Context::IASetIndexBuffer(ID3D11Buffer* buffer, DXGI_FORMAT format, UINT offset) {
        pipelineDirty_ = pipelineDirty_ || format != state_.indexFormat;
        state_.indexBuffer = static_cast<Buffer*>(buffer);
        state_.indexFormat = format;
        state_.indexOffset = offset;
        inputsDirty_ = true;
    }

    void Context::IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY topology) {
        pipelineDirty_ = pipelineDirty_ || topology != state_.topology;
        state_.topology = topology;
    }

    void Context::OMSetRenderTargets(UINT count, ID3D11RenderTargetView* const* targets, ID3D11DepthStencilView* depth) {
        for (UINT k = 0; k < TargetSlots; ++k)
            state_.targets[k] = k < count && targets ? static_cast<RenderTargetView*>(targets[k]) : nullptr;
        state_.depth = static_cast<DepthStencilView*>(depth);
    }

    void Context::OMSetBlendState(ID3D11BlendState* state, const FLOAT factor[4], UINT sampleMask) {
        pipelineDirty_ = pipelineDirty_ || state_.blend.Get() != state || sampleMask != state_.sampleMask;
        state_.blend = static_cast<BlendState*>(state);
        const std::array<float, 4> next = factor ? std::array<float, 4>{factor[0], factor[1], factor[2], factor[3]} : std::array<float, 4>{1, 1, 1, 1};
        blendFactorDirty_ = blendFactorDirty_ || next != state_.blendFactor;
        state_.blendFactor = next;
        state_.sampleMask = sampleMask;
    }

    void Context::OMSetDepthStencilState(ID3D11DepthStencilState* state, UINT stencilRef) {
        pipelineDirty_ = pipelineDirty_ || state_.depthStencil.Get() != state;
        state_.depthStencil = static_cast<DepthStencilState*>(state);
        stencilRefDirty_ = stencilRefDirty_ || stencilRef != state_.stencilRef;
        state_.stencilRef = stencilRef;
    }

    void Context::RSSetState(ID3D11RasterizerState* state) {
        if (state_.raster.Get() == state) return;
        state_.raster = static_cast<RasterizerState*>(state);
        scissorDirty_ = pipelineDirty_ = true;
    }

    void Context::RSSetViewports(UINT count, const D3D11_VIEWPORT* viewports) {
        state_.viewportSet = count > 0;
        if (count) state_.viewport = viewports[0];
        viewportDirty_ = true;
    }

    void Context::RSSetScissorRects(UINT count, const D3D11_RECT* rects) {
        state_.scissorSet = count > 0;
        if (count) state_.scissor = rects[0];
        scissorDirty_ = true;
    }

    void Context::VSGetConstantBuffers(UINT start, UINT count, ID3D11Buffer** buffers) {
        Get(state_.vertex.constants, start, count, buffers);
    }

    void Context::PSGetShaderResources(UINT start, UINT count, ID3D11ShaderResourceView** views) {
        Get(state_.pixel.views, start, count, views);
    }

    void Context::PSGetSamplers(UINT start, UINT count, ID3D11SamplerState** samplers) {
        Get(state_.pixel.samplers, start, count, samplers);
    }

    void Context::OMGetRenderTargets(UINT count, ID3D11RenderTargetView** targets, ID3D11DepthStencilView** depth) {
        if (targets) Get(state_.targets, 0, count, targets);
        if (depth) {
            if (state_.depth) state_.depth->AddRef();
            *depth = state_.depth.Get();
        }
    }

    void Context::RSGetState(ID3D11RasterizerState** state) {
        if (state_.raster) state_.raster->AddRef();
        *state = state_.raster.Get();
    }

    void Context::RSGetViewports(UINT* count, D3D11_VIEWPORT* viewports) {
        if (viewports && *count && state_.viewportSet) viewports[0] = state_.viewport;
        *count = state_.viewportSet ? 1 : 0;
    }

    void Context::ClearState() {
        state_ = BoundState{};
        viewportDirty_ = scissorDirty_ = blendFactorDirty_ = stencilRefDirty_ = true;
        ForgetDrawState();
    }

    void Context::SwapDeviceContextState(ID3DDeviceContextState* state, ID3DDeviceContextState** previous) {
        auto* incoming = static_cast<ContextState*>(state);
        if (incoming && incoming != active_.Get()) {
            *active_->state = std::move(state_);
            state_ = std::move(*incoming->state);
            *incoming->state = BoundState{};
            ComPtr<ContextState> old = std::move(active_);
            active_ = incoming;
            if (previous) *previous = old.Detach();
        } else if (previous) {
            active_->AddRef();
            *previous = active_.Get();
        }
        viewportDirty_ = scissorDirty_ = blendFactorDirty_ = stencilRefDirty_ = true;
        ForgetDrawState();
    }

    void Context::Flush() {
        Submit();
    }

    // ----- recording -----

    WGPUCommandEncoder Context::Encoder() {
        if (!encoder_) encoder_ = wgpuDeviceCreateCommandEncoder(device_->gpu, nullptr);
        return encoder_;
    }

    std::uint64_t Context::ClearKey(const ViewTarget& target) const {
        return target.texture->id << 24 | static_cast<std::uint64_t>(target.mip & 0xff) << 16 | (target.slice & 0xffff);
    }

    bool Context::Attached(const ViewTarget& target) const {
        return pass_ && std::any_of(passTargets_.begin(), passTargets_.end(), [&target](const ViewTarget& t) { return t.texture == target.texture && t.mip == target.mip && t.slice == target.slice; });
    }

    void Context::Used(Texture* texture) {
        texture->usedInSubmission = submission_;
    }

    void Context::ClearRenderTargetView(ID3D11RenderTargetView* target, const FLOAT color[4]) {
        auto* view = static_cast<RenderTargetView*>(target);
        if (!view) return;
        if (Attached(view->target)) EndPass();
        inputsDirty_ = true;
        Clear& clear = clears_[ClearKey(view->target)];
        clear = Clear{};
        clear.color = view;
        clear.value = {color[0], color[1], color[2], color[3]};
    }

    void Context::ClearDepthStencilView(ID3D11DepthStencilView* target, UINT flags, FLOAT depth, UINT8 stencil) {
        auto* view = static_cast<DepthStencilView*>(target);
        if (!view) return;
        if (pass_ && view->id == passDepth_ && !passReadOnlyDepth_ && !passReadOnlyStencil_ && !activeQuery_) {
            ClearDepthInPass(flags, depth, stencil);
            return;
        }
        if (Attached(view->target)) EndPass();
        inputsDirty_ = true;
        Clear& clear = clears_[ClearKey(view->target)];
        clear.color.Reset();
        clear.depth = view;
        if (flags & D3D11_CLEAR_DEPTH) {
            clear.clearDepth = true;
            clear.depthValue = depth;
        }
        if ((flags & D3D11_CLEAR_STENCIL) && view->hasStencil) {
            clear.clearStencil = true;
            clear.stencilValue = stencil;
        }
    }

    void Context::DiscardView(ID3D11View* view) {
        // Clearing costs nothing as a pass begins, unlike loading what nothing reads.
        constexpr FLOAT Nothing[4]{};
        ComPtr<ID3D11RenderTargetView> target;
        if (view && SUCCEEDED(view->QueryInterface(__uuidof(ID3D11RenderTargetView), reinterpret_cast<void**>(target.GetAddressOf())))) ClearRenderTargetView(target.Get(), Nothing);
    }

    // Draws the clear over the open pass, whose other targets would be written out and read back if it ended.
    void Context::ClearDepthInPass(UINT flags, float depth, std::uint8_t stencil) {
        const bool clearDepth = flags & D3D11_CLEAR_DEPTH, clearStencil = flags & D3D11_CLEAR_STENCIL;
        Hash hash;
        hash.Add(passFormats_);
        hash.Add(passDepthFormat_);
        hash.Add(passSamples_);
        hash.Add(clearDepth);
        hash.Add(clearStencil);
        WGPURenderPipeline& pipeline = clearPipelines_[hash.value];
        if (!pipeline) {
            const std::string shader = "@vertex fn vs_main(@builtin(vertex_index) k: u32) -> @builtin(position) vec4f { return vec4f(f32(k & 1u) * 4.0 - 1.0, f32(k >> 1u) * 4.0 - 1.0, 0.0, 1.0); }\n"
                                       "@fragment fn fs_main() {}\n";
            std::array<WGPUColorTargetState, TargetSlots> targets{};
            for (std::size_t k = 0; k < TargetSlots; ++k) {
                targets[k] = WGPU_COLOR_TARGET_STATE_INIT;
                targets[k].format = passFormats_[k];
                targets[k].writeMask = WGPUColorWriteMask_None;
            }
            std::size_t targetCount = TargetSlots;
            while (targetCount && passFormats_[targetCount - 1] == WGPUTextureFormat_Undefined)
                --targetCount;

            WGPUDepthStencilState written = WGPU_DEPTH_STENCIL_STATE_INIT;
            written.format = passDepthFormat_;
            written.depthWriteEnabled = clearDepth ? WGPUOptionalBool_True : WGPUOptionalBool_False;
            written.depthCompare = WGPUCompareFunction_Always;
            const WGPUStencilOperation operation = clearStencil ? WGPUStencilOperation_Replace : WGPUStencilOperation_Keep;
            written.stencilFront = written.stencilBack = {WGPUCompareFunction_Always, operation, operation, operation};

            WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
            fragment.module = ModuleFor(ClearModule, shader);
            fragment.entryPoint = Text("fs_main");
            fragment.targetCount = targetCount;
            fragment.targets = targets.data();
            WGPURenderPipelineDescriptor descriptor = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
            descriptor.vertex.module = fragment.module;
            descriptor.vertex.entryPoint = Text("vs_main");
            descriptor.primitive.topology = WGPUPrimitiveTopology_TriangleList;
            descriptor.depthStencil = &written;
            descriptor.multisample.count = passSamples_;
            descriptor.fragment = &fragment;
            pipeline = wgpuDeviceCreateRenderPipeline(device_->gpu, &descriptor);
        }
        wgpuRenderPassEncoderSetPipeline(pass_, pipeline);
        // The triangle lies at the near plane, which the viewport puts at the depth to write.
        wgpuRenderPassEncoderSetViewport(pass_, 0, 0, static_cast<float>(passWidth_), static_cast<float>(passHeight_), depth, depth);
        wgpuRenderPassEncoderSetScissorRect(pass_, 0, 0, passWidth_, passHeight_);
        wgpuRenderPassEncoderSetStencilReference(pass_, stencil);
        wgpuRenderPassEncoderDraw(pass_, 3, 1, 0, 0);
        passPipeline_ = nullptr;
        viewportDirty_ = scissorDirty_ = stencilRefDirty_ = true;
    }

    void Context::FlushClears(const Texture* texture) {
        if (clears_.empty()) return;
        std::vector<Clear> due;
        for (auto it = clears_.begin(); it != clears_.end();) {
            const Texture* of = it->second.color ? it->second.color->target.texture : it->second.depth ? it->second.depth->target.texture : nullptr;
            if (texture && of != texture) {
                ++it;
                continue;
            }
            due.push_back(std::move(it->second));
            it = clears_.erase(it);
        }
        if (due.empty()) return;
        EndPass();
        for (Clear& clear : due) {
            WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
            WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
            WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
            if (clear.color) {
                color.view = clear.color->View();
                color.loadOp = WGPULoadOp_Clear;
                color.storeOp = WGPUStoreOp_Store;
                color.clearValue = {clear.value[0], clear.value[1], clear.value[2], clear.value[3]};
                descriptor.colorAttachmentCount = 1;
                descriptor.colorAttachments = &color;
                Used(clear.color->target.texture);
            } else if (clear.depth) {
                depth.view = clear.depth->View();
                depth.depthLoadOp = clear.clearDepth ? WGPULoadOp_Clear : WGPULoadOp_Load;
                depth.depthStoreOp = WGPUStoreOp_Store;
                depth.depthClearValue = clear.clearDepth ? clear.depthValue : 1.0f;
                if (clear.depth->hasStencil) {
                    depth.stencilLoadOp = clear.clearStencil ? WGPULoadOp_Clear : WGPULoadOp_Load;
                    depth.stencilStoreOp = WGPUStoreOp_Store;
                    depth.stencilClearValue = clear.stencilValue;
                }
                descriptor.depthStencilAttachment = &depth;
                Used(clear.depth->target.texture);
            } else {
                continue;
            }
            WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(Encoder(), &descriptor);
            wgpuRenderPassEncoderEnd(pass);
            wgpuRenderPassEncoderRelease(pass);
        }
    }

    void Context::FlushAllClears() {
        FlushClears(nullptr);
    }

    void Context::BeginPass(const std::array<RenderTargetView*, TargetSlots>& colors, DepthStencilView* depth) {
        // A pass whose targets were drawn to a moment ago is drawn again in a moment, so a draw it skips while its
        // pipeline compiles comes back. A bake, drawn once, must not skip any (PipelineFor).
        constexpr std::uint64_t SteadyWithinFrames = 30;
        passSteady_ = true;
        const auto drawn = [this](Texture* texture) {
            if (texture->drawnFrame != frame_) {
                texture->drawnBefore = texture->drawnFrame;
                texture->drawnFrame = frame_;
            }
            passSteady_ = passSteady_ && texture->drawnBefore && frame_ - texture->drawnBefore <= SteadyWithinFrames;
        };
        for (RenderTargetView* view : colors)
            if (view) drawn(view->target.texture);
        if (depth) drawn(depth->target.texture);

        std::array<WGPURenderPassColorAttachment, TargetSlots> attachments{};
        std::size_t count = 0;
        passTargets_.clear();
        passFormats_.fill(WGPUTextureFormat_Undefined);
        passSamples_ = 1;
        for (std::size_t k = 0; k < TargetSlots; ++k) {
            attachments[k] = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
            RenderTargetView* view = colors[k];
            if (!view) continue;
            count = k + 1;
            WGPURenderPassColorAttachment& a = attachments[k];
            a.view = view->View();
            a.loadOp = WGPULoadOp_Load;
            a.storeOp = WGPUStoreOp_Store;
            if (const auto clear = clears_.find(ClearKey(view->target)); clear != clears_.end() && clear->second.color) {
                const auto& v = clear->second.value;
                a.loadOp = WGPULoadOp_Clear;
                a.clearValue = {v[0], v[1], v[2], v[3]};
                clears_.erase(clear);
            }
            passFormats_[k] = view->format;
            passTargets_.push_back(view->target);
            const D3D11_TEXTURE2D_DESC& made = view->target.texture->description_;
            passSamples_ = std::max(1u, made.SampleDesc.Count);
            passWidth_ = std::max(1u, made.Width >> view->target.mip);
            passHeight_ = std::max(1u, made.Height >> view->target.mip);
            Used(view->target.texture);
        }

        WGPURenderPassDepthStencilAttachment depthAttachment = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
        // The default is NaN, which Chrome refuses even where nothing is cleared, as on a read-only depth view.
        depthAttachment.depthClearValue = 1.0f;
        passDepthFormat_ = WGPUTextureFormat_Undefined;
        passReadOnlyDepth_ = passReadOnlyStencil_ = false;
        if (depth) {
            depthAttachment.view = depth->View();
            passReadOnlyDepth_ = depth->readOnlyDepth;
            passReadOnlyStencil_ = depth->readOnlyStencil || !depth->hasStencil;
            const auto clear = clears_.find(ClearKey(depth->target));
            const bool clearDepth = clear != clears_.end() && clear->second.clearDepth;
            const bool clearStencil = clear != clears_.end() && clear->second.clearStencil;
            if (depth->readOnlyDepth) {
                depthAttachment.depthReadOnly = true;
            } else {
                depthAttachment.depthLoadOp = clearDepth ? WGPULoadOp_Clear : WGPULoadOp_Load;
                depthAttachment.depthStoreOp = WGPUStoreOp_Store;
                depthAttachment.depthClearValue = clearDepth ? clear->second.depthValue : 1.0f;
            }
            if (depth->hasStencil) {
                if (depth->readOnlyStencil) {
                    depthAttachment.stencilReadOnly = true;
                } else {
                    depthAttachment.stencilLoadOp = clearStencil ? WGPULoadOp_Clear : WGPULoadOp_Load;
                    depthAttachment.stencilStoreOp = WGPUStoreOp_Store;
                    depthAttachment.stencilClearValue = clearStencil ? clear->second.stencilValue : 0;
                }
            }
            if (clear != clears_.end()) clears_.erase(clear);
            passDepthFormat_ = depth->format;
            if (!depth->readOnlyDepth || !passReadOnlyStencil_) passTargets_.push_back(depth->target);
            const D3D11_TEXTURE2D_DESC& made = depth->target.texture->description_;
            passSamples_ = std::max(1u, made.SampleDesc.Count);
            passWidth_ = std::max(1u, made.Width >> depth->target.mip);
            passHeight_ = std::max(1u, made.Height >> depth->target.mip);
            Used(depth->target.texture);
        }

        WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        descriptor.colorAttachmentCount = count;
        descriptor.colorAttachments = attachments.data();
        descriptor.depthStencilAttachment = depth ? &depthAttachment : nullptr;
        descriptor.occlusionQuerySet = occlusionSet_;
        pass_ = wgpuCommandEncoderBeginRenderPass(Encoder(), &descriptor);
        passPipeline_ = nullptr;
        passGroups_.fill(nullptr);
        passVertexBuffers_.fill({});
        passIndexBuffer_ = {};
        passIndexFormat_ = WGPUIndexFormat_Undefined;
        viewportDirty_ = scissorDirty_ = blendFactorDirty_ = stencilRefDirty_ = true;
        ForgetDrawState();
    }

    void Context::EndPass() {
        if (!pass_) return;
        if (occlusionOpen_) {
            wgpuRenderPassEncoderEndOcclusionQuery(pass_);
            occlusionOpen_ = false;
        }
        wgpuRenderPassEncoderEnd(pass_);
        wgpuRenderPassEncoderRelease(pass_);
        pass_ = nullptr;
        passTargets_.clear();
    }

    bool Context::EnsurePass() {
        std::array<RenderTargetView*, TargetSlots> colors{};
        std::array<std::uint64_t, TargetSlots> ids{};
        bool any = false;
        for (std::size_t k = 0; k < TargetSlots; ++k) {
            colors[k] = state_.targets[k].Get();
            ids[k] = colors[k] ? colors[k]->id : 0;
            any = any || colors[k];
        }
        DepthStencilView* depth = state_.depth.Get();
        if (!any && !depth) return false;
        const std::uint64_t depthId = depth ? depth->id : 0;
        // Without a pixel shader nothing reaches the pass's color targets, so depth-only draws needn't break it.
        if (pass_ && depthId == passDepth_ && (ids == passColors_ || (!any && !state_.pixelShader))) return true;
        EndPass();
        // A read-only depth view can't take a clear, so a clear still owed goes first.
        if (depth && (depth->readOnlyDepth || depth->readOnlyStencil)) FlushClears(depth->target.texture);
        passColors_ = ids;
        passDepth_ = depthId;
        BeginPass(colors, depth);
        return true;
    }

    void Context::Submit() {
        EndPass();
        const bool recorded = encoder_ != nullptr;
        WGPUCommandBuffer commands = nullptr;
        std::unique_ptr<Readback> readback;
        if (recorded) {
            if (occlusionSet_ && !occlusionOwners_.empty()) {
                const std::uint64_t bytes = occlusionOwners_.size() * 8;
                // Kept from one submission to the next, as are the readback buffers once their results are read.
                if (!occlusionResolve_) {
                    WGPUBufferDescriptor descriptor = WGPU_BUFFER_DESCRIPTOR_INIT;
                    descriptor.size = OcclusionQueries * 8;
                    descriptor.usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc;
                    occlusionResolve_ = wgpuDeviceCreateBuffer(device_->gpu, &descriptor);
                }
                readback = std::make_unique<Readback>();
                readback->spares = spareReadbacks_;
                if (!spareReadbacks_->empty()) {
                    readback->buffer = spareReadbacks_->back();
                    spareReadbacks_->pop_back();
                } else {
                    WGPUBufferDescriptor descriptor = WGPU_BUFFER_DESCRIPTOR_INIT;
                    descriptor.size = OcclusionQueries * 8;
                    descriptor.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
                    readback->buffer = wgpuDeviceCreateBuffer(device_->gpu, &descriptor);
                }
                readback->owners = std::move(occlusionOwners_);
                wgpuCommandEncoderResolveQuerySet(encoder_, occlusionSet_, 0, static_cast<std::uint32_t>(readback->owners.size()), occlusionResolve_, 0);
                wgpuCommandEncoderCopyBufferToBuffer(encoder_, occlusionResolve_, 0, readback->buffer, 0, bytes);
            }
            commands = wgpuCommandEncoderFinish(encoder_, nullptr);
            wgpuCommandEncoderRelease(encoder_);
            encoder_ = nullptr;
        }
        WriteRing(uniforms_);
        WriteRing(data_);
        if (commands) {
            wgpuQueueSubmit(device_->queue, 1, &commands);
            wgpuCommandBufferRelease(commands);
        }
        if (readback) {
            WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
            callback.mode = WGPUCallbackMode_AllowSpontaneous;
            callback.callback = OnReadback;
            const std::uint64_t bytes = readback->owners.size() * 8;
            WGPUBuffer buffer = readback->buffer;
            callback.userdata1 = readback.release();
            wgpuBufferMapAsync(buffer, WGPUMapMode_Read, 0, bytes, callback);
        }
        occlusionOwners_.clear();
        occlusionOpen_ = false;
        for (WGPUTexture texture : destroyAfterSubmit_) {
            wgpuTextureDestroy(texture);
            wgpuTextureRelease(texture);
        }
        destroyAfterSubmit_.clear();
        for (WGPUBuffer buffer : buffersAfterSubmit_) {
            wgpuBufferDestroy(buffer);
            wgpuBufferRelease(buffer);
        }
        buffersAfterSubmit_.clear();
        if (recorded) ++submission_;
        // What draws read from the rings is placed again.
        ForgetDrawState();
    }

    bool Context::EndFrame() {
        FlushAllClears();
        Submit();
        return submission_ != frameSubmission_;
    }

    void Context::BeginFrame() {
        frameSubmission_ = submission_;
        now_ = emscripten_get_now() / 1000.0;
        if (++frame_ % 64 == 0) Purge();
        pipelineWorkMs_ = 0;
        if (overBudget_) ++drawsOwed_;
        overBudget_ = false;
    }

    struct Context::PendingPipeline {
        Context* context = nullptr;
        std::uint64_t key = 0;
        ErrorNote note;
    };

    void Context::OnPipelineMade(WGPUCreatePipelineAsyncStatus status, WGPURenderPipeline pipeline, WGPUStringView message, void* userdata, void*) {
        std::unique_ptr<PendingPipeline> pending(static_cast<PendingPipeline*>(userdata));
        const auto found = pending->context->pipelines_.find(pending->key);
        const bool made = status == WGPUCreatePipelineAsyncStatus_Success && pipeline;
        if (!made) Log(std::format("{} failed: {}\n--- vertex WGSL ---\n{}\n--- pixel WGSL ---\n{}", pending->note.what, std::string_view(message.data ? message.data : "", message.data ? message.length : 0), pending->note.vertex, pending->note.pixel));
        // Purged meanwhile, it's let go; failed, its draws stay skipped.
        const bool waited = found != pending->context->pipelines_.end() && found->second.pending;
        if (waited) {
            found->second.pending = false;
            found->second.failed = !made;
        }
        if (waited && made) {
            found->second.object = pipeline;
            ++pending->context->drawsOwed_;
        } else if (pipeline) {
            wgpuRenderPipelineRelease(pipeline);
        }
    }

    // ----- rings -----

    void Context::EnsureRing(Ring& ring, std::uint64_t size) {
        if (ring.buffer && ring.capacity >= size) return;
        if (ring.buffer) {
            wgpuBufferDestroy(ring.buffer);
            wgpuBufferRelease(ring.buffer);
            // Bind groups name the ring.
            for (auto& [key, cached] : groups_)
                wgpuBindGroupRelease(static_cast<WGPUBindGroup>(cached.object));
            groups_.clear();
        }
        ring.capacity = std::max<std::uint64_t>(size, ring.capacity * 2);
        WGPUBufferDescriptor descriptor = WGPU_BUFFER_DESCRIPTOR_INIT;
        descriptor.size = ring.Tail() + RingTail;
        descriptor.usage = ring.usage;
        ring.buffer = wgpuDeviceCreateBuffer(device_->gpu, &descriptor);
        ring.staging.assign(static_cast<std::size_t>(ring.Tail() + RingTail), 0);
        // A new buffer holds no homes: each buffer takes a new one as it's next placed.
        ++ring.homeGeneration;
        ring.homesUsed = 0;
        ring.homesFull = false;
        ring.sends.clear();
        ForgetDrawState();
    }

    void Context::WriteRing(Ring& ring) {
        ring.used = 0;
        std::sort(ring.sends.begin(), ring.sends.end());
        for (std::size_t k = 0; k < ring.sends.size();) {
            const std::uint64_t from = ring.sends[k].first & ~3ull;
            std::uint64_t to = ring.sends[k].second;
            for (++k; k < ring.sends.size() && ring.sends[k].first <= to + SendsJoinedWithin; ++k)
                to = std::max(to, ring.sends[k].second);
            wgpuQueueWriteBuffer(device_->queue, ring.buffer, from, ring.staging.data() + from, (to - from + 3) & ~3ull);
        }
        ring.sends.clear();
        // Homes are let go only between submissions, as this one's draws read theirs.
        if (ring.homesFull) {
            ++ring.homeGeneration;
            ring.homesUsed = 0;
            ring.homesFull = false;
        }
    }

    std::uint64_t Context::Allocate(Ring& ring, std::uint64_t size, std::uint32_t align) {
        const std::uint64_t at = (ring.used + align - 1) / align * align;
        if (at + size > ring.capacity) return UINT64_MAX;
        ring.used = at + size;
        return at;
    }

    // A buffer's whole size is set aside in its ring, and its contents are copied in as far as the draws read them:
    // a dynamic buffer is often much larger than what was written to it this time.
    BufferPlace Context::Place(Buffer* buffer, std::uint64_t reads) {
        if (!buffer->Ringed()) {
            buffer->usedInSubmission = submission_;
            return {buffer->Own(), 0};
        }
        const std::uint64_t size = buffer->shadow.size();
        const bool constant = buffer->description_.BindFlags & D3D11_BIND_CONSTANT_BUFFER;
        Ring& ring = constant ? uniforms_ : data_;
        if (buffer->ringSubmission != submission_) {
            if (BufferPlace home; constant && PlaceHome(buffer, home)) {
                buffer->ring = home;
                buffer->ringCopied = size;
                buffer->ringSubmission = submission_;
                return home;
            }
            std::uint64_t at = Allocate(ring, size, RingAlign);
            if (at == UINT64_MAX && pass_) {
                // PrepareDraw makes room before a pass opens; reading the ring's zeroed tail is all that is left here.
                Log("a ring ran out of room inside a pass");
                return {ring.buffer, ring.Tail()};
            }
            if (at == UINT64_MAX) {
                Submit();
                EnsureRing(ring, size + RingAlign);
                at = Allocate(ring, size, RingAlign);
            }
            buffer->ring = {ring.buffer, at};
            buffer->ringCopied = 0;
            buffer->ringSubmission = submission_;
        }
        const std::uint64_t copy = std::min(reads, size);
        if (copy > buffer->ringCopied) {
            const std::uint64_t from = buffer->ring.offset + buffer->ringCopied;
            std::memcpy(ring.staging.data() + from, buffer->shadow.data() + buffer->ringCopied, copy - buffer->ringCopied);
            Send(ring, from, copy - buffer->ringCopied);
            buffer->ringCopied = copy;
        }
        return buffer->ring;
    }

    void Context::Send(Ring& ring, std::uint64_t from, std::uint64_t size) {
        if (!ring.sends.empty()) {
            auto& [lastFrom, lastTo] = ring.sends.back();
            if (from >= lastFrom && from <= lastTo + SendsJoinedWithin) {
                lastTo = std::max(lastTo, from + size);
                return;
            }
        }
        ring.sends.emplace_back(from, from + size);
    }

    // A constant buffer keeps one place, its home, while its contents stay the same, so they are copied and sent once
    // instead of in every submission: most of a frame's constant buffers (the map's materials) never change. Contents
    // that change are written over the home before the submission that reads them, as queue writes land after the
    // submissions before; a second change within one submission, whose draws read the home already, goes to the ring.
    bool Context::PlaceHome(Buffer* buffer, BufferPlace& place) {
        Ring& ring = uniforms_;
        const std::uint64_t size = buffer->shadow.size();
        if (buffer->homeGeneration != ring.homeGeneration) {
            const std::uint64_t at = (ring.homesUsed + RingAlign - 1) / RingAlign * RingAlign;
            if (at + size > ring.homeBytes) {
                // Full of the homes of buffers since released: they're all let go after this submission.
                ring.homesFull = true;
                return false;
            }
            ring.homesUsed = at + size;
            buffer->home = ring.capacity + at;
            buffer->homeGeneration = ring.homeGeneration;
            buffer->homeVersion = 0;
            buffer->homeReadInSubmission = 0;
        }
        if (buffer->homeVersion != buffer->version) {
            if (buffer->homeReadInSubmission == submission_) return false;
            std::memcpy(ring.staging.data() + buffer->home, buffer->shadow.data(), size);
            Send(ring, buffer->home, size);
            buffer->homeVersion = buffer->version;
        }
        buffer->homeReadInSubmission = submission_;
        place = {ring.buffer, buffer->home};
        return true;
    }

    // ----- resources -----

    HRESULT Context::Map(ID3D11Resource* resource, UINT, D3D11_MAP, UINT, D3D11_MAPPED_SUBRESOURCE* mapped) {
        Buffer* buffer = AsBuffer(resource);
        if (!buffer || buffer->shadow.empty() || !mapped) return E_INVALIDARG;
        mapped->pData = buffer->shadow.data();
        mapped->RowPitch = buffer->description_.ByteWidth;
        mapped->DepthPitch = buffer->description_.ByteWidth;
        return S_OK;
    }

    void Context::Unmap(ID3D11Resource* resource, UINT) {
        Buffer* buffer = AsBuffer(resource);
        if (!buffer) return;
        if (buffer->Ringed()) {
            buffer->ringSubmission = 0;
            ++buffer->version;
            BufferWritten(buffer);
            return;
        }
        IndicesWritten(buffer, true);
        if (!buffer->own) return;
        if (buffer->usedInSubmission == submission_) Submit();
        wgpuQueueWriteBuffer(device_->queue, buffer->own, 0, buffer->shadow.data(), buffer->shadow.size());
    }

    void Context::UpdateSubresource(ID3D11Resource* destination, UINT subresource, const D3D11_BOX* box, const void* data, UINT rowPitch, UINT) {
        if (!destination || !data) return;
        if (Buffer* buffer = AsBuffer(destination)) {
            if (buffer->shadow.empty()) return;
            const std::uint32_t from = box ? box->left : 0;
            const std::uint32_t to = std::min<std::uint32_t>(box ? box->right : buffer->description_.ByteWidth, buffer->description_.ByteWidth);
            if (to <= from) return;
            std::memcpy(buffer->shadow.data() + from, data, to - from);
            if (buffer->Ringed()) {
                buffer->ringSubmission = 0;
                ++buffer->version;
                BufferWritten(buffer);
                return;
            }
            IndicesWritten(buffer, true);
            if (!buffer->own) return;
            if (buffer->usedInSubmission == submission_) Submit();
            const std::uint32_t start = from & ~3u, end = std::min<std::uint32_t>((to + 3) & ~3u, static_cast<std::uint32_t>(buffer->shadow.size()));
            wgpuQueueWriteBuffer(device_->queue, buffer->own, start, buffer->shadow.data() + start, end - start);
            return;
        }
        Texture* texture = AsTexture(destination);
        if (!texture) return;
        // A write goes ahead of everything recorded, so what was recorded with the texture goes to the GPU first.
        const bool clearOwed = std::any_of(clears_.begin(), clears_.end(), [texture](const auto& entry) { return (entry.first >> 24) == texture->id; });
        if (clearOwed) FlushClears(texture);
        if (clearOwed || texture->usedInSubmission == submission_) Submit();
        texture->Write(subresource, box, data, rowPitch);
    }

    void Context::CopyResource(ID3D11Resource* destination, ID3D11Resource* source) {
        if (!destination || !source) return;
        Texture* to = AsTexture(destination);
        Texture* from = AsTexture(source);
        if (to && from) {
            FlushClears(from);
            std::erase_if(clears_, [to](const auto& entry) { return (entry.first >> 24) == to->id; });
            EndPass();
            const std::uint32_t mips = std::min(to->description_.MipLevels, from->description_.MipLevels);
            const std::uint32_t slices = std::min(to->description_.ArraySize, from->description_.ArraySize);
            for (std::uint32_t slice = 0; slice < slices; ++slice) {
                for (std::uint32_t mip = 0; mip < mips; ++mip) {
                    WGPUTexelCopyTextureInfo a = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
                    a.texture = from->Get();
                    a.mipLevel = mip;
                    a.origin = {0, 0, slice};
                    WGPUTexelCopyTextureInfo b = a;
                    b.texture = to->Get();
                    std::uint32_t width = std::max(1u, from->description_.Width >> mip), height = std::max(1u, from->description_.Height >> mip);
                    if (from->format.compressed) {
                        width = (width + 3) & ~3u;
                        height = (height + 3) & ~3u;
                    }
                    const WGPUExtent3D size{width, height, 1};
                    wgpuCommandEncoderCopyTextureToTexture(Encoder(), &a, &b, &size);
                }
            }
            Used(to);
            Used(from);
            return;
        }
        Buffer* into = AsBuffer(destination);
        Buffer* out = AsBuffer(source);
        if (!into || !out || into->Ringed()) return;
        const BufferPlace place = Place(out);
        EndPass();
        const std::uint64_t bytes = std::min(into->shadow.size(), out->shadow.size()) & ~3ull;
        const bool copied = !out->shadow.empty() && !into->shadow.empty();
        if (copied) std::memcpy(into->shadow.data(), out->shadow.data(), bytes);
        wgpuCommandEncoderCopyBufferToBuffer(Encoder(), place.buffer, place.offset, into->Own(), 0, bytes);
        into->usedInSubmission = submission_;
        IndicesWritten(into, copied);
    }

    void Context::IndicesWritten(Buffer* buffer, bool shadowCurrent) {
        if (!(buffer->description_.BindFlags & D3D11_BIND_INDEX_BUFFER) || buffer->Ringed()) return;
        if (shadowCurrent)
            buffer->NoteIndices();
        else
            buffer->indexHighs = {};
    }

    void Context::CopySubresourceRegion(ID3D11Resource* destination, UINT destinationSubresource, UINT x, UINT y, UINT, ID3D11Resource* source, UINT sourceSubresource, const D3D11_BOX* box) {
        if (!destination || !source) return;
        Texture* to = AsTexture(destination);
        Texture* from = AsTexture(source);
        if (!to || !from) {
            Buffer* into = AsBuffer(destination);
            Buffer* out = AsBuffer(source);
            if (!into || !out || into->Ringed()) return;
            const BufferPlace place = Place(out);
            EndPass();
            const std::uint32_t left = box ? box->left : 0, right = box ? box->right : out->description_.ByteWidth;
            const std::uint64_t bytes = (right - left) & ~3u;
            const bool copied = !out->shadow.empty() && !into->shadow.empty() && x + bytes <= into->shadow.size();
            if (copied) std::memcpy(into->shadow.data() + x, out->shadow.data() + left, bytes);
            wgpuCommandEncoderCopyBufferToBuffer(Encoder(), place.buffer, place.offset + left, into->Own(), x, bytes);
            into->usedInSubmission = submission_;
            IndicesWritten(into, copied);
            return;
        }
        FlushClears(from);
        FlushClears(to);
        EndPass();
        const std::uint32_t fromMip = sourceSubresource % from->description_.MipLevels, fromSlice = sourceSubresource / from->description_.MipLevels;
        const std::uint32_t toMip = destinationSubresource % to->description_.MipLevels, toSlice = destinationSubresource / to->description_.MipLevels;
        const std::uint32_t mipWidth = std::max(1u, from->description_.Width >> fromMip), mipHeight = std::max(1u, from->description_.Height >> fromMip);
        WGPUTexelCopyTextureInfo a = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        a.texture = from->Get();
        a.mipLevel = fromMip;
        a.origin = {box ? box->left : 0, box ? box->top : 0, fromSlice};
        WGPUTexelCopyTextureInfo b = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        b.texture = to->Get();
        b.mipLevel = toMip;
        b.origin = {x, y, toSlice};
        WGPUExtent3D size{box ? box->right - box->left : mipWidth, box ? box->bottom - box->top : mipHeight, 1};
        if (from->format.compressed) {
            size.width = std::min((size.width + 3) & ~3u, ((mipWidth + 3) & ~3u) - a.origin.x);
            size.height = std::min((size.height + 3) & ~3u, ((mipHeight + 3) & ~3u) - a.origin.y);
        }
        wgpuCommandEncoderCopyTextureToTexture(Encoder(), &a, &b, &size);
        Used(to);
        Used(from);
    }

    void Context::ResolveSubresource(ID3D11Resource* destination, UINT destinationSubresource, ID3D11Resource* source, UINT sourceSubresource, DXGI_FORMAT format) {
        Texture* to = destination ? AsTexture(destination) : nullptr;
        Texture* from = source ? AsTexture(source) : nullptr;
        if (!to || !from) return;
        FlushClears(from);
        EndPass();
        const std::uint32_t toMip = destinationSubresource % to->description_.MipLevels, toSlice = destinationSubresource / to->description_.MipLevels;
        const std::uint32_t fromSlice = sourceSubresource / from->description_.MipLevels;
        const WGPUTextureFormat viewFormat = ViewFormatOf(format, from->format).format;
        std::erase_if(clears_, [this, to, toMip, toSlice](const auto& entry) { return entry.first == ClearKey({to, toMip, toSlice}); });
        WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        color.view = from->SubresourceView(viewFormat, WGPUTextureAspect_All, 0, fromSlice);
        color.resolveTarget = to->SubresourceView(viewFormat, WGPUTextureAspect_All, toMip, toSlice);
        color.loadOp = WGPULoadOp_Load;
        color.storeOp = WGPUStoreOp_Store;
        WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        descriptor.colorAttachmentCount = 1;
        descriptor.colorAttachments = &color;
        WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(Encoder(), &descriptor);
        wgpuRenderPassEncoderEnd(pass);
        wgpuRenderPassEncoderRelease(pass);
        Used(to);
        Used(from);
    }

    // ----- queries -----

    void Context::Begin(ID3D11Asynchronous* async) {
        auto* query = static_cast<Query*>(static_cast<ID3D11Query*>(async));
        const D3D11_QUERY type = query->description_.Query;
        if (type != D3D11_QUERY_OCCLUSION && type != D3D11_QUERY_OCCLUSION_PREDICATE) return;
        if (activeQuery_) End(activeQuery_.Get());
        query->samples = 0;
        query->owed = 0;
        query->ended = false;
        ++query->generation;
        activeQuery_ = query;
        if (!occlusionSet_) {
            // Passes take their query set as they begin.
            EndPass();
            WGPUQuerySetDescriptor descriptor = WGPU_QUERY_SET_DESCRIPTOR_INIT;
            descriptor.type = WGPUQueryType_Occlusion;
            descriptor.count = OcclusionQueries;
            occlusionSet_ = wgpuDeviceCreateQuerySet(device_->gpu, &descriptor);
        }
    }

    void Context::End(ID3D11Asynchronous* async) {
        auto* query = static_cast<Query*>(static_cast<ID3D11Query*>(async));
        query->ended = true;
        if (activeQuery_.Get() != query) return;
        if (occlusionOpen_ && pass_) {
            wgpuRenderPassEncoderEndOcclusionQuery(pass_);
            occlusionOpen_ = false;
        }
        activeQuery_.Reset();
    }

    HRESULT Context::GetData(ID3D11Asynchronous* async, void* data, UINT size, UINT) {
        auto* query = static_cast<Query*>(static_cast<ID3D11Query*>(async));
        const D3D11_QUERY type = query->description_.Query;
        if (type != D3D11_QUERY_OCCLUSION && type != D3D11_QUERY_OCCLUSION_PREDICATE) return S_FALSE;
        if (!query->ended || query->owed) return S_FALSE;
        if (data && type == D3D11_QUERY_OCCLUSION && size >= sizeof(UINT64)) *static_cast<UINT64*>(data) = query->samples;
        if (data && type == D3D11_QUERY_OCCLUSION_PREDICATE && size >= sizeof(BOOL)) *static_cast<BOOL*>(data) = query->samples ? TRUE : FALSE;
        return S_OK;
    }

    // ----- drawing -----

    std::array<Dxbc::Binding, Dxbc::MaxSlots> Context::BindingsFor(const Dxbc::Shader& shader, const StageBindings& stage) const {
        std::array<Dxbc::Binding, Dxbc::MaxSlots> bindings{};
        for (const auto& [slot, use] : shader.resources) {
            if (slot >= Dxbc::MaxSlots) continue;
            Dxbc::Binding binding = Declared(use);
            const ShaderResourceView* view = stage.views[slot].Get();
            const bool usable = view && (use.dimension == Dxbc::Buffer) == static_cast<bool>(view->buffer) && (use.dimension == Dxbc::Texture2DMS) == view->multisampled && !(view->texture && std::any_of(passTargets_.begin(), passTargets_.end(), [view](const ViewTarget& t) { return view->Covers(t); }));
            if (usable && !use.compared) binding = view->binding;
            bindings[slot] = binding;
        }
        return bindings;
    }

    void Context::BuildStageLayout(StageLayout& stage, const Dxbc::Shader& shader, const std::array<Dxbc::Binding, Dxbc::MaxSlots>& bindings, WGPUShaderStage visibility, bool dynamicBuffers) {
        stage.dynamicBuffers = dynamicBuffers;
        std::vector<WGPUBindGroupLayoutEntry> constants;
        for (const auto& [slot, size] : shader.constantBuffers) {
            WGPUBindGroupLayoutEntry entry = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
            entry.binding = slot;
            entry.visibility = visibility;
            entry.buffer.type = WGPUBufferBindingType_Uniform;
            entry.buffer.hasDynamicOffset = true;
            entry.buffer.minBindingSize = static_cast<std::uint64_t>(size) * 16;
            constants.push_back(entry);
            stage.constantSlots.push_back(slot);
            stage.constantSizes.push_back(size * 16);
        }
        std::vector<WGPUBindGroupLayoutEntry> resources;
        for (const auto& [slot, use] : shader.resources) {
            if (slot >= Dxbc::MaxSlots) continue;
            WGPUBindGroupLayoutEntry entry = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
            entry.binding = Dxbc::TextureBindingBase + slot;
            entry.visibility = visibility;
            if (use.dimension == Dxbc::Buffer) {
                entry.buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
                entry.buffer.hasDynamicOffset = dynamicBuffers;
            } else {
                entry.texture.sampleType = use.compared ? WGPUTextureSampleType_Depth : SampleTypeOf(bindings[slot]);
                entry.texture.viewDimension = ViewDimensionOf(use.dimension);
                entry.texture.multisampled = use.dimension == Dxbc::Texture2DMS;
            }
            resources.push_back(entry);
            stage.views.push_back({slot, use.dimension, use.compared ? Dxbc::Binding::Depth : bindings[slot]});
        }
        for (const auto& [slot, comparison] : shader.samplers) {
            if (slot >= SamplerSlots) continue;
            bool nearest = false;
            for (const auto& [texture, use] : shader.resources)
                if (texture < Dxbc::MaxSlots && std::find(use.samplers.begin(), use.samplers.end(), slot) != use.samplers.end() && Unfilterable(bindings[texture])) nearest = true;
            WGPUBindGroupLayoutEntry entry = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
            entry.binding = Dxbc::SamplerBindingBase + slot;
            entry.visibility = visibility;
            entry.sampler.type = comparison ? WGPUSamplerBindingType_Comparison : nearest ? WGPUSamplerBindingType_NonFiltering : WGPUSamplerBindingType_Filtering;
            resources.push_back(entry);
            stage.samplers.push_back({slot, comparison, nearest && !comparison});
        }
        WGPUBindGroupLayoutDescriptor descriptor = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
        if (!constants.empty()) {
            descriptor.entryCount = constants.size();
            descriptor.entries = constants.data();
            stage.constants = wgpuDeviceCreateBindGroupLayout(device_->gpu, &descriptor);
        }
        if (!resources.empty()) {
            descriptor.entryCount = resources.size();
            descriptor.entries = resources.data();
            stage.resources = wgpuDeviceCreateBindGroupLayout(device_->gpu, &descriptor);
            stage.resourcesId = NextObjectId();
        }
    }

    Context::Layout* Context::LayoutFor(const Dxbc::Shader* vs, std::uint64_t vsId, const Dxbc::Shader* ps, std::uint64_t psId, const std::array<Dxbc::Binding, Dxbc::MaxSlots>& vsBindings, const std::array<Dxbc::Binding, Dxbc::MaxSlots>& psBindings) {
        Hash hash;
        hash.Add(vsId);
        hash.Add(psId);
        hash.Add(vsBindings);
        hash.Add(psBindings);
        auto& slot = layouts_[hash.value];
        if (!slot) {
            slot = std::make_unique<Layout>();
            slot->key = hash.value;
            const auto bufferViews = [](const Dxbc::Shader* shader) {
                if (!shader) return std::size_t{0};
                return static_cast<std::size_t>(std::count_if(shader->resources.begin(), shader->resources.end(), [](const auto& entry) { return entry.first < Dxbc::MaxSlots && entry.second.dimension == Dxbc::Buffer; }));
            };
            const bool dynamicBuffers = bufferViews(vs) + bufferViews(ps) <= device_->features.limits.maxDynamicStorageBuffersPerPipelineLayout;
            BuildStageLayout(slot->vertex, *vs, vsBindings, WGPUShaderStage_Vertex, dynamicBuffers);
            if (ps) BuildStageLayout(slot->pixel, *ps, psBindings, WGPUShaderStage_Fragment, dynamicBuffers);
            const std::size_t dynamic = slot->vertex.constantSlots.size() + slot->pixel.constantSlots.size();
            if (dynamic > device_->features.limits.maxDynamicUniformBuffersPerPipelineLayout) Log(std::format("{} constant buffers are past this device's {}", dynamic, device_->features.limits.maxDynamicUniformBuffersPerPipelineLayout));
            const WGPUBindGroupLayout groups[4] = {slot->vertex.constants ? slot->vertex.constants : emptyLayout_, slot->pixel.constants ? slot->pixel.constants : emptyLayout_, slot->vertex.resources ? slot->vertex.resources : emptyLayout_, slot->pixel.resources ? slot->pixel.resources : emptyLayout_};
            WGPUPipelineLayoutDescriptor descriptor = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
            descriptor.bindGroupLayoutCount = 4;
            descriptor.bindGroupLayouts = groups;
            slot->pipeline = wgpuDeviceCreatePipelineLayout(device_->gpu, &descriptor);
        }
        slot->usedAt = now_;
        return slot.get();
    }

    WGPUShaderModule Context::ModuleFor(std::uint64_t key, const std::string& wgsl) {
        Cached& cached = modules_[key];
        cached.usedAt = now_;
        if (cached.object) return static_cast<WGPUShaderModule>(cached.object);
        WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
        source.code = {wgsl.data(), wgsl.size()};
        WGPUShaderModuleDescriptor descriptor = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
        descriptor.nextInChain = &source.chain;
        cached.object = wgpuDeviceCreateShaderModule(device_->gpu, &descriptor);
        return static_cast<WGPUShaderModule>(cached.object);
    }

    WGPURenderPipeline Context::PipelineFor(Layout& layout, bool indexed, const std::array<Dxbc::Binding, Dxbc::MaxSlots>& vsBindings, const std::array<Dxbc::Binding, Dxbc::MaxSlots>& psBindings) {
        VertexShader* vs = state_.vertexShader.Get();
        PixelShader* ps = state_.pixelShader.Get();
        InputLayout* input = state_.layout.Get();
        const bool strip = state_.topology == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP || state_.topology == D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP;
        const WGPUIndexFormat stripFormat = strip && indexed ? (state_.indexFormat == DXGI_FORMAT_R32_UINT ? WGPUIndexFormat_Uint32 : WGPUIndexFormat_Uint16) : WGPUIndexFormat_Undefined;
        // Slots the layout doesn't read keep strides from earlier draws, which must not split the pipeline.
        std::array<UINT, VertexSlots> strides{};
        if (input)
            for (const LayoutElement& element : input->elements)
                if (element.slot < VertexSlots) strides[element.slot] = state_.strides[element.slot];

        Hash hash;
        hash.Add(layout.key);
        hash.Add(vs->id);
        hash.Add(ps ? ps->id : 0);
        hash.Add(input ? input->id : 0);
        hash.Add(strides);
        hash.Add(state_.topology);
        hash.Add(stripFormat);
        hash.Add(state_.blend ? state_.blend->id : 0);
        hash.Add(state_.depthStencil ? state_.depthStencil->id : 0);
        hash.Add(state_.raster ? state_.raster->id : 0);
        hash.Add(state_.sampleMask);
        hash.Add(passFormats_);
        hash.Add(passDepthFormat_);
        hash.Add(passSamples_);
        hash.Add(passReadOnlyDepth_);
        hash.Add(passReadOnlyStencil_);
        Cached& cached = pipelines_[hash.value];
        cached.usedAt = now_;
        if (cached.object) return static_cast<WGPURenderPipeline>(cached.object);
        // In a steady pass a new pipeline compiles off the frame and its draws wait for it, rather than the frame
        // waiting: the first sight of an effect would stall the picture for each. Translating its shaders runs here,
        // so only a few milliseconds of that go into one frame. Elsewhere, as in a bake, the draw can't wait.
        constexpr double TranslationPerFrameMs = 3.0;
        if (cached.failed) return nullptr;
        if (cached.pending && !passSteady_) cached.pending = false;
        if (cached.pending) return nullptr;
        if (passSteady_ && pipelineWorkMs_ >= TranslationPerFrameMs) {
            overBudget_ = true;
            return nullptr;
        }
        const double startedAt = emscripten_get_now();

        // The vertex stage reads what the layout feeds by semantic, and writes what the pixel stage reads.
        Dxbc::VertexLink link;
        link.pixel = ps ? ps->code.get() : nullptr;
        std::array<std::vector<WGPUVertexAttribute>, VertexSlots> attributes;
        std::array<bool, VertexSlots> perInstance{};
        if (input) {
            for (const LayoutElement& element : input->elements) {
                if (element.slot >= VertexSlots) continue;
                const auto used = std::find_if(vs->code->inputs.begin(), vs->code->inputs.end(), [&element](const Dxbc::SigElement& e) { return e.systemValue == 0 && e.reg < Dxbc::MaxSlots && e.SameSemantic({element.semantic, element.index}); });
                if (used == vs->code->inputs.end()) continue;
                WGPUVertexAttribute attribute = WGPU_VERTEX_ATTRIBUTE_INIT;
                attribute.format = VertexFormatOf(element.format);
                attribute.offset = element.offset;
                attribute.shaderLocation = used->reg;
                attributes[element.slot].push_back(attribute);
                perInstance[element.slot] = element.perInstance;
                link.attributes[used->reg] = VertexClassOf(element.format);
            }
        }
        std::array<WGPUVertexBufferLayout, VertexSlots> buffers{};
        std::size_t bufferCount = 0;
        for (std::size_t slot = 0; slot < VertexSlots; ++slot) {
            buffers[slot] = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
            if (attributes[slot].empty()) continue;
            buffers[slot].stepMode = perInstance[slot] ? WGPUVertexStepMode_Instance : WGPUVertexStepMode_Vertex;
            buffers[slot].arrayStride = state_.strides[slot];
            buffers[slot].attributeCount = attributes[slot].size();
            buffers[slot].attributes = attributes[slot].data();
            bufferCount = slot + 1;
        }

        auto note = std::make_unique<ErrorNote>();
        std::string error;
        note->vertex = Dxbc::EmitVertex(*vs->code, link, vsBindings, error);
        if (note->vertex.empty()) {
            Log("a vertex shader can't be translated: " + error);
            cached.failed = true;
            return nullptr;
        }
        const bool anyTarget = std::any_of(passFormats_.begin(), passFormats_.end(), [](WGPUTextureFormat f) { return f != WGPUTextureFormat_Undefined; });
        if (ps) {
            note->pixel = Dxbc::EmitPixel(*ps->code, psBindings, error);
            if (note->pixel.empty()) {
                Log("a pixel shader can't be translated: " + error);
                cached.failed = true;
                return nullptr;
            }
        } else if (anyTarget) {
            note->pixel = "@fragment fn fs_main() {}\n";
        }

        Hash vertexKey;
        vertexKey.Add(vs->id);
        vertexKey.Add(ps ? ps->id : 0);
        vertexKey.Add(link.attributes);
        vertexKey.Add(vsBindings);
        Hash pixelKey;
        pixelKey.Add(ps ? ps->id : 0);
        pixelKey.Add(psBindings);
        pixelKey.Add(std::uint8_t{1});

        wgpuDevicePushErrorScope(device_->gpu, WGPUErrorFilter_Validation);
        WGPURenderPipelineDescriptor descriptor = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
        descriptor.layout = layout.pipeline;
        descriptor.vertex.module = ModuleFor(vertexKey.value, note->vertex);
        descriptor.vertex.entryPoint = Text("vs_main");
        descriptor.vertex.bufferCount = bufferCount;
        descriptor.vertex.buffers = buffers.data();

        const D3D11_RASTERIZER_DESC raster = state_.raster ? state_.raster->description_ : D3D11_RASTERIZER_DESC{D3D11_FILL_SOLID, D3D11_CULL_BACK, FALSE, 0, 0, 0, TRUE, FALSE, FALSE, FALSE};
        descriptor.primitive.topology = TopologyOf(state_.topology);
        descriptor.primitive.stripIndexFormat = stripFormat;
        descriptor.primitive.frontFace = raster.FrontCounterClockwise ? WGPUFrontFace_CCW : WGPUFrontFace_CW;
        descriptor.primitive.cullMode = raster.CullMode == D3D11_CULL_FRONT ? WGPUCullMode_Front : raster.CullMode == D3D11_CULL_BACK ? WGPUCullMode_Back : WGPUCullMode_None;
        descriptor.primitive.unclippedDepth = !raster.DepthClipEnable && device_->features.depthClipControl;

        WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
        if (passDepthFormat_ != WGPUTextureFormat_Undefined) {
            const D3D11_DEPTH_STENCIL_DESC d = state_.depthStencil ? state_.depthStencil->description_ : D3D11_DEPTH_STENCIL_DESC{TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS, FALSE, 0xff, 0xff, {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS}, {D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_STENCIL_OP_KEEP, D3D11_COMPARISON_ALWAYS}};
            depth.format = passDepthFormat_;
            depth.depthWriteEnabled = d.DepthEnable && d.DepthWriteMask == D3D11_DEPTH_WRITE_MASK_ALL && !passReadOnlyDepth_ ? WGPUOptionalBool_True : WGPUOptionalBool_False;
            depth.depthCompare = d.DepthEnable ? CompareOf(d.DepthFunc) : WGPUCompareFunction_Always;
            const bool stencil = d.StencilEnable && passDepthFormat_ == WGPUTextureFormat_Depth24PlusStencil8;
            depth.stencilFront = stencil ? FaceOf(d.FrontFace) : WGPUStencilFaceState{WGPUCompareFunction_Always, WGPUStencilOperation_Keep, WGPUStencilOperation_Keep, WGPUStencilOperation_Keep};
            depth.stencilBack = stencil ? FaceOf(d.BackFace) : depth.stencilFront;
            depth.stencilReadMask = stencil ? d.StencilReadMask : 0xff;
            depth.stencilWriteMask = stencil && !passReadOnlyStencil_ ? d.StencilWriteMask : 0;
            const bool triangles = state_.topology == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST || state_.topology == D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP;
            if (triangles) {
                depth.depthBias = raster.DepthBias;
                depth.depthBiasSlopeScale = raster.SlopeScaledDepthBias;
                depth.depthBiasClamp = raster.DepthBiasClamp;
            }
            descriptor.depthStencil = &depth;
        }

        const D3D11_BLEND_DESC* blend = state_.blend ? &state_.blend->description_ : nullptr;
        descriptor.multisample.count = passSamples_;
        descriptor.multisample.mask = state_.sampleMask;
        descriptor.multisample.alphaToCoverageEnabled = blend && blend->AlphaToCoverageEnable && passSamples_ > 1;

        std::array<WGPUColorTargetState, TargetSlots> targets{};
        std::array<WGPUBlendState, TargetSlots> blends{};
        std::size_t targetCount = 0;
        for (std::size_t k = 0; k < TargetSlots; ++k) {
            targets[k] = WGPU_COLOR_TARGET_STATE_INIT;
            targets[k].format = passFormats_[k];
            if (passFormats_[k] == WGPUTextureFormat_Undefined) continue;
            targetCount = k + 1;
            const bool written = ps && std::any_of(ps->code->outputs.begin(), ps->code->outputs.end(), [k](const Dxbc::SigElement& e) { return e.index == k && e.reg != 0xffffffffu && (e.name == "SV_Target" || e.name == "SV_TARGET"); });
            const D3D11_RENDER_TARGET_BLEND_DESC& rt = blend ? blend->RenderTarget[blend->IndependentBlendEnable ? k : 0] : D3D11_RENDER_TARGET_BLEND_DESC{FALSE, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
            targets[k].writeMask = written ? static_cast<WGPUColorWriteMask>(rt.RenderTargetWriteMask & 0xf) : WGPUColorWriteMask_None;
            if (written && rt.BlendEnable && Blendable(passFormats_[k], device_->features.float32Blendable)) {
                blends[k].color = ComponentOf(rt.SrcBlend, rt.DestBlend, rt.BlendOp);
                blends[k].alpha = ComponentOf(rt.SrcBlendAlpha, rt.DestBlendAlpha, rt.BlendOpAlpha);
                targets[k].blend = &blends[k];
            }
        }
        WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
        if (!note->pixel.empty()) {
            fragment.module = ModuleFor(ps ? pixelKey.value : EmptyPixelModule, note->pixel);
            fragment.entryPoint = Text("fs_main");
            fragment.targetCount = targetCount;
            fragment.targets = targets.data();
            descriptor.fragment = &fragment;
        }
        note->what = std::format("a pipeline of vertex shader {} and pixel shader {}", vs->id, ps ? ps->id : 0);
        if (!passSteady_) {
            cached.object = wgpuDeviceCreateRenderPipeline(device_->gpu, &descriptor);
            WGPUPopErrorScopeCallbackInfo callback = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
            callback.mode = WGPUCallbackMode_AllowSpontaneous;
            callback.callback = OnScopeClosed;
            callback.userdata1 = note.release();
            wgpuDevicePopErrorScope(device_->gpu, callback);
            return static_cast<WGPURenderPipeline>(cached.object);
        }
        auto pending = std::make_unique<PendingPipeline>(PendingPipeline{this, hash.value, *note});
        WGPUCreateRenderPipelineAsyncCallbackInfo made = WGPU_CREATE_RENDER_PIPELINE_ASYNC_CALLBACK_INFO_INIT;
        made.mode = WGPUCallbackMode_AllowSpontaneous;
        made.callback = OnPipelineMade;
        made.userdata1 = pending.release();
        wgpuDeviceCreateRenderPipelineAsync(device_->gpu, &descriptor, made);
        cached.pending = true;
        // The scope covers the shader modules; the pipeline's own errors come with its callback.
        WGPUPopErrorScopeCallbackInfo callback = WGPU_POP_ERROR_SCOPE_CALLBACK_INFO_INIT;
        callback.mode = WGPUCallbackMode_AllowSpontaneous;
        callback.callback = OnScopeClosed;
        callback.userdata1 = note.release();
        wgpuDevicePopErrorScope(device_->gpu, callback);
        pipelineWorkMs_ += emscripten_get_now() - startedAt;
        return nullptr;
    }

    WGPUTextureView Context::Placeholder(std::uint32_t dimension, Dxbc::Binding binding) {
        const std::uint64_t key = static_cast<std::uint64_t>(dimension) << 8 | static_cast<std::uint64_t>(binding);
        if (const auto found = placeholders_.find(key); found != placeholders_.end()) return found->second;
        WGPUTextureDescriptor descriptor = WGPU_TEXTURE_DESCRIPTOR_INIT;
        descriptor.size = {1, 1, dimension == Dxbc::TextureCube || dimension == Dxbc::TextureCubeArray ? 6u : 1u};
        descriptor.dimension = dimension == Dxbc::Texture3D ? WGPUTextureDimension_3D : WGPUTextureDimension_2D;
        descriptor.format = binding == Dxbc::Binding::Depth ? WGPUTextureFormat_Depth16Unorm : binding == Dxbc::Binding::Stencil || binding == Dxbc::Binding::Uint ? WGPUTextureFormat_R8Uint : binding == Dxbc::Binding::Sint ? WGPUTextureFormat_R8Sint : WGPUTextureFormat_RGBA8Unorm;
        descriptor.usage = WGPUTextureUsage_TextureBinding;
        if (dimension == Dxbc::Texture2DMS) {
            descriptor.sampleCount = 4;
            descriptor.usage |= WGPUTextureUsage_RenderAttachment;
        }
        WGPUTexture texture = wgpuDeviceCreateTexture(device_->gpu, &descriptor);
        placeholderTextures_.push_back(texture);
        WGPUTextureViewDescriptor view = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        view.dimension = ViewDimensionOf(dimension);
        WGPUTextureView made = wgpuTextureCreateView(texture, &view);
        placeholders_.emplace(key, made);
        return made;
    }

    WGPUBuffer Context::PlaceholderBuffer() {
        if (placeholderBuffer_) return placeholderBuffer_;
        WGPUBufferDescriptor descriptor = WGPU_BUFFER_DESCRIPTOR_INIT;
        descriptor.size = 256;
        descriptor.usage = WGPUBufferUsage_Storage;
        placeholderBuffer_ = wgpuDeviceCreateBuffer(device_->gpu, &descriptor);
        return placeholderBuffer_;
    }

    WGPUSampler Context::DefaultSampler(bool comparison) {
        WGPUSampler& made = comparison ? defaultComparison_ : defaultSampler_;
        if (made) return made;
        WGPUSamplerDescriptor descriptor = WGPU_SAMPLER_DESCRIPTOR_INIT;
        descriptor.magFilter = descriptor.minFilter = WGPUFilterMode_Linear;
        descriptor.mipmapFilter = WGPUMipmapFilterMode_Linear;
        descriptor.lodMaxClamp = 1000;
        if (comparison) descriptor.compare = WGPUCompareFunction_LessEqual;
        made = wgpuDeviceCreateSampler(device_->gpu, &descriptor);
        return made;
    }

    void Context::BindConstants(std::uint32_t group, const StageLayout& stage, const StageBindings& bound, Layout& layout) {
        const std::uint32_t constantGroup = group;
        if (stage.constants) {
            if (layout.constantGroupsRing != uniforms_.buffer) {
                for (WGPUBindGroup& made : layout.constantGroups) {
                    if (made) wgpuBindGroupRelease(made);
                    made = nullptr;
                }
                layout.constantGroupsRing = uniforms_.buffer;
            }
            WGPUBindGroup& made = layout.constantGroups[group];
            if (!made) {
                std::vector<WGPUBindGroupEntry> entries;
                for (std::size_t k = 0; k < stage.constantSlots.size(); ++k) {
                    WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
                    entry.binding = stage.constantSlots[k];
                    entry.buffer = uniforms_.buffer;
                    entry.size = stage.constantSizes[k];
                    entries.push_back(entry);
                }
                WGPUBindGroupDescriptor descriptor = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
                descriptor.layout = stage.constants;
                descriptor.entryCount = entries.size();
                descriptor.entries = entries.data();
                made = wgpuDeviceCreateBindGroup(device_->gpu, &descriptor);
            }
            groupOffsets_.clear();
            for (std::size_t k = 0; k < stage.constantSlots.size(); ++k) {
                const std::uint32_t slot = stage.constantSlots[k];
                Buffer* buffer = slot < ConstantSlots ? bound.constants[slot].Get() : nullptr;
                groupOffsets_.push_back(buffer ? static_cast<std::uint32_t>(Place(buffer, stage.constantSizes[k]).offset) : static_cast<std::uint32_t>(uniforms_.Tail()));
            }
            if (passGroups_[constantGroup] != made || passOffsets_[constantGroup] != groupOffsets_) {
                SetBindGroupAt(pass_, constantGroup, made, groupOffsets_.data(), groupOffsets_.size());
                passGroups_[constantGroup] = made;
                passOffsets_[constantGroup] = groupOffsets_;
            }
        } else if (passGroups_[constantGroup] != emptyGroup_) {
            wgpuRenderPassEncoderSetBindGroup(pass_, constantGroup, emptyGroup_, 0, nullptr);
            passGroups_[constantGroup] = emptyGroup_;
            passOffsets_[constantGroup].clear();
        }
    }

    void Context::BindResources(std::uint32_t group, const StageLayout& stage, const StageBindings& bound) {
        const std::uint32_t resourceGroup = group + 2;
        if (!stage.resources) {
            if (passGroups_[resourceGroup] != emptyGroup_) {
                wgpuRenderPassEncoderSetBindGroup(pass_, resourceGroup, emptyGroup_, 0, nullptr);
                passGroups_[resourceGroup] = emptyGroup_;
                passOffsets_[resourceGroup].clear();
            }
            return;
        }

        std::vector<WGPUBindGroupEntry>& entries = groupEntries_;
        std::vector<std::uint32_t>& offsets = groupOffsets_;
        entries.clear();
        offsets.clear();
        Hash key;
        key.Add(stage.resourcesId);
        for (const ViewEntry& slot : stage.views) {
            WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
            entry.binding = Dxbc::TextureBindingBase + slot.slot;
            ShaderResourceView* view = bound.views[slot.slot].Get();
            // What the layout was made for is what the view gave, unless the view couldn't be used, as one the pass draws into.
            const bool drawnInto = view && view->texture && std::any_of(passTargets_.begin(), passTargets_.end(), [view](const ViewTarget& t) { return view->Covers(t); });
            const bool usable = view && !drawnInto && (BufferBinding(slot.binding) ? view->buffer && view->binding == slot.binding : view->texture && view->binding == slot.binding && view->multisampled == (slot.dimension == Dxbc::Texture2DMS));
            if (BufferBinding(slot.binding)) {
                if (usable) {
                    const BufferPlace place = Place(view->buffer.Get());
                    const std::uint64_t bytes = ElementBytes(slot.binding);
                    const std::uint64_t first = static_cast<std::uint64_t>(view->description_.Buffer.FirstElement) * bytes;
                    entry.buffer = place.buffer;
                    entry.offset = stage.dynamicBuffers ? first : place.offset + first;
                    entry.size = std::max<std::uint64_t>(static_cast<std::uint64_t>(view->description_.Buffer.NumElements) * bytes, 4);
                    key.Add(view->id);
                    key.Add(place.buffer);
                    if (stage.dynamicBuffers)
                        offsets.push_back(static_cast<std::uint32_t>(place.offset));
                    else
                        key.Add(place.offset);
                } else {
                    entry.buffer = PlaceholderBuffer();
                    key.Add(std::uint64_t{0});
                    if (stage.dynamicBuffers) offsets.push_back(0);
                }
            } else {
                entry.textureView = usable ? view->View() : Placeholder(slot.dimension, slot.binding);
                key.Add(usable ? view->id : 0);
            }
            entries.push_back(entry);
        }
        for (const SamplerEntry& slot : stage.samplers) {
            WGPUBindGroupEntry entry = WGPU_BIND_GROUP_ENTRY_INIT;
            entry.binding = Dxbc::SamplerBindingBase + slot.slot;
            SamplerState* sampler = bound.samplers[slot.slot].Get();
            if (sampler && sampler->Comparison() != slot.comparison) sampler = nullptr;
            entry.sampler = sampler ? sampler->Get(slot.nearest) : DefaultSampler(slot.comparison);
            key.Add(sampler ? sampler->id : 0);
            entries.push_back(entry);
        }
        Cached& cached = groups_[key.value];
        cached.usedAt = now_;
        if (!cached.object) {
            WGPUBindGroupDescriptor descriptor = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
            descriptor.layout = stage.resources;
            descriptor.entryCount = entries.size();
            descriptor.entries = entries.data();
            cached.object = wgpuDeviceCreateBindGroup(device_->gpu, &descriptor);
        }
        auto* made = static_cast<WGPUBindGroup>(cached.object);
        if (passGroups_[resourceGroup] != made || passOffsets_[resourceGroup] != offsets) {
            SetBindGroupAt(pass_, resourceGroup, made, offsets.data(), offsets.size());
            passGroups_[resourceGroup] = made;
            passOffsets_[resourceGroup] = offsets;
        }
    }

    void Context::Purge() {
        // The last draw's layout and pipeline may go, and what's kept is marked used by the draws to come.
        ForgetDrawState();
        drawLayout_ = nullptr;
        drawPipeline_ = nullptr;
        const auto stale = [this](std::unordered_map<std::uint64_t, Cached>& cache, double seconds, auto release) {
            std::erase_if(cache, [&](auto& entry) {
                if (entry.second.pending || now_ - entry.second.usedAt < seconds) return false;
                if (entry.second.object) release(entry.second.object);
                return true;
            });
        };
        stale(groups_, GroupsKeptSeconds, [](void* object) { wgpuBindGroupRelease(static_cast<WGPUBindGroup>(object)); });
        stale(pipelines_, PipelinesKeptSeconds, [](void* object) { wgpuRenderPipelineRelease(static_cast<WGPURenderPipeline>(object)); });
        stale(modules_, PipelinesKeptSeconds, [](void* object) { wgpuShaderModuleRelease(static_cast<WGPUShaderModule>(object)); });
        std::erase_if(layouts_, [this](auto& entry) {
            Layout& layout = *entry.second;
            if (now_ - layout.usedAt < PipelinesKeptSeconds) return false;
            for (WGPUBindGroup group : layout.constantGroups)
                if (group) wgpuBindGroupRelease(group);
            for (WGPUBindGroupLayout made : {layout.vertex.constants, layout.vertex.resources, layout.pixel.constants, layout.pixel.resources})
                if (made) wgpuBindGroupLayoutRelease(made);
            wgpuPipelineLayoutRelease(layout.pipeline);
            return true;
        });
    }

    bool Context::PrepareDraw(const DrawReach& reach) {
        VertexShader* vs = state_.vertexShader.Get();
        if (!vs) return false;
        PixelShader* ps = state_.pixelShader.Get();
        const bool indexed = reach.indexed;
        if (indexed != drawIndexed_) {
            drawIndexed_ = indexed;
            pipelineDirty_ = inputsDirty_ = true;
        }

        // Clears owed on what this draw reads land first, and what it reads from the rings fits in this submission.
        if (inputsDirty_) {
            std::uint64_t uniformBytes = 0, dataBytes = 0;
            const auto measure = [&] {
                uniformBytes = dataBytes = 0;
                const auto needs = [&](Buffer* buffer) {
                    if (!buffer || !buffer->Ringed() || buffer->ringSubmission == submission_) return;
                    const std::uint64_t bytes = buffer->shadow.size() + RingAlign;
                    ((buffer->description_.BindFlags & D3D11_BIND_CONSTANT_BUFFER) ? uniformBytes : dataBytes) += bytes;
                };
                // Only the slots the shaders read.
                for (const auto& [code, stage] : {std::pair{vs->code.get(), &state_.vertex}, std::pair{ps ? ps->code.get() : nullptr, &state_.pixel}}) {
                    if (!code) continue;
                    for (const auto& [slot, size] : code->constantBuffers)
                        if (slot < ConstantSlots) needs(stage->constants[slot].Get());
                    for (const auto& [slot, use] : code->resources) {
                        const ShaderResourceView* view = slot < ViewSlots ? stage->views[slot].Get() : nullptr;
                        if (!view) continue;
                        needs(view->buffer.Get());
                        if (view->texture && !clears_.empty()) FlushClears(view->texture.Get());
                        if (view->texture) Used(view->texture.Get());
                    }
                }
                for (const auto& buffer : state_.vertexBuffers)
                    needs(buffer.Get());
                if (indexed) needs(state_.indexBuffer.Get());
                return uniforms_.used + uniformBytes <= uniforms_.capacity && data_.used + dataBytes <= data_.capacity;
            };
            if (!measure()) {
                Submit();
                EnsureRing(uniforms_, uniformBytes);
                EnsureRing(data_, dataBytes);
                // Marks the textures it reads as used in the new submission.
                measure();
            }
            inputsDirty_ = false;
        }

        if (!EnsurePass()) return false;
        if (pipelineDirty_ || bindingsDirty_) {
            const auto vsBindings = BindingsFor(*vs->code, state_.vertex);
            const auto psBindings = ps ? BindingsFor(*ps->code, state_.pixel) : std::array<Dxbc::Binding, Dxbc::MaxSlots>{};
            if (pipelineDirty_ || !drawLayout_ || vsBindings != drawVsBindings_ || psBindings != drawPsBindings_) {
                Layout* layout = LayoutFor(vs->code.get(), vs->id, ps ? ps->code.get() : nullptr, ps ? ps->id : 0, vsBindings, psBindings);
                WGPURenderPipeline pipeline = PipelineFor(*layout, indexed, vsBindings, psBindings);
                if (!pipeline) return false;
                if (layout != drawLayout_) constantsDirty_ = resourcesDirty_ = {true, true};
                drawLayout_ = layout;
                drawPipeline_ = pipeline;
                drawVsBindings_ = vsBindings;
                drawPsBindings_ = psBindings;
                pipelineDirty_ = false;
            }
            bindingsDirty_ = false;
        }
        if (drawPipeline_ != passPipeline_) {
            wgpuRenderPassEncoderSetPipeline(pass_, drawPipeline_);
            passPipeline_ = drawPipeline_;
        }
        for (std::uint32_t stage = 0; stage < 2; ++stage) {
            const StageLayout& layout = stage == 0 ? drawLayout_->vertex : drawLayout_->pixel;
            const StageBindings& bound = stage == 0 ? state_.vertex : state_.pixel;
            if (constantsDirty_[stage]) BindConstants(stage, layout, bound, *drawLayout_);
            if (resourcesDirty_[stage]) BindResources(stage, layout, bound);
            constantsDirty_[stage] = resourcesDirty_[stage] = false;
        }

        if (state_.layout) {
            for (std::uint32_t used = state_.layout->slots & ((1u << VertexSlots) - 1); used; used &= used - 1) {
                const auto slot = static_cast<std::size_t>(std::countr_zero(used));
                Buffer* buffer = state_.vertexBuffers[slot].Get();
                const bool perInstance = state_.layout->perInstanceSlots & (1u << slot);
                BufferPlace place = buffer ? Place(buffer, buffer->Ringed() ? VertexBytesRead(slot, perInstance, reach) : UINT64_MAX) : BufferPlace{PlaceholderBuffer(), 0};
                if (buffer) place.offset += state_.offsets[slot];
                if (place.buffer != passVertexBuffers_[slot].buffer || place.offset != passVertexBuffers_[slot].offset) {
                    wgpuRenderPassEncoderSetVertexBuffer(pass_, static_cast<std::uint32_t>(slot), place.buffer, place.offset, WGPU_WHOLE_SIZE);
                    passVertexBuffers_[slot] = place;
                }
            }
        }
        if (indexed) {
            Buffer* buffer = state_.indexBuffer.Get();
            if (!buffer) return false;
            BufferPlace place = Place(buffer);
            place.offset += state_.indexOffset;
            const WGPUIndexFormat format = state_.indexFormat == DXGI_FORMAT_R32_UINT ? WGPUIndexFormat_Uint32 : WGPUIndexFormat_Uint16;
            if (place.buffer != passIndexBuffer_.buffer || place.offset != passIndexBuffer_.offset || format != passIndexFormat_) {
                wgpuRenderPassEncoderSetIndexBuffer(pass_, place.buffer, format, place.offset, WGPU_WHOLE_SIZE);
                passIndexBuffer_ = place;
                passIndexFormat_ = format;
            }
        }

        if (viewportDirty_) {
            const D3D11_VIEWPORT v = state_.viewportSet ? state_.viewport : D3D11_VIEWPORT{0, 0, static_cast<float>(passWidth_), static_cast<float>(passHeight_), 0, 1};
            wgpuRenderPassEncoderSetViewport(pass_, v.TopLeftX, v.TopLeftY, std::max(v.Width, 0.0f), std::max(v.Height, 0.0f), std::clamp(v.MinDepth, 0.0f, 1.0f), std::clamp(v.MaxDepth, 0.0f, 1.0f));
            viewportDirty_ = false;
        }
        if (scissorDirty_) {
            const bool scissor = state_.raster && state_.raster->description_.ScissorEnable && state_.scissorSet;
            const LONG left = scissor ? std::clamp<LONG>(state_.scissor.left, 0, static_cast<LONG>(passWidth_)) : 0;
            const LONG top = scissor ? std::clamp<LONG>(state_.scissor.top, 0, static_cast<LONG>(passHeight_)) : 0;
            const LONG right = scissor ? std::clamp<LONG>(state_.scissor.right, left, static_cast<LONG>(passWidth_)) : static_cast<LONG>(passWidth_);
            const LONG bottom = scissor ? std::clamp<LONG>(state_.scissor.bottom, top, static_cast<LONG>(passHeight_)) : static_cast<LONG>(passHeight_);
            wgpuRenderPassEncoderSetScissorRect(pass_, static_cast<std::uint32_t>(left), static_cast<std::uint32_t>(top), static_cast<std::uint32_t>(right - left), static_cast<std::uint32_t>(bottom - top));
            scissorDirty_ = false;
        }
        if (blendFactorDirty_) {
            const WGPUColor factor{state_.blendFactor[0], state_.blendFactor[1], state_.blendFactor[2], state_.blendFactor[3]};
            wgpuRenderPassEncoderSetBlendConstant(pass_, &factor);
            blendFactorDirty_ = false;
        }
        if (stencilRefDirty_) {
            wgpuRenderPassEncoderSetStencilReference(pass_, state_.stencilRef);
            stencilRefDirty_ = false;
        }

        if (activeQuery_ && occlusionSet_ && !occlusionOpen_ && occlusionOwners_.size() < OcclusionQueries) {
            wgpuRenderPassEncoderBeginOcclusionQuery(pass_, static_cast<std::uint32_t>(occlusionOwners_.size()));
            occlusionOwners_.emplace_back(activeQuery_, activeQuery_->generation);
            ++activeQuery_->owed;
            occlusionOpen_ = true;
        }
        return true;
    }

    std::uint64_t Context::VertexBytesRead(std::size_t slot, bool perInstance, const DrawReach& reach) const {
        const std::uint64_t stride = state_.strides[slot];
        if (!stride) return UINT64_MAX;
        std::uint64_t count = perInstance ? reach.instanceEnd : reach.end;
        if (reach.indexed && !perInstance) {
            const Buffer* indices = state_.indexBuffer.Get();
            if (!indices) return UINT64_MAX;
            const bool wide = state_.indexFormat == DXGI_FORMAT_R32_UINT;
            const std::vector<std::uint32_t>& highs = indices->indexHighs[wide];
            const std::uint64_t end = state_.indexOffset / (wide ? 4 : 2) + reach.end;
            if (highs.empty() || !end) return UINT64_MAX;
            const std::int64_t last = reach.baseVertex + highs[std::min<std::uint64_t>((end - 1) / Buffer::IndexRun, highs.size() - 1)];
            count = static_cast<std::uint64_t>(std::max<std::int64_t>(last + 1, 0));
        }
        return state_.offsets[slot] + count * stride;
    }

    void Context::Draw(UINT vertexCount, UINT startVertex) {
        if (PrepareDraw({false, std::uint64_t{startVertex} + vertexCount})) wgpuRenderPassEncoderDraw(pass_, vertexCount, 1, startVertex, 0);
    }

    void Context::DrawInstanced(UINT vertexCount, UINT instanceCount, UINT startVertex, UINT startInstance) {
        if (PrepareDraw({false, std::uint64_t{startVertex} + vertexCount, 0, std::uint64_t{startInstance} + instanceCount})) wgpuRenderPassEncoderDraw(pass_, vertexCount, instanceCount, startVertex, startInstance);
    }

    void Context::DrawIndexed(UINT indexCount, UINT startIndex, INT baseVertex) {
        if (PrepareDraw({true, std::uint64_t{startIndex} + indexCount, baseVertex})) wgpuRenderPassEncoderDrawIndexed(pass_, indexCount, 1, startIndex, baseVertex, 0);
    }

    void Context::DrawIndexedInstanced(UINT indexCount, UINT instanceCount, UINT startIndex, INT baseVertex, UINT startInstance) {
        if (PrepareDraw({true, std::uint64_t{startIndex} + indexCount, baseVertex, std::uint64_t{startInstance} + instanceCount})) wgpuRenderPassEncoderDrawIndexed(pass_, indexCount, instanceCount, startIndex, baseVertex, startInstance);
    }
} // namespace D3D11Web
