#pragma once

#include <cstdint>
#include <vector>
#include <windows.h>

#include <dxgi.h>

#include "ext/imgui/imgui.h"

struct ID3D11Texture2D;

using ProductExtensionDrawRailGlyphFn = void(__cdecl*)(ImDrawList*, ImVec2, float, ImU32);
using ProductExtensionRenderOverlayFn = void(__cdecl*)(ImGuiContext*, ImGuiMemAllocFunc, ImGuiMemFreeFunc, void*, bool);
using ProductExtensionHandleWndProcFn = bool(__cdecl*)(UINT, WPARAM, LPARAM);

enum class ProductRenderer : std::uint32_t {
    None,
    D3D11,
    D3D9,
};

// The game's graphics device, borrowed from the overlay owner: an ID3D11Device
// with D3D11, an IDirect3DDevice9 with D3D9, null before the first Present.
struct ProductGraphicsDevice {
    ProductRenderer renderer;
    IUnknown* device;
};

// The frame being presented, passed on the presentation thread.
struct ProductPresentFrame {
    std::uint32_t structSize;
    ProductGraphicsDevice graphics;
    HWND window;
    // D3D11 only; null with D3D9.
    IDXGISwapChain* swapChain;
    UINT syncInterval;
};

// The host's view of one frame, passed to every product once per frame.
struct ProductFrameUpdate {
    std::uint32_t structSize;
    // Increases every frame; repeated deliveries of one frame share it.
    std::uint64_t sequence;
    HWND hostWindow;
    WNDPROC hostWindowProc;
    bool menuOpen;
    bool foreground;
    bool hostMatchStarted;
};

// Services that the overlay owner gives every module it dispatches to.
struct ProductHostApi {
    std::uint32_t structSize;
    // Draws the separate product graphics pass, excluding ImGui, ahead of
    // Present. Only succeeds on the active presentation thread; drawing is
    // idempotent until the next Present.
    bool(__cdecl* renderFrame)();
    // Called on the game thread when a product replaced engine objects during
    // a Tick dispatch, so the host does not forward that Tick.
    void(__cdecl* notifyEngineObjectsInvalidated)();
    // The device that overlay textures are created on. Presentation thread.
    ProductGraphicsDevice(__cdecl* graphicsDevice)();
};

// One product. isReady is required; every other callback may be null.
struct ProductExtensionApi {
    std::uint32_t structSize;
    std::uint32_t apiVersion;
    std::uint32_t productFlag;
    int tabId;
    int railGlyph;
    const char* tabLabel;
    ProductExtensionDrawRailGlyphFn drawRailGlyph;

    bool(__cdecl* isReady)();
    void(__cdecl* onFrameUpdate)(const ProductFrameUpdate*);
    // Once per frame, inside the first actor Tick the game sends to script.
    void(__cdecl* onGameTick)();
    void(__cdecl* onPresent)(const ProductPresentFrame*);
    void(__cdecl* onResize)();
    ProductExtensionHandleWndProcFn handleWndProc;
    bool(__cdecl* shouldRenderOverlay)();
    bool(__cdecl* shouldCaptureInput)();
    ProductExtensionRenderOverlayFn renderOverlay;
    std::uint32_t(__cdecl* renderTab)(ImGuiContext*, int, ImGuiMemAllocFunc, ImGuiMemFreeFunc, void*);
    std::uint32_t(__cdecl* renderKeybinds)(ImGuiContext*, int, ImGuiMemAllocFunc, ImGuiMemFreeFunc, void*);
    void(__cdecl* onRenderFrame)(const ProductPresentFrame*);
    // The overlay is drawn: the back buffer is what the player is about to see.
    void(__cdecl* onFrameDrawn)(const ProductPresentFrame*);
};

// A product that shows the game to others while it is played, such as a live
// stream. The overlay owner then draws the overlay a second time, as they are
// meant to see it. All are called on the presentation thread. An owner that
// does not know this never calls it, so it needs no new version of the API.
struct ProductViewersApi {
    std::uint32_t structSize;
    // Whether the product takes a picture of the frame being presented.
    bool(__cdecl* wantsPicture)();
    // That picture, which is only there during the call.
    void(__cdecl* onPicture)(const ProductPresentFrame*, ID3D11Texture2D*);
    bool(__cdecl* hidesNames)();
    bool(__cdecl* hidesMenu)();
};

// One loaded Wolper module, from its WolperQueryModule export.
struct ProductModuleApi {
    std::uint32_t structSize;
    std::uint32_t apiVersion;
    // The module's products in registration order; null past the last.
    const ProductExtensionApi*(__cdecl* product)(std::uint32_t index);
    // Called by the overlay owner before it dispatches to the module.
    void(__cdecl* attachHost)(const ProductHostApi* host);
};

using QueryProductModuleFn = const ProductModuleApi*(__cdecl*)();

namespace ProductExtension {
    inline constexpr std::uint32_t ApiVersion = 12;
    inline constexpr std::uint32_t Rendered = 1u << 0;
    inline constexpr std::uint32_t Rebinding = 1u << 1;
    inline constexpr std::uint32_t CloseMenu = 1u << 2;
    // The tab lays out in columns: the menu widens while it shows. A host that
    // does not know this bit keeps its normal width, so it needs no new version.
    inline constexpr std::uint32_t WidePage = 1u << 3;

    struct Tab {
        int id;
        int glyph;
        const char* label;
        ProductExtensionDrawRailGlyphFn drawGlyph;
    };

    bool RegisterBuiltIn(const ProductExtensionApi* api);
    const ProductModuleApi* ModuleApi();
    // Makes this module the overlay owner and the host of every module.
    void BecomeHost();
    void Refresh(bool force = false);
    void UpdateFrame(HWND window, WNDPROC windowProc, bool menuOpen, bool foreground, bool hostMatchStarted);
    void OnGameTick();

    // Host services, usable from any module once the owner attached it.
    bool RenderHostFrame();
    void NotifyEngineObjectsInvalidated();
    bool ConsumeEngineObjectsInvalidated();
    ProductGraphicsDevice GraphicsDevice();
    // Cross-module process-local state for products replacing the live world view.
    void SetWorldViewReplaced(std::uint32_t productFlag, bool replaced);
    bool IsWorldViewReplaced();
    // For the one product that shows the game to others: from any thread, null
    // once it no longer does. The struct has to stay for good, since the
    // presentation thread may still be using it.
    void SetViewers(const ProductViewersApi* viewers);
    // Null while nobody else watches.
    const ProductViewersApi* Viewers();
    bool NamesHiddenFromViewers();
    // False while the overlay belongs to a module from before there were viewers.
    bool OwnerKnowsViewers();

    void OnRenderFrame(const ProductPresentFrame& frame);
    void OnPresent(const ProductPresentFrame& frame);
    void OnFrameDrawn(const ProductPresentFrame& frame);
    void OnResize();
    bool HandleWndProc(UINT message, WPARAM wParam, LPARAM lParam);

    std::vector<Tab> Tabs();
    bool RenderTab(int tabId, ImGuiContext* context, int accent, bool* widePage, bool* rebinding);
    // A product with rows for the Keybinds page. One without a page of its own has a negative tab id.
    struct KeyList {
        Tab product;
        decltype(ProductExtensionApi::renderKeybinds) render;
    };
    std::vector<KeyList> KeyLists();
    // Returns whether one of its keys waits for a new one.
    bool RenderKeyList(const KeyList& list, ImGuiContext* context, int accent);
    bool ShouldRenderOverlays();
    bool ShouldCaptureInput();
    void RenderOverlays(int activeSection);
} // namespace ProductExtension
