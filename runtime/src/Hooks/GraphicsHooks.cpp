#include "HookRuntime.h"
#include "CursorClipHook.h"
#include "DetourTransaction.h"
#include <array>
#include <atomic>
#include <chrono>
#include <d3d11.h>
#include <dxgi1_5.h>
#include <optional>
#include <wrl/client.h>

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_impl_dx11.h"
#include "ext/imgui/imgui_impl_dx9.h"
#include "ext/imgui/imgui_impl_win32.h"
#include "src/State/OverlayState.h"
#include "src/Game/GameContext.h"
#include "src/Overlay/Audience.h"
#include "src/Overlay/OverlayMenu.h"
#include "src/Overlay/UiFeedback.h"
#include "src/Overlay/UiScale.h"
#include "src/Platform/DebugLog.h"
#include "src/Runtime/BuildConfig.h"
#include "src/Runtime/ProductExtension.h"

namespace {
    using Microsoft::WRL::ComPtr;
    using namespace HookRuntime;

    // While the menu is closed, the frame built last time is drawn again
    // until the interval has passed. Presentation thread.
    constexpr std::chrono::microseconds kOverlayRedrawInterval{1000000 / 120};
    bool g_overlayFrameCached = false;
    // The frame built last may have parts that only the player or only viewers see.
    bool g_overlayHasViewers = false;
    std::chrono::steady_clock::time_point g_nextOverlayRebuild{};

    bool ReuseOverlayFrame() {
        if (!g_overlayFrameCached || overlayState.menuOpen.load(std::memory_order_acquire)) return false;
        return std::chrono::steady_clock::now() < g_nextOverlayRebuild;
    }

    bool SystemCursorVisible() {
        CURSORINFO info{sizeof(info)};
        return GetCursorInfo(&info) && (info.flags & CURSOR_SHOWING) && info.hCursor;
    }

    // Hidden frames skip ImGui::NewFrame, which is what drains the input the
    // window hook keeps queueing, so that input is dropped rather than played
    // back when the overlay shows again.
    void DiscardHiddenInput(const bool justHidden) {
        const std::lock_guard lock(imguiInputMutex);
        ImGuiIO& io = ImGui::GetIO();
        io.ClearEventsQueue();
        if (!justHidden) return;
        // Releases of keys and buttons held at this point are dropped too.
        io.ClearInputKeys();
        io.ClearInputMouse();
    }

    // The moves dropped while hidden left no position, and a pointer that
    // stays still sends no new one.
    void RestoreMousePosition() {
        POINT cursor{};
        if (!GetCursorPos(&cursor) || !ScreenToClient(HookRuntime::window, &cursor)) return;
        const std::lock_guard lock(imguiInputMutex);
        ImGui::GetIO().AddMousePosEvent(static_cast<float>(cursor.x), static_cast<float>(cursor.y));
    }

    // Set by the first Present to the game window; Presents of the other
    // renderer pass straight through from then on.
    std::atomic<ProductRenderer> g_renderer{ProductRenderer::None};
    // The frame the product graphics pass draws for; valid while scheduled.
    ProductPresentFrame g_scheduledFrame{};
    bool g_frameScheduled = false;
    std::atomic<DWORD> presentationThread{0};
    bool productFrameDrawn = false;
    bool drawingProductFrame = false;

    struct D3D11Overlay {
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11DeviceContext> context;
        ComPtr<ID3D11RenderTargetView> renderTargetView;
        // The last frame as the viewers of a stream see it, while there are any.
        ComPtr<ID3D11Texture2D> viewersPicture;
        ComPtr<ID3D11RenderTargetView> viewersTarget;
        ComPtr<IDXGISwapChain> swapChain;
        bool swapChainAllowsTearing = false;
        bool cachedFullscreen = false;
        std::chrono::steady_clock::time_point nextFullscreenCheck{};
    } g_d3d11;

    struct D3D9Overlay {
        ComPtr<IDirect3DDevice9> device;
        HWND deviceWindow = nullptr;
        UINT syncInterval = 1;
    } g_d3d9;

    bool IsGameWindow(HWND candidate) {
        wchar_t className[64]{};
        return candidate && GetClassNameW(candidate, className, static_cast<int>(std::size(className))) > 0 && wcscmp(className, L"LaunchUnrealUWindowsClient") == 0;
    }

