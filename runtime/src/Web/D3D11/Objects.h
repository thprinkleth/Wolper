#pragma once

// The objects behind the Direct3D 11 interfaces. Any thread creates and lets go of them; their WebGPU objects are made
// and released on the main thread only, as WebGPU's objects live in the page's JavaScript.

#include <webgpu/webgpu.h>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "d3d11_1.h"
#include "d3dcompiler.h"
#include "wrl/client.h"
#include "src/Web/D3D11/Dxbc.h"
#include "src/Web/D3D11/Formats.h"

namespace D3D11Web {
    using Microsoft::WRL::ComPtr;

    class Device;
    class Context;

    bool OnMainThread();
    std::uint64_t NextObjectId();
    void Log(const std::string& text);

    template<class Self, class... Interfaces>
    HRESULT QueryAs(Self* self, REFIID id, void** out) {
        if (!out) return E_POINTER;
        *out = nullptr;
        const bool found = ((id == __uuidof(Interfaces) ? (*out = static_cast<Interfaces*>(self), true) : false) || ...);
        if (!found) return E_NOINTERFACE;
        self->AddRef();
        return S_OK;
    }

    // Reference counting and the device every child names.
    template<class Interface>
    class Child : public Interface {
    public:
        explicit Child(Device* device) : device_(device) {}

        ULONG AddRef() override {
            return ++references_;
        }

        ULONG Release() override {
            const ULONG left = --references_;
            if (!left) delete this;
            return left;
        }

        void GetDevice(ID3D11Device** device) override;

        const std::uint64_t id = NextObjectId();

    protected:
        Device* device_;

    private:
        std::atomic<ULONG> references_{1};
    };

    class Blob final : public ID3D10Blob {
    public:
        explicit Blob(std::vector<std::uint8_t> bytes) : bytes_(std::move(bytes)) {}
        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<Blob, ID3D10Blob, IUnknown>(this, id, out);
        }
        ULONG AddRef() override {
            return ++references_;
        }
        ULONG Release() override {
            const ULONG left = --references_;
            if (!left) delete this;
            return left;
        }
        LPVOID GetBufferPointer() override {
            return bytes_.data();
        }
        SIZE_T GetBufferSize() override {
            return bytes_.size();
        }

