#include "OverlayBackdrop.h"

#include <algorithm>
#include <cmath>
#include <d3d11.h>
#include <d3d9.h>
#include <wrl/client.h>

#include "src/Runtime/ProductExtension.h"

namespace {
    using Microsoft::WRL::ComPtr;

    // A copy is read back from a halving of its size and stretched over its
    // rectangle with bilinear filtering: the third, an eighth of the size, to
    // blur, and one close to the size it is shown at for the game's picture.
    constexpr int kBlurLevel = 3;

    struct CaptureArea {
        LONG left;
        LONG top;
        LONG right;
        LONG bottom;
    };

    struct D3D11Copy {
        ID3D11Device* device = nullptr;
        ComPtr<ID3D11Texture2D> texture;
        // Every level, which GenerateMips fills from the first.
        ComPtr<ID3D11ShaderResourceView> chain;
        // The level that is drawn.
        ComPtr<ID3D11ShaderResourceView> shown;
        ComPtr<ID3D11BlendState> blend;
        UINT width = 0;
        UINT height = 0;
        int levels = 0;
        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;

        void ReleaseTexture() {
            texture.Reset();
            chain.Reset();
            shown.Reset();
            width = 0;
            height = 0;
        }
    };

    struct Copy {
        // The draw commands name this texture; the renderer reads its id when
        // it draws them, after the capture callback has set it for the frame.
        ImTextureData texture;
        bool captured = false;
        D3D11Copy d3d11;
        // D3D9 render targets would have to be released before every device
        // reset, so the copy only lives through the frame that draws it.
        ComPtr<IDirect3DTexture9> d3d9;
        int presentsUnused = 0;
    };

    Copy g_blur;
    Copy g_game;
    // A renderer or back buffer that cannot be copied stays so for the session.
    bool g_unsupported = false;

    struct CaptureRequest {
        Copy* copy = nullptr;
        CaptureArea area{};
        int level = 0;
    };

    // The levels down to `level`, or to the last one a small copy has.
    int Levels(const UINT width, const UINT height, const int level) {
        int levels = 1;
        while (levels <= level && ((std::max)(width, height) >> levels) > 0)
            ++levels;
        return levels;
    }

    bool PrepareD3D11(D3D11Copy& copy, ID3D11Device* device, const UINT width, const UINT height, const DXGI_FORMAT format, const int levels) {
        if (copy.device != device) copy = {};
        copy.device = device;
        if (copy.texture && copy.width == width && copy.height == height && copy.format == format && copy.levels == levels) return true;
        copy.ReleaseTexture();

        UINT support = 0;
        if (FAILED(device->CheckFormatSupport(format, &support)) || !(support & D3D11_FORMAT_SUPPORT_MIP_AUTOGEN)) {
            g_unsupported = true;
            return false;
        }
        D3D11_TEXTURE2D_DESC description{};
        description.Width = width;
        description.Height = height;
        description.MipLevels = static_cast<UINT>(levels);
        description.ArraySize = 1;
        description.Format = format;
        description.SampleDesc.Count = 1;
        description.Usage = D3D11_USAGE_DEFAULT;
        description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        description.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        if (FAILED(device->CreateTexture2D(&description, nullptr, &copy.texture))) return false;

        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = format;
        view.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MostDetailedMip = 0;
        view.Texture2D.MipLevels = static_cast<UINT>(levels);
        if (FAILED(device->CreateShaderResourceView(copy.texture.Get(), &view, &copy.chain))) return false;
        view.Texture2D.MostDetailedMip = static_cast<UINT>(levels - 1);
        view.Texture2D.MipLevels = 1;
        if (FAILED(device->CreateShaderResourceView(copy.texture.Get(), &view, &copy.shown))) return false;

        if (!copy.blend) {
            D3D11_BLEND_DESC blend{};
            D3D11_RENDER_TARGET_BLEND_DESC& target = blend.RenderTarget[0];
            target.BlendEnable = TRUE;
            target.SrcBlend = D3D11_BLEND_BLEND_FACTOR;
            target.DestBlend = D3D11_BLEND_INV_BLEND_FACTOR;
            target.BlendOp = D3D11_BLEND_OP_ADD;
            target.SrcBlendAlpha = D3D11_BLEND_ZERO;
            target.DestBlendAlpha = D3D11_BLEND_ONE;
            target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
            target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            if (FAILED(device->CreateBlendState(&blend, &copy.blend))) return false;
        }
        copy.width = width;
        copy.height = height;
        copy.levels = levels;
        copy.format = format;
        return true;
    }