    // Other components of the process may present too, so only a Present to
    // the game window can choose the renderer.
    bool UsesRenderer(ProductRenderer renderer, HWND outputWindow) {
        const ProductRenderer current = g_renderer.load(std::memory_order_acquire);
        if (current != ProductRenderer::None) return current == renderer;
        if (!IsGameWindow(outputWindow)) return false;
        ProductRenderer expected = ProductRenderer::None;
        const bool claimed = g_renderer.compare_exchange_strong(expected, renderer, std::memory_order_acq_rel);
        if (claimed) DebugLog::Print("overlay renderer chosen: %s window=%p", renderer == ProductRenderer::D3D11 ? "D3D11" : "D3D9", outputWindow);
        return claimed || expected == renderer;
    }

    // Key-state polling only feeds the diagnostic log.
    void LogMenuKeyState() {
        static int previousConfiguredKey = -1;
        static bool previousConfiguredDown = false;
        static bool previousLeftAltDown = false;
        const bool leftAltDown = (GetAsyncKeyState(VK_LMENU) & 0x8000) != 0;
        if (leftAltDown != previousLeftAltDown) {
            DebugLog::Print("Present key poll: Left Alt is %s", leftAltDown ? "DOWN" : "UP");
            previousLeftAltDown = leftAltDown;
        }
        const int configuredKey = overlayKeybinds.menuToggle;
        if (configuredKey != previousConfiguredKey) {
            DebugLog::Print("Present key poll: configured menu key changed to %d (0x%02X)", configuredKey, configuredKey);
            previousConfiguredKey = configuredKey;
            previousConfiguredDown = false;
        }
        if (configuredKey > 0 && configuredKey <= 0xFF) {
            const bool configuredDown = (GetAsyncKeyState(configuredKey) & 0x8000) != 0;
            if (configuredDown != previousConfiguredDown) {
                DebugLog::Print("Present key poll: configured menu key %d (0x%02X) is %s", configuredKey, configuredKey, configuredDown ? "DOWN" : "UP");
                previousConfiguredDown = configuredDown;
            }
        }
    }

    // Creates the ImGui context for the game window; initRenderer starts the
    // renderer backend.
    template<typename InitRenderer>
    void InitializeImGui(HWND outputWindow, const char* rendererName, InitRenderer initRenderer) {
        window = outputWindow;
        ImGuiContext* imguiContext = ImGui::CreateContext();
        const bool win32Ready = ImGui_ImplWin32_Init(window);
        const bool rendererReady = initRenderer();
        CommonImGuiInit();
        graphicsInitialized = true;
        DebugLog::Print("Present initialization complete: ImGuiContext=%p Win32Backend=%d %sBackend=%d", imguiContext, win32Ready ? 1 : 0, rendererName, rendererReady ? 1 : 0);
    }

    // Returns the draw data to draw this Present, or null when the overlay
    // draws nothing. newRendererFrame is the renderer backend's NewFrame;
    // targetReady makes the render target available.
    template<typename NewRendererFrame, typename TargetReady>
    ImDrawData* BuildOverlayFrame(NewRendererFrame newRendererFrame, TargetReady targetReady) {
        if constexpr (DebugLog::Enabled) LogMenuKeyState();

        const bool shouldRender = ShouldRenderMainUI();
        static bool renderStateKnown = false;
        static bool previousShouldRender = false;
        const bool renderStateChanged = !renderStateKnown || shouldRender != previousShouldRender;
        if (renderStateChanged) {
            if (shouldRender) RestoreMousePosition();
            renderStateKnown = true;
            previousShouldRender = shouldRender;
            DebugLog::Print("main UI render decision changed: shouldRender=%d menuOpen=%d inGame=%d", shouldRender ? 1 : 0, overlayState.menuOpen.load(std::memory_order_acquire) ? 1 : 0, GameContext::isInGame.load(std::memory_order_acquire) ? 1 : 0);
        }

        const bool worldViewReplaced = ProductExtension::IsWorldViewReplaced();
        static bool previousWorldViewReplaced = false;
        if (worldViewReplaced != previousWorldViewReplaced) {
            previousWorldViewReplaced = worldViewReplaced;
            g_overlayFrameCached = false;
        }

        if (!shouldRender) {
            g_overlayFrameCached = false;
            CursorClipHook::SetOverlayCursorActive(false);
            DiscardHiddenInput(renderStateChanged);
            return nullptr;
        }

        if (ReuseOverlayFrame() && targetReady()) return ImGui::GetDrawData();
        g_overlayFrameCached = false;
        if (!targetReady()) return nullptr;

        newRendererFrame();
        ImGuiIO& io = ImGui::GetIO();
        {
            const std::lock_guard lock(imguiInputMutex);
            ImGui_ImplWin32_NewFrame();
            io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
            UiScale::ApplyToFrame();
            ImGui::NewFrame();
        }

        UiFeedback::BeginFrame(overlayState.uiSounds, overlayState.uiSoundVolume / 100.0f, overlayState.uiSoundPitch / 100.0f);
        g_overlayHasViewers = ProductExtension::Viewers() != nullptr;
        RenderMainUI();
        CursorClipHook::SetOverlayCursorActive(io.MouseDrawCursor);
        // Where the game shows its own pointer, as in the lobby, a drawn one would appear beside it.
        if (io.MouseDrawCursor && SystemCursorVisible()) io.MouseDrawCursor = false;
        UiFeedback::EndFrame();
        ImGui::Render();
        g_overlayFrameCached = true;
        g_nextOverlayRebuild = std::chrono::steady_clock::now() + kOverlayRedrawInterval;
        return ImGui::GetDrawData();
    }

