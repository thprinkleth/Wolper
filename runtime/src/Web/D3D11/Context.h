#pragma once

#include <webgpu/webgpu.h>

#include <array>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "src/Web/D3D11/Objects.h"

namespace D3D11Web {
    inline constexpr std::uint32_t ConstantSlots = 14;
    inline constexpr std::uint32_t ViewSlots = Dxbc::MaxSlots;
    inline constexpr std::uint32_t SamplerSlots = 16;
    inline constexpr std::uint32_t VertexSlots = 8;
    inline constexpr std::uint32_t TargetSlots = 8;

    struct StageBindings {
        std::array<ComPtr<Buffer>, ConstantSlots> constants;
        std::array<ComPtr<ShaderResourceView>, ViewSlots> views;
        std::array<ComPtr<SamplerState>, SamplerSlots> samplers;
    };

    // Everything bound to the immediate context, which a device context state holds while another is active.
    struct BoundState {
        ComPtr<InputLayout> layout;
        D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
        std::array<ComPtr<Buffer>, VertexSlots> vertexBuffers;
        std::array<UINT, VertexSlots> strides{};
        std::array<UINT, VertexSlots> offsets{};
        ComPtr<Buffer> indexBuffer;
        DXGI_FORMAT indexFormat = DXGI_FORMAT_R16_UINT;
        UINT indexOffset = 0;
        ComPtr<VertexShader> vertexShader;
        ComPtr<PixelShader> pixelShader;
        StageBindings vertex;
        StageBindings pixel;
        ComPtr<RasterizerState> raster;
        D3D11_VIEWPORT viewport{};
        bool viewportSet = false;
        D3D11_RECT scissor{};
        bool scissorSet = false;
        std::array<ComPtr<RenderTargetView>, TargetSlots> targets;
        ComPtr<DepthStencilView> depth;
        ComPtr<BlendState> blend;
        std::array<float, 4> blendFactor{1, 1, 1, 1};
        UINT sampleMask = 0xffffffffu;
        ComPtr<DepthStencilState> depthStencil;
        UINT stencilRef = 0;
    };

    class Context final : public ID3D11DeviceContext1 {
    public:
        explicit Context(Device* device);
        ~Context() override;

        HRESULT QueryInterface(REFIID id, void** out) override {
            return QueryAs<Context, ID3D11DeviceContext1, ID3D11DeviceContext, ID3D11DeviceChild, IUnknown>(this, id, out);
        }
        ULONG AddRef() override {
            return 2;
        }
        ULONG Release() override {
            return 1;
        }
        void GetDevice(ID3D11Device** device) override;