    bool CaptureD3D11(ID3D11Device* device, const CaptureRequest& request) {
        ComPtr<ID3D11DeviceContext> context;
        device->GetImmediateContext(&context);
        ComPtr<ID3D11RenderTargetView> target;
        context->OMGetRenderTargets(1, &target, nullptr);
        if (!target) return false;
        ComPtr<ID3D11Resource> resource;
        target->GetResource(&resource);
        ComPtr<ID3D11Texture2D> screen;
        if (FAILED(resource.As(&screen))) return false;
        D3D11_TEXTURE2D_DESC description{};
        screen->GetDesc(&description);
        if (description.SampleDesc.Count != 1) {
            g_unsupported = true;
            return false;
        }

        const CaptureArea& area = request.area;
        D3D11_BOX box{};
        box.left = static_cast<UINT>(std::clamp<LONG>(area.left, 0, static_cast<LONG>(description.Width)));
        box.top = static_cast<UINT>(std::clamp<LONG>(area.top, 0, static_cast<LONG>(description.Height)));
        box.right = static_cast<UINT>(std::clamp<LONG>(area.right, 0, static_cast<LONG>(description.Width)));
        box.bottom = static_cast<UINT>(std::clamp<LONG>(area.bottom, 0, static_cast<LONG>(description.Height)));
        box.back = 1;
        if (box.right <= box.left || box.bottom <= box.top) return false;
        const UINT width = box.right - box.left;
        const UINT height = box.bottom - box.top;
        D3D11Copy& copy = request.copy->d3d11;
        if (!PrepareD3D11(copy, device, width, height, description.Format, Levels(width, height, request.level))) return false;
        context->CopySubresourceRegion(copy.texture.Get(), 0, 0, 0, 0, screen.Get(), 0, &box);
        context->GenerateMips(copy.chain.Get());
        request.copy->texture.TexID = reinterpret_cast<ImTextureID>(copy.shown.Get());
        return true;
    }

    // StretchRect is called outside a scene, so the overlay's scene pauses
    // around the copy.
    class SceneBreak {
    public:
        explicit SceneBreak(IDirect3DDevice9* device) : device_(device) {
            device_->EndScene();
        }
        ~SceneBreak() {
            device_->BeginScene();
        }
        SceneBreak(const SceneBreak&) = delete;
        SceneBreak& operator=(const SceneBreak&) = delete;

    private:
        IDirect3DDevice9* device_;
    };

    bool CaptureD3D9(IDirect3DDevice9* device, const CaptureRequest& request) {
        D3DCAPS9 caps{};
        if (FAILED(device->GetDeviceCaps(&caps)) || !(caps.Caps2 & D3DDEVCAPS2_CAN_STRETCHRECT_FROM_TEXTURES) || !(caps.SrcBlendCaps & D3DPBLENDCAPS_BLENDFACTOR)) {
            g_unsupported = true;
            return false;
        }
        ComPtr<IDirect3DSurface9> screen;
        if (FAILED(device->GetRenderTarget(0, &screen))) return false;
        D3DSURFACE_DESC description{};
        screen->GetDesc(&description);
        if (description.MultiSampleType != D3DMULTISAMPLE_NONE) {
            g_unsupported = true;
            return false;
        }

        const CaptureArea& area = request.area;
        const RECT rect{
            std::clamp<LONG>(area.left, 0, static_cast<LONG>(description.Width)),
            std::clamp<LONG>(area.top, 0, static_cast<LONG>(description.Height)),
            std::clamp<LONG>(area.right, 0, static_cast<LONG>(description.Width)),
            std::clamp<LONG>(area.bottom, 0, static_cast<LONG>(description.Height)),
        };
        if (rect.right <= rect.left || rect.bottom <= rect.top) return false;

        // Each halving with linear filtering averages two by two texels, which
        // a single eighth-size copy would skip.
        UINT width = static_cast<UINT>(rect.right - rect.left);
        UINT height = static_cast<UINT>(rect.bottom - rect.top);
        const int halvings = Levels(width, height, request.level) - 1;
        if (halvings < 1) return false;
        const SceneBreak scene(device);
        ComPtr<IDirect3DSurface9> source = screen;
        const RECT* sourceRect = &rect;
        ComPtr<IDirect3DTexture9> level;
        for (int step = 0; step < halvings; ++step) {
            width = (std::max)(1u, width / 2);
            height = (std::max)(1u, height / 2);
            ComPtr<IDirect3DTexture9> next;
            ComPtr<IDirect3DSurface9> nextSurface;
            if (FAILED(device->CreateTexture(width, height, 1, D3DUSAGE_RENDERTARGET, description.Format, D3DPOOL_DEFAULT, &next, nullptr)) || FAILED(next->GetSurfaceLevel(0, &nextSurface))) return false;
            if (FAILED(device->StretchRect(source.Get(), sourceRect, nextSurface.Get(), nullptr, D3DTEXF_LINEAR))) return false;
            source = nextSurface;
            sourceRect = nullptr;
            level = next;
        }
        request.copy->d3d9 = level;
        request.copy->texture.TexID = reinterpret_cast<ImTextureID>(level.Get());
        return true;
    }

