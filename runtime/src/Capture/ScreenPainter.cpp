#include "ScreenPainter.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <array>
#include <type_traits>
#include <utility>

namespace {
    using Microsoft::WRL::ComPtr;

    constexpr char kShaders[] = R"(
// Colours as strong as they are opaque, to BT.709 at studio range.
float LumaOf(float3 colour, float opaque) { return dot(colour, float3(0.18259, 0.61423, 0.06201)) + opaque * 16 / 255; }
float2 ChromaOf(float3 colour, float opaque) { return float2(dot(colour, float3(-0.10064, -0.33857, 0.43922)), dot(colour, float3(0.43922, -0.39894, -0.04027))) + opaque * 128 / 255; }
Texture2D screen : register(t0);
SamplerState smooth : register(s0);
struct Corner { float4 at : SV_Position; float2 uv : TEXCOORD; };
// One triangle that reaches over the whole picture.
Corner Corners(uint id : SV_VertexID) {
    Corner corner;
    corner.uv = float2(id & 1, id >> 1) * 2;
    corner.at = float4(corner.uv.x * 2 - 1, 1 - corner.uv.y * 2, 0, 1);
    return corner;
}
// A pixel's size on the screen.
float2 Size(float2 uv) { return float2(ddx(uv.x), ddy(uv.y)); }
float3 Average(float2 uv, float2 size) {
    float4 around = float4(-size, size) / 4;
    return (screen.Sample(smooth, uv + around.xy).rgb + screen.Sample(smooth, uv + around.zy).rgb + screen.Sample(smooth, uv + around.xw).rgb + screen.Sample(smooth, uv + around.zw).rgb) / 4;
}
float SameSizeLuma(Corner corner) : SV_Target { return LumaOf(screen.Load(int3(corner.at.xy, 0)).rgb, 1); }
float Luma(Corner corner) : SV_Target { return LumaOf(Average(corner.uv, Size(corner.uv)), 1); }
float2 Chroma(Corner corner) : SV_Target {
    float2 size = Size(corner.uv);
    // H.264 has the colour of two pixels where the left one is.
    return ChromaOf(Average(corner.uv - float2(size.x / 4, 0), size), 1);
}
float4 Colour(Corner corner) : SV_Target { return float4(Average(corner.uv, Size(corner.uv)), 1); }
Texture2D over : register(t0);
float4 OverLuma(Corner corner) : SV_Target {
    float4 colour = over.Sample(smooth, corner.uv);
    return float4(LumaOf(colour.rgb, colour.a), 0, 0, colour.a);
}
float4 OverChroma(Corner corner) : SV_Target {
    float4 colour = over.Sample(smooth, corner.uv);
    return float4(ChromaOf(colour.rgb, colour.a), 0, colour.a);
}
float4 OverColour(Corner corner) : SV_Target { return over.Sample(smooth, corner.uv); }
)";

    template<typename Shader>
    bool MakeShader(ID3D11Device* device, const char* entry, ComPtr<Shader>& shader) {
        constexpr bool vertex = std::is_same_v<Shader, ID3D11VertexShader>;
        ComPtr<ID3DBlob> compiled;
        if (FAILED(D3DCompile(kShaders, sizeof(kShaders) - 1, nullptr, nullptr, nullptr, entry, vertex ? "vs_4_0" : "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &compiled, nullptr))) return false;
        if constexpr (vertex)
            return SUCCEEDED(device->CreateVertexShader(compiled->GetBufferPointer(), compiled->GetBufferSize(), nullptr, &shader));
        else
            return SUCCEEDED(device->CreatePixelShader(compiled->GetBufferPointer(), compiled->GetBufferSize(), nullptr, &shader));
    }

    // Everything of the game's drawing state that the painter changes.
    class KeptState {
    public:
        explicit KeptState(ID3D11DeviceContext* context) : context_(context) {
            context->OMGetRenderTargets(static_cast<UINT>(targets_.size()), targets_.data(), &depth_);
            context->OMGetBlendState(&blend_, blendFactor_, &samples_);
            context->OMGetDepthStencilState(&depthTest_, &stencil_);
            context->RSGetState(&rasterizer_);
            context->RSGetViewports(&viewportCount_, viewports_);
            context->IAGetInputLayout(&layout_);
            context->IAGetPrimitiveTopology(&topology_);
            context->VSGetShader(&vertex_, nullptr, nullptr);
            context->HSGetShader(&hull_, nullptr, nullptr);
            context->DSGetShader(&domain_, nullptr, nullptr);
            context->GSGetShader(&geometry_, nullptr, nullptr);
            context->PSGetShader(&pixel_, nullptr, nullptr);
            context->PSGetShaderResources(0, 1, &read_);
            context->PSGetSamplers(0, 1, &sampler_);
        }

        ~KeptState() {
            // Before the targets: the screen can't be both.
            context_->PSSetShaderResources(0, 1, read_.GetAddressOf());
            context_->PSSetSamplers(0, 1, sampler_.GetAddressOf());
            context_->PSSetShader(pixel_.Get(), nullptr, 0);
            context_->GSSetShader(geometry_.Get(), nullptr, 0);
            context_->DSSetShader(domain_.Get(), nullptr, 0);
            context_->HSSetShader(hull_.Get(), nullptr, 0);
            context_->VSSetShader(vertex_.Get(), nullptr, 0);
            context_->IASetPrimitiveTopology(topology_);
            context_->IASetInputLayout(layout_.Get());
            context_->RSSetViewports(viewportCount_, viewports_);
            context_->RSSetState(rasterizer_.Get());
            context_->OMSetDepthStencilState(depthTest_.Get(), stencil_);
            context_->OMSetBlendState(blend_.Get(), blendFactor_, samples_);
            context_->OMSetRenderTargets(static_cast<UINT>(targets_.size()), targets_.data(), depth_.Get());
            for (ID3D11RenderTargetView* const target : targets_)
                if (target) target->Release();
        }

        KeptState(const KeptState&) = delete;
        KeptState& operator=(const KeptState&) = delete;

    private:
        ID3D11DeviceContext* const context_;
        std::array<ID3D11RenderTargetView*, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT> targets_{};
        ComPtr<ID3D11DepthStencilView> depth_;
        ComPtr<ID3D11BlendState> blend_;
        float blendFactor_[4]{};
        UINT samples_ = 0;
        ComPtr<ID3D11DepthStencilState> depthTest_;
        UINT stencil_ = 0;
        ComPtr<ID3D11RasterizerState> rasterizer_;
        UINT viewportCount_ = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
        D3D11_VIEWPORT viewports_[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
        ComPtr<ID3D11InputLayout> layout_;
        D3D11_PRIMITIVE_TOPOLOGY topology_ = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
        ComPtr<ID3D11VertexShader> vertex_;
        ComPtr<ID3D11HullShader> hull_;
        ComPtr<ID3D11DomainShader> domain_;
        ComPtr<ID3D11GeometryShader> geometry_;
        ComPtr<ID3D11PixelShader> pixel_;
        ComPtr<ID3D11ShaderResourceView> read_;
        ComPtr<ID3D11SamplerState> sampler_;
    };
} // namespace

namespace Capture {
    SIZE PictureSize(const D3D11_TEXTURE2D_DESC& screen, const int height) {
        const auto screenHeight = static_cast<LONG>(screen.Height);
        const LONG even = (std::min)(static_cast<LONG>(height), screenHeight) & ~1;
        return {static_cast<LONG>(static_cast<long long>(screen.Width) * even / screenHeight) & ~1, even};
    }

    Canvas CanvasOn(ID3D11Device* device, ID3D11Texture2D* picture) {
        D3D11_TEXTURE2D_DESC look{};
        picture->GetDesc(&look);
        const std::vector<DXGI_FORMAT> formats = look.Format == DXGI_FORMAT_NV12 ? std::vector{DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8G8_UNORM} : std::vector{look.Format};
        Canvas canvas;
        for (const DXGI_FORMAT format : formats) {
            const D3D11_RENDER_TARGET_VIEW_DESC description{.Format = format, .ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D};
            if (FAILED(device->CreateRenderTargetView(picture, &description, &canvas.emplace_back()))) return {};
        }
        return canvas;
    }

    GameScreen GameScreen::Of(ID3D11Device* game, ID3D11Texture2D* texture) {
        GameScreen screen{texture, nullptr};
        D3D11_TEXTURE2D_DESC description{};
        texture->GetDesc(&description);
        if (description.BindFlags & D3D11_BIND_SHADER_RESOURCE && description.SampleDesc.Count == 1) game->CreateShaderResourceView(texture, nullptr, &screen.view);
        return screen;
    }

    std::unique_ptr<ScreenPainter> ScreenPainter::Make(ID3D11Device* game, const D3D11_TEXTURE2D_DESC& screen, const DXGI_FORMAT format, const int width, const int height, Mark mark) {
        std::unique_ptr<ScreenPainter> painter(new ScreenPainter(game));
        painter->width_ = static_cast<float>(width);
        painter->height_ = static_cast<float>(height);
        game->GetImmediateContext(&painter->context_);
        const bool sameSize = screen.Width == static_cast<UINT>(width) && screen.Height == static_cast<UINT>(height);
        const auto add = [&](const char* screenEntry, const char* overEntry, const float scale) {
            Part& part = painter->parts_.emplace_back(Part{.scale = scale});
            return MakeShader(game, screenEntry, part.screen) && MakeShader(game, overEntry, part.over);
        };
        if (!MakeShader(game, "Corners", painter->corners_)) return nullptr;
        if (format == DXGI_FORMAT_NV12 ? !add(sameSize ? "SameSizeLuma" : "Luma", "OverLuma", 1.0f) || !add("Chroma", "OverChroma", 0.5f) : !add("Colour", "OverColour", 1.0f)) return nullptr;
        D3D11_BLEND_DESC over{};
        over.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_COLOR_WRITE_ENABLE_ALL};
        if (FAILED(game->CreateBlendState(&over, &painter->over_))) return nullptr;
        painter->mark_ = std::move(mark);
        return painter;
    }

    // Null when the graphics card has no room for it.
    ID3D11ShaderResourceView* ScreenPainter::Copied(ID3D11Texture2D* screen) {
        D3D11_TEXTURE2D_DESC description{};
        screen->GetDesc(&description);
        if (!copy_.texture) {
            const D3D11_TEXTURE2D_DESC readable{description.Width, description.Height, 1, 1, description.Format, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
            if (FAILED(game_->CreateTexture2D(&readable, nullptr, &copy_.texture))) return nullptr;
            copy_ = GameScreen::Of(game_.Get(), copy_.texture.Get());
        }
        if (description.SampleDesc.Count > 1)
            context_->ResolveSubresource(copy_.texture.Get(), 0, screen, 0, description.Format);
        else
            context_->CopyResource(copy_.texture.Get(), screen);
        return copy_.view.Get();
    }

    void ScreenPainter::Draw(const GameScreen& screen, const Pointer::Shown& pointer, const Canvas& canvas) {
        const ComPtr<ID3D11ShaderResourceView> read = screen.view ? screen.view.Get() : Copied(screen.texture.Get());

        const KeptState kept(context_.Get());
        context_->OMSetBlendState(nullptr, nullptr, 0xffffffff);
        context_->OMSetDepthStencilState(nullptr, 0);
        context_->RSSetState(nullptr);
        context_->IASetInputLayout(nullptr);
        context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        context_->VSSetShader(corners_.Get(), nullptr, 0);
        context_->HSSetShader(nullptr, nullptr, 0);
        context_->DSSetShader(nullptr, nullptr, 0);
        context_->GSSetShader(nullptr, nullptr, 0);
        // The one without settings of its own blends between pixels and stops at the edge.
        ID3D11SamplerState* const usual = nullptr;
        context_->PSSetSamplers(0, 1, &usual);
        const auto lay = [&](const ComPtr<ID3D11ShaderResourceView>& look, const float left, const float top, const float width, const float height, const ComPtr<ID3D11PixelShader> Part::* const colours) {
            if (!look) return;
            for (std::size_t index = 0; index < parts_.size(); ++index) {
                const Part& part = parts_[index];
                const D3D11_VIEWPORT where{left * part.scale, top * part.scale, width * part.scale, height * part.scale, 0.0f, 1.0f};
                // First, since what the game draws on can't be read until it is no target any more.
                context_->OMSetRenderTargets(1, canvas[index].GetAddressOf(), nullptr);
                context_->PSSetShaderResources(0, 1, look.GetAddressOf());
                context_->RSSetViewports(1, &where);
                context_->PSSetShader((part.*colours).Get(), nullptr, 0);
                context_->Draw(3, 0);
            }
        };
        lay(read, 0.0f, 0.0f, width_, height_, &Part::screen);
        context_->OMSetBlendState(over_.Get(), nullptr, 0xffffffff);
        lay(mark_.look, mark_.left, mark_.top, mark_.width, mark_.height, &Part::over);
        lay(pointer.look, pointer.left * width_, pointer.top * height_, pointer.width * width_, pointer.height * height_, &Part::over);
    }
} // namespace Capture