        void VSSetConstantBuffers(UINT startSlot, UINT count, ID3D11Buffer* const* buffers) override;
        void PSSetShaderResources(UINT startSlot, UINT count, ID3D11ShaderResourceView* const* views) override;
        void PSSetShader(ID3D11PixelShader* shader, ID3D11ClassInstance* const* instances, UINT instanceCount) override;
        void PSSetSamplers(UINT startSlot, UINT count, ID3D11SamplerState* const* samplers) override;
        void VSSetShader(ID3D11VertexShader* shader, ID3D11ClassInstance* const* instances, UINT instanceCount) override;
        void DrawIndexed(UINT indexCount, UINT startIndex, INT baseVertex) override;
        void Draw(UINT vertexCount, UINT startVertex) override;
        HRESULT Map(ID3D11Resource* resource, UINT subresource, D3D11_MAP type, UINT flags, D3D11_MAPPED_SUBRESOURCE* mapped) override;
        void Unmap(ID3D11Resource* resource, UINT subresource) override;
        void PSSetConstantBuffers(UINT startSlot, UINT count, ID3D11Buffer* const* buffers) override;
        void IASetInputLayout(ID3D11InputLayout* layout) override;
        void IASetVertexBuffers(UINT startSlot, UINT count, ID3D11Buffer* const* buffers, const UINT* strides, const UINT* offsets) override;
        void IASetIndexBuffer(ID3D11Buffer* buffer, DXGI_FORMAT format, UINT offset) override;
        void DrawIndexedInstanced(UINT indexCountPerInstance, UINT instanceCount, UINT startIndex, INT baseVertex, UINT startInstance) override;
        void DrawInstanced(UINT vertexCountPerInstance, UINT instanceCount, UINT startVertex, UINT startInstance) override;
        void GSSetShader(ID3D11GeometryShader* shader, ID3D11ClassInstance* const* instances, UINT instanceCount) override;
        void IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY topology) override;
        void VSSetShaderResources(UINT startSlot, UINT count, ID3D11ShaderResourceView* const* views) override;
        void VSSetSamplers(UINT startSlot, UINT count, ID3D11SamplerState* const* samplers) override;
        void Begin(ID3D11Asynchronous* async) override;
        void End(ID3D11Asynchronous* async) override;
        HRESULT GetData(ID3D11Asynchronous* async, void* data, UINT size, UINT flags) override;
        void OMSetRenderTargets(UINT count, ID3D11RenderTargetView* const* targets, ID3D11DepthStencilView* depth) override;
        void OMSetBlendState(ID3D11BlendState* state, const FLOAT factor[4], UINT sampleMask) override;
        void OMSetDepthStencilState(ID3D11DepthStencilState* state, UINT stencilRef) override;
        void RSSetState(ID3D11RasterizerState* state) override;
        void RSSetViewports(UINT count, const D3D11_VIEWPORT* viewports) override;
        void RSSetScissorRects(UINT count, const D3D11_RECT* rects) override;
        void CopySubresourceRegion(ID3D11Resource* destination, UINT destinationSubresource, UINT x, UINT y, UINT z, ID3D11Resource* source, UINT sourceSubresource, const D3D11_BOX* box) override;
        void CopyResource(ID3D11Resource* destination, ID3D11Resource* source) override;
        void UpdateSubresource(ID3D11Resource* destination, UINT subresource, const D3D11_BOX* box, const void* data, UINT rowPitch, UINT depthPitch) override;
        void ClearRenderTargetView(ID3D11RenderTargetView* target, const FLOAT color[4]) override;
        void ClearDepthStencilView(ID3D11DepthStencilView* target, UINT flags, FLOAT depth, UINT8 stencil) override;
        void ResolveSubresource(ID3D11Resource* destination, UINT destinationSubresource, ID3D11Resource* source, UINT sourceSubresource, DXGI_FORMAT format) override;
        void VSGetConstantBuffers(UINT startSlot, UINT count, ID3D11Buffer** buffers) override;
        void PSGetShaderResources(UINT startSlot, UINT count, ID3D11ShaderResourceView** views) override;
        void PSGetSamplers(UINT startSlot, UINT count, ID3D11SamplerState** samplers) override;
        void OMGetRenderTargets(UINT count, ID3D11RenderTargetView** targets, ID3D11DepthStencilView** depth) override;
        void RSGetState(ID3D11RasterizerState** state) override;
        void RSGetViewports(UINT* count, D3D11_VIEWPORT* viewports) override;
        void ClearState() override;
        void Flush() override;
        void DiscardView(ID3D11View* view) override;
        void SwapDeviceContextState(ID3DDeviceContextState* state, ID3DDeviceContextState** previous) override;

        // Main thread: what was recorded goes to the GPU before ImGui draws the frame. False when the frame recorded nothing.
        bool EndFrame();
        void BeginFrame();
        std::uint64_t DrawsOwed() const {
            return drawsOwed_;
        }
        // Destroys a texture or buffer once what was recorded with it has been submitted.
        void DestroyLater(WGPUTexture texture) {
            destroyAfterSubmit_.push_back(texture);
        }
        void DestroyLater(WGPUBuffer buffer) {
            buffersAfterSubmit_.push_back(buffer);
        }

    private:
        // Rewritten from offset 0 in each submission, then `homeBytes` of homes (see PlaceHome), then a zeroed tail.
        struct Ring {
            WGPUBuffer buffer = nullptr;
            std::uint64_t capacity = 0;
            std::uint64_t used = 0;
            std::vector<std::uint8_t> staging;
            WGPUBufferUsage usage = WGPUBufferUsage_None;
            std::uint64_t homeBytes = 0;
            std::uint64_t homesUsed = 0;
            std::uint64_t homeGeneration = 1;
            bool homesFull = false;
            std::vector<std::pair<std::uint64_t, std::uint64_t>> sends; // Staging to write before this submission, from and to.
            std::uint64_t Tail() const {
                return capacity + homeBytes;
            }
        };

        struct ViewEntry {
            std::uint32_t slot = 0;
            std::uint32_t dimension = 0;
            Dxbc::Binding binding = Dxbc::Binding::Float;
        };

        struct SamplerEntry {
            std::uint32_t slot = 0;
            bool comparison = false;
            bool nearest = false;
        };

        struct StageLayout {
            std::vector<std::uint32_t> constantSlots;
            std::vector<std::uint32_t> constantSizes;
            std::vector<ViewEntry> views;
            std::vector<SamplerEntry> samplers;
            WGPUBindGroupLayout constants = nullptr;
            WGPUBindGroupLayout resources = nullptr;
            std::uint64_t resourcesId = 0;
            // Buffer views take their place in a ring as an offset given with the group, so one group serves every frame.
            bool dynamicBuffers = false;
        };