    // Runs the product hooks for a Present; the overlay draws after this.
    void BeginPresent(const ProductPresentFrame& frame) {
        g_scheduledFrame = frame;
        g_frameScheduled = true;
        ProductExtension::OnPresent(frame);
        presentationThread.store(GetCurrentThreadId(), std::memory_order_release);
        // Only the separate product graphics pass can run at an earlier boundary.
        // Fall back here if needed; ImGui always draws at Present above the game UI.
        RenderProductFrame();
    }

    // Before the game's buffers are released or recreated.
    void ForgetPresentation() {
        presentationThread.store(0, std::memory_order_release);
        g_frameScheduled = false;
        productFrameDrawn = false;
        g_overlayFrameCached = false;
        g_d3d11.viewersTarget.Reset();
        g_d3d11.viewersPicture.Reset();
        ProductExtension::OnResize();
    }

    UINT SwapChainFlags(IDXGISwapChain* swapChain) {
        DXGI_SWAP_CHAIN_DESC description{};
        return SUCCEEDED(swapChain->GetDesc(&description)) ? description.Flags : 0;
    }

    // A swap chain created to allow tearing tears when presented without
    // waiting for the display, except in exclusive fullscreen, where DXGI
    // rejects the flag. Fullscreen state is cached between resizes so Present
    // does not query DXGI on every frame.
    UINT TearingPresentFlag(IDXGISwapChain* swapChain, UINT syncInterval) {
        if (!g_d3d11.swapChainAllowsTearing || syncInterval != 0) return 0;
        const auto now = std::chrono::steady_clock::now();
        if (g_d3d11.nextFullscreenCheck.time_since_epoch().count() == 0 || now >= g_d3d11.nextFullscreenCheck) {
            BOOL fullscreen = FALSE;
            g_d3d11.cachedFullscreen = FAILED(swapChain->GetFullscreenState(&fullscreen, nullptr)) || fullscreen != FALSE;
            g_d3d11.nextFullscreenCheck = now + std::chrono::milliseconds(250);
        }
        return g_d3d11.cachedFullscreen ? 0 : DXGI_PRESENT_ALLOW_TEARING;
    }

    bool InitializeD3D11(IDXGISwapChain* swapChain) {
        DXGI_SWAP_CHAIN_DESC description{};
        const HRESULT descriptionResult = swapChain->GetDesc(&description);
        if (FAILED(descriptionResult) || !UsesRenderer(ProductRenderer::D3D11, description.OutputWindow)) return false;

        const HRESULT deviceResult = swapChain->GetDevice(IID_PPV_ARGS(g_d3d11.device.ReleaseAndGetAddressOf()));
        DebugLog::Print("Present initialization: GetDevice result=0x%08lX device=%p", static_cast<unsigned long>(deviceResult), g_d3d11.device.Get());
        if (FAILED(deviceResult)) return false;

        g_d3d11.device->GetImmediateContext(g_d3d11.context.ReleaseAndGetAddressOf());
        DebugLog::Print("Present initialization: context=%p outputWindow=%p size=%ux%u windowed=%d swapEffect=%d", g_d3d11.context.Get(), description.OutputWindow, description.BufferDesc.Width, description.BufferDesc.Height, description.Windowed ? 1 : 0, static_cast<int>(description.SwapEffect));
        InitializeImGui(description.OutputWindow, "DX11", [] { return ImGui_ImplDX11_Init(g_d3d11.device.Get(), g_d3d11.context.Get()); });
        return true;
    }