    void Capture(const ImDrawList*, const ImDrawCmd* command) {
        const auto& request = *static_cast<const CaptureRequest*>(command->UserCallbackData);
        const ProductGraphicsDevice graphics = ProductExtension::GraphicsDevice();
        request.copy->presentsUnused = 0;
        bool& captured = request.copy->captured;
        switch (graphics.renderer) {
            case ProductRenderer::D3D11:
                captured = graphics.device && CaptureD3D11(static_cast<ID3D11Device*>(graphics.device), request);
                break;
            case ProductRenderer::D3D9:
                captured = graphics.device && CaptureD3D9(static_cast<IDirect3DDevice9*>(graphics.device), request);
                break;
            default:
                captured = false;
                g_unsupported = true;
                break;
        }
    }

    // Blends the next draw, a stretched copy, by its own vertex alpha instead
    // of the copy's alpha, which the game leaves undefined in its back buffer.
    // A copy that failed blends at zero, drawing nothing.
    void Blend(const ImDrawList* list, const ImDrawCmd* command) {
        const Copy& copy = *static_cast<const Copy*>(command->UserCallbackData);
        float factor = 0.0f;
        const ImDrawCmd* next = command + 1;
        if (copy.captured && next < list->CmdBuffer.Data + list->CmdBuffer.Size && next->ElemCount > 0) {
            const ImDrawVert& vertex = list->VtxBuffer[static_cast<int>(next->VtxOffset + list->IdxBuffer[static_cast<int>(next->IdxOffset)])];
            factor = static_cast<float>((vertex.col >> IM_COL32_A_SHIFT) & 0xFF) / 255.0f;
        }
        const ProductGraphicsDevice graphics = ProductExtension::GraphicsDevice();
        if (graphics.renderer == ProductRenderer::D3D11 && graphics.device && copy.d3d11.blend) {
            ComPtr<ID3D11DeviceContext> context;
            static_cast<ID3D11Device*>(graphics.device)->GetImmediateContext(&context);
            const float factors[4] = {factor, factor, factor, factor};
            context->OMSetBlendState(copy.d3d11.blend.Get(), factors, 0xFFFFFFFF);
        } else if (graphics.renderer == ProductRenderer::D3D9 && graphics.device) {
            auto* device = static_cast<IDirect3DDevice9*>(graphics.device);
            const auto value = static_cast<DWORD>(std::lround(factor * 255.0f));
            device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_BLENDFACTOR);
            device->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVBLENDFACTOR);
            device->SetRenderState(D3DRS_SRCBLENDALPHA, D3DBLEND_ZERO);
            device->SetRenderState(D3DRS_DESTBLENDALPHA, D3DBLEND_ONE);
            device->SetRenderState(D3DRS_BLENDFACTOR, D3DCOLOR_ARGB(value, value, value, value));
        }
    }

    // The next frame's capture sets the id again, so a copy that fails then
    // never draws this frame's texture after it is gone.
    void Finish(const ImDrawList*, const ImDrawCmd* command) {
        Copy& copy = *static_cast<Copy*>(command->UserCallbackData);
        copy.d3d9.Reset();
        copy.texture.TexID = ImTextureID_Invalid;
        copy.captured = false;
    }

    void ReleaseCopy(Copy& copy) {
        copy.d3d11 = {};
        copy.texture.TexID = ImTextureID_Invalid;
    }
} // namespace