        struct Layout {
            StageLayout vertex;
            StageLayout pixel;
            std::uint64_t key = 0;
            WGPUPipelineLayout pipeline = nullptr;
            WGPUBindGroup constantGroups[2]{};
            WGPUBuffer constantGroupsRing = nullptr;
            double usedAt = 0;
        };

        struct Cached {
            void* object = nullptr;
            double usedAt = 0;    // Seconds, as `now_`.
            bool pending = false; // A pipeline compiling off the frame.
            bool failed = false;
        };

        // A pipeline compiling in the background, until its callback finds its cache entry again by key.
        struct PendingPipeline;
        static void OnPipelineMade(WGPUCreatePipelineAsyncStatus status, WGPURenderPipeline pipeline, WGPUStringView message, void* userdata, void*);

        struct Clear {
            ComPtr<RenderTargetView> color;
            ComPtr<DepthStencilView> depth;
            std::array<float, 4> value{};
            bool clearDepth = false;
            bool clearStencil = false;
            float depthValue = 1;
            std::uint8_t stencilValue = 0;
        };

        // How far into its vertex buffers a draw reads.
        struct DrawReach {
            bool indexed = false;
            std::uint64_t end = 0; // One past its last vertex, or its last index when indexed.
            std::int64_t baseVertex = 0;
            std::uint64_t instanceEnd = 1;
        };
        bool PrepareDraw(const DrawReach& reach);
        std::uint64_t VertexBytesRead(std::size_t slot, bool perInstance, const DrawReach& reach) const;
        bool EnsurePass();
        void BeginPass(const std::array<RenderTargetView*, TargetSlots>& colors, DepthStencilView* depth);
        void EndPass();
        WGPUCommandEncoder Encoder();
        void Submit();
        void FlushClears(const Texture* texture);
        void FlushAllClears();
        void ClearDepthInPass(UINT flags, float depth, std::uint8_t stencil);
        std::uint64_t ClearKey(const ViewTarget& target) const;
        bool Attached(const ViewTarget& target) const;
        void Used(Texture* texture);

        // `reads`: how many bytes from its start draws read.
        BufferPlace Place(Buffer* buffer, std::uint64_t reads = UINT64_MAX);
        bool PlaceHome(Buffer* buffer, BufferPlace& place);
        void Send(Ring& ring, std::uint64_t from, std::uint64_t size);
        void WriteRing(Ring& ring);
        void IndicesWritten(Buffer* buffer, bool shadowCurrent);
        std::uint64_t Allocate(Ring& ring, std::uint64_t size, std::uint32_t align);
        void EnsureRing(Ring& ring, std::uint64_t size);

        std::array<Dxbc::Binding, Dxbc::MaxSlots> BindingsFor(const Dxbc::Shader& shader, const StageBindings& stage) const;
        Layout* LayoutFor(const Dxbc::Shader* vs, std::uint64_t vsId, const Dxbc::Shader* ps, std::uint64_t psId, const std::array<Dxbc::Binding, Dxbc::MaxSlots>& vsBindings, const std::array<Dxbc::Binding, Dxbc::MaxSlots>& psBindings);
        void BuildStageLayout(StageLayout& stage, const Dxbc::Shader& shader, const std::array<Dxbc::Binding, Dxbc::MaxSlots>& bindings, WGPUShaderStage visibility, bool dynamicBuffers);
        WGPUShaderModule ModuleFor(std::uint64_t key, const std::string& wgsl);
        WGPURenderPipeline PipelineFor(Layout& layout, bool indexed, const std::array<Dxbc::Binding, Dxbc::MaxSlots>& vsBindings, const std::array<Dxbc::Binding, Dxbc::MaxSlots>& psBindings);
        void BindConstants(std::uint32_t group, const StageLayout& stage, const StageBindings& bound, Layout& layout);
        void BindResources(std::uint32_t group, const StageLayout& stage, const StageBindings& bound);
        WGPUTextureView Placeholder(std::uint32_t dimension, Dxbc::Binding binding);
        WGPUBuffer PlaceholderBuffer();
        WGPUSampler DefaultSampler(bool comparison);
        void Purge();

        Device* device_;
        BoundState state_;
        ComPtr<ContextState> active_;
        WGPUCommandEncoder encoder_ = nullptr;
        WGPURenderPassEncoder pass_ = nullptr;
        std::uint64_t submission_ = 1;
        std::uint64_t frameSubmission_ = 1; // The submission this frame began with.
        std::uint64_t frame_ = 1;
        double now_ = 0;            // Seconds, when this frame began.
        double pipelineWorkMs_ = 0; // This frame's shader translation for new pipelines.
        bool passSteady_ = false;   // The open pass's targets were drawn to a moment ago too.
        // Grows each time draws left out (their pipeline compiling, or the frame's translation spent) can be made.
        std::uint64_t drawsOwed_ = 0;
        bool overBudget_ = false; // This frame left a draw out for want of translation time.