    bool D3D11TargetReady(IDXGISwapChain* swapChain) {
        if (g_d3d11.renderTargetView) return true;

        ComPtr<ID3D11Texture2D> backBuffer;
        const HRESULT bufferResult = swapChain->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
        HRESULT viewResult = E_POINTER;
        if (SUCCEEDED(bufferResult) && backBuffer) {
            viewResult = g_d3d11.device->CreateRenderTargetView(backBuffer.Get(), nullptr, &g_d3d11.renderTargetView);
        }
        static bool targetResultKnown = false;
        static HRESULT previousBufferResult = S_FALSE;
        static HRESULT previousViewResult = S_FALSE;
        if (!targetResultKnown || bufferResult != previousBufferResult || viewResult != previousViewResult || g_d3d11.renderTargetView) {
            targetResultKnown = true;
            previousBufferResult = bufferResult;
            previousViewResult = viewResult;
            DebugLog::Print("render-target creation: GetBuffer=0x%08lX CreateRenderTargetView=0x%08lX view=%p", static_cast<unsigned long>(bufferResult), static_cast<unsigned long>(viewResult), g_d3d11.renderTargetView.Get());
        }
        return g_d3d11.renderTargetView != nullptr;
    }

    bool TexturesPending(const ImDrawData& drawData) {
        if (!drawData.Textures) return false;
        for (const ImTextureData* texture : *drawData.Textures)
            if (texture->Status != ImTextureStatus_OK) return true;
        return false;
    }

    void DrawOn(ID3D11RenderTargetView* target, ImDrawData* drawData) {
        ID3D11DeviceContext* context = g_d3d11.context.Get();
        ComPtr<ID3D11RenderTargetView> savedRenderTarget;
        ComPtr<ID3D11DepthStencilView> savedDepthStencil;
        context->OMGetRenderTargets(1, &savedRenderTarget, &savedDepthStencil);
        context->OMSetRenderTargets(1, &target, nullptr);
        ImGui_ImplDX11_RenderDrawData(drawData);
        context->OMSetRenderTargets(1, savedRenderTarget.GetAddressOf(), savedDepthStencil.Get());
    }

    // A copy of the screen, still without the overlay, in a texture of its own that shaders can read.
    bool CopyForViewers(ID3D11Texture2D* screen) {
        if (!g_d3d11.viewersPicture) {
            D3D11_TEXTURE2D_DESC description{};
            screen->GetDesc(&description);
            description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
            description.MiscFlags = 0;
            if (FAILED(g_d3d11.device->CreateTexture2D(&description, nullptr, &g_d3d11.viewersPicture)) || FAILED(g_d3d11.device->CreateRenderTargetView(g_d3d11.viewersPicture.Get(), nullptr, &g_d3d11.viewersTarget))) {
                g_d3d11.viewersPicture.Reset();
                return false;
            }
        }
        g_d3d11.context->CopyResource(g_d3d11.viewersPicture.Get(), screen);
        return true;
    }