namespace OverlayBackdrop {
    bool DrawBlurred(ImDrawList* draw, const ImVec2& minimum, const ImVec2& maximum, const float rounding, const float alpha) {
        if (g_unsupported || !ProductExtension::GraphicsDevice().device) return false;
        const ImGuiIO& io = ImGui::GetIO();
        const ImVec2 scale = io.DisplayFramebufferScale;
        CaptureRequest request;
        request.copy = &g_blur;
        request.level = kBlurLevel;
        request.area = {
            static_cast<LONG>(std::floor(minimum.x * scale.x)),
            static_cast<LONG>(std::floor(minimum.y * scale.y)),
            static_cast<LONG>(std::ceil(maximum.x * scale.x)),
            static_cast<LONG>(std::ceil(maximum.y * scale.y)),
        };
        g_blur.texture.Status = ImTextureStatus_OK;
        draw->AddCallback(Capture, &request, sizeof(request));

        // Four draws half a blurred texel apart smooth the stretched copy; each
        // goes over the ones before at 1/n of its alpha, an even average.
        constexpr ImVec2 kTaps[] = {{-0.5f, -0.5f}, {0.5f, 0.5f}, {0.5f, -0.5f}, {-0.5f, 0.5f}};
        const float texels = static_cast<float>(1 << kBlurLevel);
        const ImVec2 texel(texels / (std::max)(1.0f, maximum.x - minimum.x), texels / (std::max)(1.0f, maximum.y - minimum.y));
        for (int tap = 0; tap < IM_ARRAYSIZE(kTaps); ++tap) {
            const ImVec2 offset(kTaps[tap].x * texel.x, kTaps[tap].y * texel.y);
            const auto weight = static_cast<unsigned>(std::lround(255.0f * std::clamp(alpha, 0.0f, 1.0f) / static_cast<float>(tap + 1)));
            draw->AddCallback(Blend, &g_blur);
            draw->AddImageRounded(g_blur.texture.GetTexRef(), minimum, maximum, offset, ImVec2(1.0f + offset.x, 1.0f + offset.y), IM_COL32(255, 255, 255, weight), rounding);
        }
        draw->AddCallback(Finish, &g_blur);
        draw->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
        return true;
    }

    bool DrawGame(ImDrawList* draw, const ImVec2& minimum, const ImVec2& maximum, const float rounding, const float alpha) {
        // A D3D9 copy only lives through one list's commands, so it cannot be
        // taken before the rest of the overlay and drawn in the middle of it.
        const ProductGraphicsDevice graphics = ProductExtension::GraphicsDevice();
        if (g_unsupported || graphics.renderer != ProductRenderer::D3D11 || !graphics.device) return false;
        const ImGuiIO& io = ImGui::GetIO();
        const float width = io.DisplaySize.x * io.DisplayFramebufferScale.x;
        const float height = io.DisplaySize.y * io.DisplayFramebufferScale.y;
        const float shown = (std::max)(1.0f, (maximum.x - minimum.x) * io.DisplayFramebufferScale.x);

        // Read when the frame is drawn.
        static CaptureRequest request;
        request.copy = &g_game;
        request.area = {0, 0, static_cast<LONG>(std::ceil(width)), static_cast<LONG>(std::ceil(height))};
        request.level = std::clamp(static_cast<int>(std::floor(std::log2((std::max)(1.0f, width / shown)))), 0, kBlurLevel);
        // The copy is the frame's very first command, so nothing of the overlay
        // is on it.
        static int requestedFrame = -1;
        if (requestedFrame != ImGui::GetFrameCount()) {
            requestedFrame = ImGui::GetFrameCount();
            ImDrawCmd capture;
            capture.UserCallback = Capture;
            capture.UserCallbackData = &request;
            capture.UserCallbackDataOffset = -1;
            ImVector<ImDrawCmd>& commands = ImGui::GetBackgroundDrawList()->CmdBuffer;
            commands.insert(commands.begin(), capture);
        }

        g_game.texture.Status = ImTextureStatus_OK;
        draw->AddCallback(Blend, &g_game);
        draw->AddImageRounded(g_game.texture.GetTexRef(), minimum, maximum, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), IM_COL32(255, 255, 255, static_cast<unsigned>(std::lround(255.0f * std::clamp(alpha, 0.0f, 1.0f)))), rounding);
        draw->AddCallback(Finish, &g_game);
        draw->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
        return true;
    }

    void ReleaseBlur() {
        ReleaseCopy(g_blur);
    }

    void ReleaseUnusedGame() {
        if (!g_game.d3d11.texture) return;
        constexpr int kPresentsKept = 8;
        if (++g_game.presentsUnused > kPresentsKept) ReleaseCopy(g_game);
    }
} // namespace OverlayBackdrop