        // The open pass and what was last set on it.
        std::array<std::uint64_t, TargetSlots> passColors_{};
        std::uint64_t passDepth_ = 0;
        bool passReadOnlyDepth_ = false;
        bool passReadOnlyStencil_ = false;
        std::array<WGPUTextureFormat, TargetSlots> passFormats_{};
        WGPUTextureFormat passDepthFormat_ = WGPUTextureFormat_Undefined;
        std::uint32_t passSamples_ = 1;
        std::uint32_t passWidth_ = 0;
        std::uint32_t passHeight_ = 0;
        std::vector<ViewTarget> passTargets_;
        WGPURenderPipeline passPipeline_ = nullptr;
        std::array<WGPUBindGroup, 4> passGroups_{};
        std::array<std::vector<std::uint32_t>, 4> passOffsets_{};

        // What the last draw worked out, which the next one reuses until something it depends on changes: its pipeline
        // (shaders, input, states, the pass), the kinds of views it binds, what it reads from the rings and the clears
        // owed on them, and each stage's constant and resource groups.
        bool pipelineDirty_ = true;
        bool bindingsDirty_ = true;
        bool inputsDirty_ = true;
        std::array<bool, 2> constantsDirty_{true, true};
        std::array<bool, 2> resourcesDirty_{true, true};
        bool drawIndexed_ = false;
        Layout* drawLayout_ = nullptr;
        WGPURenderPipeline drawPipeline_ = nullptr;
        std::array<Dxbc::Binding, Dxbc::MaxSlots> drawVsBindings_{};
        std::array<Dxbc::Binding, Dxbc::MaxSlots> drawPsBindings_{};
        std::vector<WGPUBindGroupEntry> groupEntries_; // Scratch for binding a group.
        std::vector<std::uint32_t> groupOffsets_;
        void ForgetDrawState() {
            pipelineDirty_ = bindingsDirty_ = inputsDirty_ = true;
            constantsDirty_ = resourcesDirty_ = {true, true};
        }
        void BufferWritten(const Buffer* buffer) {
            inputsDirty_ = true;
            if (buffer->description_.BindFlags & D3D11_BIND_CONSTANT_BUFFER)
                constantsDirty_ = {true, true};
            else
                resourcesDirty_ = {true, true};
        }
        std::array<BufferPlace, VertexSlots> passVertexBuffers_{};
        BufferPlace passIndexBuffer_;
        WGPUIndexFormat passIndexFormat_ = WGPUIndexFormat_Undefined;
        bool viewportDirty_ = true;
        bool scissorDirty_ = true;
        bool blendFactorDirty_ = true;
        bool stencilRefDirty_ = true;

        std::unordered_map<std::uint64_t, Clear> clears_;
        std::unordered_map<std::uint64_t, WGPURenderPipeline> clearPipelines_; // By the pass's formats and what they clear.
        Ring uniforms_;
        Ring data_;

        std::unordered_map<std::uint64_t, std::unique_ptr<Layout>> layouts_;
        std::unordered_map<std::uint64_t, Cached> modules_;
        std::unordered_map<std::uint64_t, Cached> pipelines_;
        std::unordered_map<std::uint64_t, Cached> groups_;
        std::unordered_map<std::uint64_t, WGPUTextureView> placeholders_;
        std::vector<WGPUTexture> placeholderTextures_;
        WGPUBuffer placeholderBuffer_ = nullptr;
        WGPUSampler defaultSampler_ = nullptr;
        WGPUSampler defaultComparison_ = nullptr;
        WGPUBindGroupLayout emptyLayout_ = nullptr;
        WGPUBindGroup emptyGroup_ = nullptr;

        // Occlusion queries: one query set for every submission, the query that owns each index in this one, and
        // the buffers their results are read back through.
        WGPUQuerySet occlusionSet_ = nullptr;
        std::vector<std::pair<ComPtr<Query>, std::uint64_t>> occlusionOwners_;
        WGPUBuffer occlusionResolve_ = nullptr;
        std::shared_ptr<std::vector<WGPUBuffer>> spareReadbacks_ = std::make_shared<std::vector<WGPUBuffer>>();
        ComPtr<Query> activeQuery_;
        bool occlusionOpen_ = false;

        std::vector<WGPUTexture> destroyAfterSubmit_;
        std::vector<WGPUBuffer> buffersAfterSubmit_;
    };
} // namespace D3D11Web