    // Before the overlay is on the screen, which still shows the game alone then. drawData is null without one.
    void ShowViewers(IDXGISwapChain* swapChain, ImDrawData* drawData) {
        const ProductViewersApi* const viewers = ProductExtension::Viewers();
        if (!viewers || !viewers->wantsPicture()) return;
        ComPtr<ID3D11Texture2D> screen;
        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&screen)))) return;
        if (!drawData) {
            viewers->onPicture(&g_scheduledFrame, screen.Get());
            return;
        }
        if (!CopyForViewers(screen.Get())) return;
        {
            const Audience::Seen seen(*drawData, Audience::Who::Viewers, viewers->hidesMenu() ? BuildConfig::MenuWindowId : nullptr);
            DrawOn(g_d3d11.viewersTarget.Get(), drawData);
        }
        viewers->onPicture(&g_scheduledFrame, g_d3d11.viewersPicture.Get());
    }

    void DrawD3D11Overlay(IDXGISwapChain* swapChain) {
        ImDrawData* drawData = BuildOverlayFrame(ImGui_ImplDX11_NewFrame, [swapChain] { return D3D11TargetReady(swapChain); });
        // The draw pass also uploads new font glyphs, which products may draw outside the overlay's own windows.
        if (drawData && (drawData->CmdListsCount == 0 || drawData->TotalVtxCount == 0) && !TexturesPending(*drawData)) drawData = nullptr;
        ShowViewers(swapChain, drawData);
        if (!drawData) return;

        std::optional<Audience::Seen> seen;
        if (g_overlayHasViewers) seen.emplace(*drawData, Audience::Who::Player);
        DrawOn(g_d3d11.renderTargetView.Get(), drawData);
    }

    UINT SyncInterval(const D3DPRESENT_PARAMETERS& parameters) {
        switch (parameters.PresentationInterval) {
            case D3DPRESENT_INTERVAL_IMMEDIATE:
                return 0;
            case D3DPRESENT_INTERVAL_TWO:
                return 2;
            case D3DPRESENT_INTERVAL_THREE:
                return 3;
            case D3DPRESENT_INTERVAL_FOUR:
                return 4;
            default:
                return 1;
        }
    }

    void ReadD3D9PresentParameters(IDirect3DDevice9* device) {
        ComPtr<IDirect3DSwapChain9> swapChain;
        D3DPRESENT_PARAMETERS parameters{};
        if (FAILED(device->GetSwapChain(0, &swapChain)) || FAILED(swapChain->GetPresentParameters(&parameters))) return;
        g_d3d9.syncInterval = SyncInterval(parameters);
        if (parameters.hDeviceWindow) g_d3d9.deviceWindow = parameters.hDeviceWindow;
    }

    bool InitializeD3D9(IDirect3DDevice9* device, HWND destinationWindow) {
        ReadD3D9PresentParameters(device);
        if (!g_d3d9.deviceWindow) {
            D3DDEVICE_CREATION_PARAMETERS creation{};
            if (SUCCEEDED(device->GetCreationParameters(&creation))) g_d3d9.deviceWindow = creation.hFocusWindow;
        }
        const HWND outputWindow = destinationWindow ? destinationWindow : g_d3d9.deviceWindow;
        if (!UsesRenderer(ProductRenderer::D3D9, outputWindow)) return false;

        g_d3d9.device = device;
        DebugLog::Print("Present initialization: D3D9 device=%p outputWindow=%p syncInterval=%u", device, outputWindow, g_d3d9.syncInterval);
        InitializeImGui(outputWindow, "DX9", [device] { return ImGui_ImplDX9_Init(device); });
        return true;
    }

    // The overlay draws into the back buffer with the fixed-function
    // pipeline; whatever the game left bound is put back afterwards.
    class D3D9OverlayTarget {
    public:
        D3D9OverlayTarget(IDirect3DDevice9* device, IDirect3DSurface9* backBuffer) : device_(device) {
            for (DWORD index = 0; index < savedTargets_.size(); ++index) {
                if (FAILED(device_->GetRenderTarget(index, &savedTargets_[index]))) break;
            }
            device_->GetDepthStencilSurface(&savedDepthStencil_);
            device_->GetViewport(&savedViewport_);
            device_->GetRenderState(D3DRS_SRGBWRITEENABLE, &savedSrgbWrite_);
            device_->GetRenderState(D3DRS_COLORWRITEENABLE, &savedColorWrite_);
            device_->GetSamplerState(0, D3DSAMP_SRGBTEXTURE, &savedSrgbTexture_);

            for (DWORD index = 1; index < savedTargets_.size(); ++index) {
                if (savedTargets_[index]) device_->SetRenderTarget(index, nullptr);
            }
            device_->SetRenderTarget(0, backBuffer);
            device_->SetDepthStencilSurface(nullptr);
            // ImGui's colors and textures are already display-encoded.
            device_->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
            device_->SetRenderState(D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED | D3DCOLORWRITEENABLE_GREEN | D3DCOLORWRITEENABLE_BLUE | D3DCOLORWRITEENABLE_ALPHA);
            device_->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, FALSE);
        }

        ~D3D9OverlayTarget() {
            for (DWORD index = 0; index < savedTargets_.size(); ++index) {
                if (savedTargets_[index]) device_->SetRenderTarget(index, savedTargets_[index].Get());
            }
            device_->SetDepthStencilSurface(savedDepthStencil_.Get());
            device_->SetViewport(&savedViewport_);
            device_->SetRenderState(D3DRS_SRGBWRITEENABLE, savedSrgbWrite_);
            device_->SetRenderState(D3DRS_COLORWRITEENABLE, savedColorWrite_);
            device_->SetSamplerState(0, D3DSAMP_SRGBTEXTURE, savedSrgbTexture_);
        }

        D3D9OverlayTarget(const D3D9OverlayTarget&) = delete;
        D3D9OverlayTarget& operator=(const D3D9OverlayTarget&) = delete;

    private:
        IDirect3DDevice9* device_;
        // D3D9 hardware binds at most four render targets.
        std::array<ComPtr<IDirect3DSurface9>, 4> savedTargets_;
        ComPtr<IDirect3DSurface9> savedDepthStencil_;
        D3DVIEWPORT9 savedViewport_{};
        DWORD savedSrgbWrite_ = FALSE;
        DWORD savedColorWrite_ = 0;
        DWORD savedSrgbTexture_ = FALSE;
    };

    void DrawD3D9Overlay(IDirect3DDevice9* device) {
        // A lost device draws nothing until the game resets it.
        if (device->TestCooperativeLevel() != D3D_OK) return;
        ImDrawData* drawData = BuildOverlayFrame(ImGui_ImplDX9_NewFrame, [] { return true; });
        if (!drawData) return;

        ComPtr<IDirect3DSurface9> backBuffer;
        if (FAILED(device->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &backBuffer))) return;
        D3D9OverlayTarget target(device, backBuffer.Get());
        if (FAILED(device->BeginScene())) return;
        ImGui_ImplDX9_RenderDrawData(drawData);
        device->EndScene();
    }
} // namespace