    private:
        std::vector<std::uint8_t> bytes_;
        std::atomic<ULONG> references_{1};
    };

    // Where a buffer's contents are for this submission: its own buffer, or a region of a ring the context fills.
    struct BufferPlace {
        WGPUBuffer buffer = nullptr;
        std::uint64_t offset = 0;
    };

    class Buffer final : public Child<ID3D11Buffer> {
    public:
        Buffer(Device* device, const D3D11_BUFFER_DESC& description, const void* data);
        ~Buffer() override;
        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<Buffer, ID3D11Buffer, ID3D11Resource, ID3D11DeviceChild, IUnknown>(this, id, out);
        }
        void GetType(D3D11_RESOURCE_DIMENSION* dimension) override {
            *dimension = D3D11_RESOURCE_DIMENSION_BUFFER;
        }
        void GetDesc(D3D11_BUFFER_DESC* description) override {
            *description = description_;
        }

        // Constant and dynamic buffers live in the context's rings, rewritten from `shadow` in each submission that reads them.
        bool Ringed() const {
            return (description_.BindFlags & D3D11_BIND_CONSTANT_BUFFER) || description_.Usage == D3D11_USAGE_DYNAMIC;
        }
        // Main thread. Makes its own buffer with its first contents.
        WGPUBuffer Own();
        // Notes `indexHighs` from `shadow`.
        void NoteIndices();

        static constexpr std::uint32_t IndexRun = 64;

        D3D11_BUFFER_DESC description_;
        std::vector<std::uint8_t> shadow;
        // An index buffer's largest index among its first IndexRun indices, its first 2 IndexRun, and so on, read as
        // 16-bit and as 32-bit indices: how far into a vertex buffer its draws read. Empty while not known.
        std::array<std::vector<std::uint32_t>, 2> indexHighs;
        // Main thread.
        WGPUBuffer own = nullptr;
        std::uint64_t ringSubmission = 0;
        BufferPlace ring;
        std::uint64_t ringCopied = 0; // How much of `shadow` is in `ring` so far: draws may read only its start.
        std::uint64_t usedInSubmission = 0;
        std::uint64_t version = 1; // Counts writes of its contents.
        // A constant buffer's home in the constant ring, which keeps its contents from one submission to the next.
        std::uint64_t home = 0;
        std::uint64_t homeGeneration = 0;
        std::uint64_t homeVersion = 0;
        std::uint64_t homeReadInSubmission = 0;
    };

    class Texture final : public Child<ID3D11Texture2D> {
    public:
        Texture(Device* device, const D3D11_TEXTURE2D_DESC& description, const FormatInfo& format, const D3D11_SUBRESOURCE_DATA* data);
        ~Texture() override;
        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<Texture, ID3D11Texture2D, ID3D11Resource, ID3D11DeviceChild, IUnknown>(this, id, out);
        }
        void GetType(D3D11_RESOURCE_DIMENSION* dimension) override {
            *dimension = D3D11_RESOURCE_DIMENSION_TEXTURE2D;
        }
        void GetDesc(D3D11_TEXTURE2D_DESC* description) override {
            *description = description_;
        }

        // Main thread. Makes the texture and writes its first contents.
        WGPUTexture Get();
        // A view of one mip and slice, kept for the texture's life. Main thread.
        WGPUTextureView SubresourceView(WGPUTextureFormat format, WGPUTextureAspect aspect, std::uint32_t mip, std::uint32_t slice);
        void Write(std::uint32_t subresource, const D3D11_BOX* box, const void* data, std::uint32_t rowPitch);
        std::uint32_t Subresources() const {
            return description_.MipLevels * description_.ArraySize;
        }

        D3D11_TEXTURE2D_DESC description_;
        FormatInfo format;
        std::uint64_t usedInSubmission = 0;
        // The frame it was last drawn to as a pass target, and the one before (Context::BeginPass).
        std::uint64_t drawnFrame = 0;
        std::uint64_t drawnBefore = 0;

    private:
        struct Initial {
            std::vector<std::uint8_t> bytes;
            std::uint32_t pitch = 0;
        };

        WGPUTexture texture_ = nullptr;
        std::vector<Initial> initial_;
        std::unordered_map<std::uint64_t, WGPUTextureView> views_;
    };

    struct ViewTarget {
        Texture* texture = nullptr;
        std::uint32_t mip = 0;
        std::uint32_t slice = 0;
    };

    class ShaderResourceView final : public Child<ID3D11ShaderResourceView> {
    public:
        ShaderResourceView(Device* device, ID3D11Resource* resource, const D3D11_SHADER_RESOURCE_VIEW_DESC& description);
        ~ShaderResourceView() override;
        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<ShaderResourceView, ID3D11ShaderResourceView, ID3D11View, ID3D11DeviceChild, IUnknown>(this, id, out);
        }
        void GetResource(ID3D11Resource** resource) override;
        void GetDesc(D3D11_SHADER_RESOURCE_VIEW_DESC* description) override {
            *description = description_;
        }

        // Main thread.
        WGPUTextureView View();
        bool Covers(const ViewTarget& target) const;

        D3D11_SHADER_RESOURCE_VIEW_DESC description_;
        ComPtr<Texture> texture;
        ComPtr<Buffer> buffer;
        Dxbc::Binding binding = Dxbc::Binding::Float;
        WGPUTextureViewDimension dimension = WGPUTextureViewDimension_2D;
        bool multisampled = false;
        bool shownByImGui = false;

    private:
        WGPUTextureView view_ = nullptr;
        ViewFormat format_;
        std::uint32_t firstMip_ = 0;
        std::uint32_t mips_ = 1;
        std::uint32_t firstSlice_ = 0;
        std::uint32_t slices_ = 1;
    };

    class RenderTargetView final : public Child<ID3D11RenderTargetView> {
    public:
        RenderTargetView(Device* device, Texture* texture, const D3D11_RENDER_TARGET_VIEW_DESC& description);
        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<RenderTargetView, ID3D11RenderTargetView, ID3D11View, ID3D11DeviceChild, IUnknown>(this, id, out);
        }
        void GetResource(ID3D11Resource** resource) override;
        void GetDesc(D3D11_RENDER_TARGET_VIEW_DESC* description) override {
            *description = description_;
        }
        WGPUTextureView View() {
            return target.texture->SubresourceView(format, WGPUTextureAspect_All, target.mip, target.slice);
        }

        D3D11_RENDER_TARGET_VIEW_DESC description_;
        ComPtr<Texture> owner;
        ViewTarget target;
        WGPUTextureFormat format = WGPUTextureFormat_Undefined;
    };

    class DepthStencilView final : public Child<ID3D11DepthStencilView> {
    public:
        DepthStencilView(Device* device, Texture* texture, const D3D11_DEPTH_STENCIL_VIEW_DESC& description);
        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<DepthStencilView, ID3D11DepthStencilView, ID3D11View, ID3D11DeviceChild, IUnknown>(this, id, out);
        }
        void GetResource(ID3D11Resource** resource) override;
        void GetDesc(D3D11_DEPTH_STENCIL_VIEW_DESC* description) override {
            *description = description_;
        }
        WGPUTextureView View() {
            return target.texture->SubresourceView(format, WGPUTextureAspect_All, target.mip, target.slice);
        }

        D3D11_DEPTH_STENCIL_VIEW_DESC description_;
        ComPtr<Texture> owner;
        ViewTarget target;
        WGPUTextureFormat format = WGPUTextureFormat_Undefined;
        bool hasStencil = false;
        bool readOnlyDepth = false;
        bool readOnlyStencil = false;
    };

    class SamplerState final : public Child<ID3D11SamplerState> {
    public:
        SamplerState(Device* device, const D3D11_SAMPLER_DESC& description) : Child(device), description_(description) {}
        ~SamplerState() override;
        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<SamplerState, ID3D11SamplerState, ID3D11DeviceChild, IUnknown>(this, id, out);
        }
        void GetDesc(D3D11_SAMPLER_DESC* description) override {
            *description = description_;
        }
        // Main thread. `nearest` gives the same sampler without filtering, for a texture WebGPU can't filter.
        WGPUSampler Get(bool nearest);
        bool Comparison() const {
            return (description_.Filter & 0x80) != 0;
        }

        D3D11_SAMPLER_DESC description_;

    private:
        WGPUSampler sampler_ = nullptr;
        WGPUSampler nearest_ = nullptr;
    };

    template<class Interface, class Description>
    class State final : public Child<Interface> {
    public:
        State(Device* device, const Description& description) : Child<Interface>(device), description_(description) {}
        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<State, Interface, ID3D11DeviceChild, IUnknown>(this, id, out);
        }
        void GetDesc(Description* description) override {
            *description = description_;
        }

        Description description_;
    };

    using BlendState = State<ID3D11BlendState, D3D11_BLEND_DESC>;
    using DepthStencilState = State<ID3D11DepthStencilState, D3D11_DEPTH_STENCIL_DESC>;
    using RasterizerState = State<ID3D11RasterizerState, D3D11_RASTERIZER_DESC>;

    struct LayoutElement {
        std::string semantic;
        std::uint32_t index = 0;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        std::uint32_t slot = 0;
        std::uint32_t offset = 0;
        bool perInstance = false;
    };

    class InputLayout final : public Child<ID3D11InputLayout> {
    public:
        InputLayout(Device* device, std::vector<LayoutElement> elements) : Child(device), elements(std::move(elements)) {
            for (const LayoutElement& element : this->elements) {
                if (element.slot >= 32) continue;
                slots |= 1u << element.slot;
                if (element.perInstance) perInstanceSlots |= 1u << element.slot;
            }
        }
        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<InputLayout, ID3D11InputLayout, ID3D11DeviceChild, IUnknown>(this, id, out);
        }

        std::vector<LayoutElement> elements;
        std::uint32_t slots = 0; // Bit per vertex buffer slot it reads, and those read per instance.
        std::uint32_t perInstanceSlots = 0;
    };

    template<class Interface>
    class Shader final : public Child<Interface> {
    public:
        Shader(Device* device, std::shared_ptr<const Dxbc::Shader> code) : Child<Interface>(device), code(std::move(code)) {}
        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<Shader, Interface, ID3D11DeviceChild, IUnknown>(this, id, out);
        }

        std::shared_ptr<const Dxbc::Shader> code;
    };

    using VertexShader = Shader<ID3D11VertexShader>;
    using PixelShader = Shader<ID3D11PixelShader>;
    using GeometryShader = Shader<ID3D11GeometryShader>;

    class Query final : public Child<ID3D11Query> {
    public:
        Query(Device* device, const D3D11_QUERY_DESC& description) : Child(device), description_(description) {}
        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<Query, ID3D11Query, ID3D11Asynchronous, ID3D11DeviceChild, IUnknown>(this, id, out);
        }
        UINT GetDataSize() override;
        void GetDesc(D3D11_QUERY_DESC* description) override {
            *description = description_;
        }

        D3D11_QUERY_DESC description_;
        // Main thread: the WebGPU occlusion queries it took, their answers still owed, and the samples counted. A new
        // Begin drops what an earlier one still owes, as Direct3D does.
        std::uint32_t owed = 0;
        std::uint64_t samples = 0;
        std::uint64_t generation = 0;
        bool ended = false;
    };

    struct BoundState;

    class ContextState final : public Child<ID3DDeviceContextState> {
    public:
        explicit ContextState(Device* device);
        ~ContextState() override;
        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<ContextState, ID3DDeviceContextState, ID3D11DeviceChild, IUnknown>(this, id, out);
        }

        std::unique_ptr<BoundState> state;
    };

    struct Features {
        bool compressed = false;
        bool float32Filterable = false;
        bool float32Blendable = false;
        bool depthClipControl = false;
        bool unorm16 = false;
        WGPULimits limits{};
    };

    class Device final : public ID3D11Device1 {
    public:
        explicit Device(WGPUDevice device);

        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<Device, ID3D11Device1, ID3D11Device, IUnknown>(this, id, out);
        }
        // Never destroyed: the renderers keep it for the page's life.
        ULONG AddRef() override {
            return 2;
        }
        ULONG Release() override {
            return 1;
        }

        HRESULT CreateBuffer(const D3D11_BUFFER_DESC* description, const D3D11_SUBRESOURCE_DATA* data, ID3D11Buffer** buffer) override;
        HRESULT CreateTexture2D(const D3D11_TEXTURE2D_DESC* description, const D3D11_SUBRESOURCE_DATA* data, ID3D11Texture2D** texture) override;
        HRESULT CreateShaderResourceView(ID3D11Resource* resource, const D3D11_SHADER_RESOURCE_VIEW_DESC* description, ID3D11ShaderResourceView** view) override;
        HRESULT CreateRenderTargetView(ID3D11Resource* resource, const D3D11_RENDER_TARGET_VIEW_DESC* description, ID3D11RenderTargetView** view) override;
        HRESULT CreateDepthStencilView(ID3D11Resource* resource, const D3D11_DEPTH_STENCIL_VIEW_DESC* description, ID3D11DepthStencilView** view) override;
        HRESULT CreateInputLayout(const D3D11_INPUT_ELEMENT_DESC* elements, UINT count, const void* shaderCode, SIZE_T shaderSize, ID3D11InputLayout** layout) override;
        HRESULT CreateVertexShader(const void* code, SIZE_T size, ID3D11ClassLinkage* linkage, ID3D11VertexShader** shader) override;
        HRESULT CreatePixelShader(const void* code, SIZE_T size, ID3D11ClassLinkage* linkage, ID3D11PixelShader** shader) override;
        HRESULT CreateBlendState(const D3D11_BLEND_DESC* description, ID3D11BlendState** state) override;
        HRESULT CreateDepthStencilState(const D3D11_DEPTH_STENCIL_DESC* description, ID3D11DepthStencilState** state) override;
        HRESULT CreateRasterizerState(const D3D11_RASTERIZER_DESC* description, ID3D11RasterizerState** state) override;
        HRESULT CreateSamplerState(const D3D11_SAMPLER_DESC* description, ID3D11SamplerState** state) override;
        HRESULT CreateQuery(const D3D11_QUERY_DESC* description, ID3D11Query** query) override;
        HRESULT CheckFormatSupport(DXGI_FORMAT format, UINT* support) override;
        HRESULT CheckMultisampleQualityLevels(DXGI_FORMAT format, UINT sampleCount, UINT* levels) override;
        HRESULT CheckFeatureSupport(D3D11_FEATURE feature, void* data, UINT size) override;
        D3D_FEATURE_LEVEL GetFeatureLevel() override {
            return D3D_FEATURE_LEVEL_11_0;
        }
        UINT GetCreationFlags() override {
            return 0;
        }
        void GetImmediateContext(ID3D11DeviceContext** context) override;
        HRESULT CreateDeviceContextState(UINT flags, const D3D_FEATURE_LEVEL* levels, UINT levelCount, UINT sdkVersion, REFIID emulatedInterface, D3D_FEATURE_LEVEL* chosen, ID3DDeviceContextState** state) override;

        // Runs `release` on the main thread: now when on it (unless `nextFrame`), else at the start of the next frame.
        void ReleaseOnMain(std::function<void()> release, bool nextFrame = false);
        // Main thread, at the start of a frame.
        void BeginFrame();

        WGPUDevice gpu;
        WGPUQueue queue;
        Features features;
        std::unique_ptr<Context> context;

    private:
        std::mutex releaseLock_;
        std::vector<std::function<void()>> releases_;
    };

    template<class Interface>
    void Child<Interface>::GetDevice(ID3D11Device** device) {
        device_->AddRef();
        *device = device_;
    }
} // namespace D3D11Web