bool __cdecl HookRuntime::RenderProductFrame() {
    if (GetCurrentThreadId() != presentationThread.load(std::memory_order_acquire) || !g_frameScheduled || drawingProductFrame) return false;
    if (productFrameDrawn) return true;
    drawingProductFrame = true;
    ProductExtension::OnRenderFrame(g_scheduledFrame);
    drawingProductFrame = false;
    productFrameDrawn = true;
    return true;
}

ProductRenderer HookRuntime::Renderer() {
    return g_renderer.load(std::memory_order_acquire);
}

ProductGraphicsDevice __cdecl HookRuntime::GraphicsDevice() {
    switch (g_renderer.load(std::memory_order_acquire)) {
        case ProductRenderer::D3D11:
            return {ProductRenderer::D3D11, g_d3d11.device.Get()};
        case ProductRenderer::D3D9:
            return {ProductRenderer::D3D9, g_d3d9.device.Get()};
        default:
            return {};
    }
}

HRESULT __stdcall HookRuntime::HookedPresent(IDXGISwapChain* swapChain, UINT syncInterval, UINT flags) {
    // An occlusion probe does not start or finish a rendered frame.
    if ((flags & DXGI_PRESENT_TEST) != 0 || g_renderer.load(std::memory_order_acquire) == ProductRenderer::D3D9) return originalPresent(swapChain, syncInterval, flags);
    if (!g_d3d11.device && !InitializeD3D11(swapChain)) return originalPresent(swapChain, syncInterval, flags);
    if (g_d3d11.swapChain.Get() != swapChain) {
        DXGI_SWAP_CHAIN_DESC description{};
        if (FAILED(swapChain->GetDesc(&description)) || !IsGameWindow(description.OutputWindow)) return originalPresent(swapChain, syncInterval, flags);
        // A swap chain made in place of the last one, with no resize before it: what was made on the old one's buffers
        // would be drawn where nothing shows, as a killcam heard but never seen.
        if (g_d3d11.swapChain) {
            DebugLog::Print("Present: swap chain replaced %p -> %p", g_d3d11.swapChain.Get(), swapChain);
            ForgetPresentation();
            g_d3d11.renderTargetView.Reset();
        }
        g_d3d11.swapChain = swapChain;
        g_d3d11.swapChainAllowsTearing = (SwapChainFlags(swapChain) & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) != 0;
        g_d3d11.nextFullscreenCheck = {};
    }

    BeginPresent({sizeof(ProductPresentFrame), {ProductRenderer::D3D11, g_d3d11.device.Get()}, window, swapChain, syncInterval});
    DrawD3D11Overlay(swapChain);
    ProductExtension::OnFrameDrawn(g_scheduledFrame);
    const HRESULT result = originalPresent(swapChain, syncInterval, flags | TearingPresentFlag(swapChain, syncInterval));
    productFrameDrawn = false;
    return result;
}

HRESULT __stdcall HookRuntime::HookedSetFullscreenState(IDXGISwapChain* swapChain, BOOL fullscreen, IDXGIOutput* target) {
    if (g_renderer.load(std::memory_order_acquire) == ProductRenderer::D3D9) return originalSetFullscreenState(swapChain, fullscreen, target);
    DebugLog::Print("hooked SetFullscreenState: swapChain=%p fullscreen=%d target=%p", swapChain, fullscreen ? 1 : 0, target);
    if (swapChain && swapChain == g_d3d11.swapChain.Get()) {
        ForgetPresentation();
        g_d3d11.renderTargetView.Reset();
        g_d3d11.swapChain.Reset();
        g_d3d11.nextFullscreenCheck = {};
    }
    // Flip swap chains with ALLOW_TEARING or FRAME_LATENCY_WAITABLE_OBJECT
    // cannot enter exclusive fullscreen, and DXGI returns DXGI_ERROR_INVALID_CALL
    // when UE3's FD3D11Viewport destructor calls SetFullscreenState(FALSE, NULL)
    // on shutdown. Returning S_OK when already windowed avoids VERIFYD3D11RESULT
    // aborting on exit.
    const UINT flags = swapChain ? SwapChainFlags(swapChain) : 0;
    const bool noExclusiveFullscreen = (flags & (DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING | DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT)) != 0;
    if (!fullscreen && noExclusiveFullscreen) {
        BOOL currentlyFullscreen = FALSE;
        if (SUCCEEDED(swapChain->GetFullscreenState(&currentlyFullscreen, nullptr)) && !currentlyFullscreen) {
            return S_OK;
        }
    }
    const HRESULT result = originalSetFullscreenState(swapChain, fullscreen, target);
    if (!fullscreen && result == DXGI_ERROR_INVALID_CALL) {
        BOOL currentlyFullscreen = FALSE;
        if (noExclusiveFullscreen || (swapChain && SUCCEEDED(swapChain->GetFullscreenState(&currentlyFullscreen, nullptr)) && !currentlyFullscreen)) {
            return S_OK;
        }
    }
    return result;
}

HRESULT __stdcall HookRuntime::HookedResizeBuffers(IDXGISwapChain* swapChain, UINT bufferCount, UINT width, UINT height, DXGI_FORMAT format, UINT swapChainFlags) {
    if (g_renderer.load(std::memory_order_acquire) == ProductRenderer::D3D9) return originalResizeBuffers(swapChain, bufferCount, width, height, format, swapChainFlags);
    DebugLog::Print("hooked ResizeBuffers: swapChain=%p buffers=%u size=%ux%u format=%d flags=0x%X currentView=%p", swapChain, bufferCount, width, height, static_cast<int>(format), swapChainFlags, g_d3d11.renderTargetView.Get());
    ForgetPresentation();
    g_d3d11.swapChain.Reset();
    g_d3d11.renderTargetView.Reset();
    g_d3d11.nextFullscreenCheck = {};
    // DXGI rejects a resize that drops tearing or waitable-object flags the
    // chain was created with.
    const UINT existingFlags = SwapChainFlags(swapChain);
    swapChainFlags |= existingFlags & (DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING | DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT);
    const HRESULT result = originalResizeBuffers(swapChain, bufferCount, width, height, format, swapChainFlags);
    DebugLog::Print("original ResizeBuffers returned 0x%08lX", static_cast<unsigned long>(result));
    return result;
}

HRESULT __stdcall HookRuntime::HookedPresent9(IDirect3DDevice9* device, const RECT* sourceRect, const RECT* destinationRect, HWND destinationWindow, const RGNDATA* dirtyRegion) {
    if (g_renderer.load(std::memory_order_acquire) == ProductRenderer::D3D11) return originalPresent9(device, sourceRect, destinationRect, destinationWindow, dirtyRegion);
    if (!g_d3d9.device && !InitializeD3D9(device, destinationWindow)) return originalPresent9(device, sourceRect, destinationRect, destinationWindow, dirtyRegion);
    // Only the game's device carries the overlay.
    if (device != g_d3d9.device.Get()) return originalPresent9(device, sourceRect, destinationRect, destinationWindow, dirtyRegion);

    BeginPresent({sizeof(ProductPresentFrame), {ProductRenderer::D3D9, device}, window, nullptr, g_d3d9.syncInterval});
    DrawD3D9Overlay(device);
    ProductExtension::OnFrameDrawn(g_scheduledFrame);
    const HRESULT result = originalPresent9(device, sourceRect, destinationRect, destinationWindow, dirtyRegion);
    productFrameDrawn = false;
    return result;
}

HRESULT __stdcall HookRuntime::HookedReset9(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* parameters) {
    if (!g_d3d9.device || device != g_d3d9.device.Get()) return originalReset9(device, parameters);
    DebugLog::Print("hooked D3D9 Reset: device=%p size=%ux%u windowed=%d", device, parameters ? parameters->BackBufferWidth : 0, parameters ? parameters->BackBufferHeight : 0, parameters && parameters->Windowed ? 1 : 0);
    ForgetPresentation();
    // Reset fails while any default-pool resource is alive; ImGui recreates
    // its buffers and font texture on the next frame.
    ImGui_ImplDX9_InvalidateDeviceObjects();
    const HRESULT result = originalReset9(device, parameters);
    if (SUCCEEDED(result)) ReadD3D9PresentParameters(device);
    DebugLog::Print("original D3D9 Reset returned 0x%08lX", static_cast<unsigned long>(result));
    return result;
}

bool HookRuntime::InstallD3D9Hooks() {
    using Direct3DCreate9Fn = IDirect3D9*(WINAPI*)(UINT);
    HMODULE d3d9 = GetModuleHandleW(L"d3d9.dll");
    const auto create = d3d9 ? reinterpret_cast<Direct3DCreate9Fn>(GetProcAddress(d3d9, "Direct3DCreate9")) : nullptr;
    if (!create) return false;

    ComPtr<IDirect3D9> direct3D;
    direct3D.Attach(create(D3D_SDK_VERSION));
    if (!direct3D) return false;

    // A reference device without rasterizer needs no driver and only exposes
    // the device's methods, which every device of the process shares.
    HWND dummyWindow = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
    if (!dummyWindow) return false;
    D3DPRESENT_PARAMETERS parameters{};
    parameters.Windowed = TRUE;
    parameters.SwapEffect = D3DSWAPEFFECT_DISCARD;
    parameters.hDeviceWindow = dummyWindow;
    ComPtr<IDirect3DDevice9> device;
    const HRESULT deviceResult = direct3D->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_NULLREF, dummyWindow, D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_DISABLE_DRIVER_MANAGEMENT, &parameters, &device);
    if (SUCCEEDED(deviceResult)) {
        // IDirect3DDevice9 vtable: Reset is slot 16 and Present slot 17.
        void** methods = *reinterpret_cast<void***>(device.Get());
        originalReset9 = reinterpret_cast<IDirect3DDevice9_Reset_t>(methods[16]);
        originalPresent9 = reinterpret_cast<IDirect3DDevice9_Present_t>(methods[17]);
    }
    device.Reset();
    DestroyWindow(dummyWindow);
    DebugLog::Print("D3D9 method lookup: CreateDevice=0x%08lX Present=%p Reset=%p", static_cast<unsigned long>(deviceResult), reinterpret_cast<void*>(originalPresent9), reinterpret_cast<void*>(originalReset9));
    if (FAILED(deviceResult)) return false;

    DetourTransaction transaction("D3D9 graphics");
    transaction.Attach(&originalPresent9, HookedPresent9);
    transaction.Attach(&originalReset9, HookedReset9);
    return transaction.Commit();
}
