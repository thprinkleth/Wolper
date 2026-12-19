#pragma once

#include <windows.h>
#include <d3d9.h>
#include <dxgi.h>
#include <mutex>
#include "SDK.hpp"
#include "src/Runtime/ProductExtension.h"

using IDXGISwapChain_Present_t = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT);
using IDXGISwapChain_SetFullscreenState_t = HRESULT(__stdcall*)(IDXGISwapChain*, BOOL, IDXGIOutput*);
using IDXGISwapChain_ResizeBuffers_t = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using IDirect3DDevice9_Present_t = HRESULT(__stdcall*)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
using IDirect3DDevice9_Reset_t = HRESULT(__stdcall*)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
using ProcessEvent_t = void (*)(UObject*, UFunction*, const void*, __int64);

// The generated SDK's UObject::ProcessEvent calls the original through this
// global name, so it stays outside HookRuntime.
inline ProcessEvent_t ProcessEventOriginal = nullptr;

// The overlay-runtime owner's hooks and the state they share. A companion
// module only mirrors the owner's window and window procedure from each frame.
namespace HookRuntime {
    extern IDXGISwapChain_Present_t originalPresent;
    extern IDXGISwapChain_SetFullscreenState_t originalSetFullscreenState;
    extern IDXGISwapChain_ResizeBuffers_t originalResizeBuffers;
    extern IDirect3DDevice9_Present_t originalPresent9;
    extern IDirect3DDevice9_Reset_t originalReset9;

    extern HWND window;
    extern WNDPROC originalWndProc;
    // The procedure the game itself sets on its window, or null when the
    // signature is not found. The window class's procedure is only a stub.
    extern WNDPROC gameWndProc;

    // True after Present creates the graphics and ImGui backends.
    extern bool graphicsInitialized;

    // The window thread queues ImGui input events while the presentation
    // thread drains or discards them. Never hold it while waiting on the game.
    // Recursive because the ImGui handler's ReleaseCapture sends
    // WM_CAPTURECHANGED straight back into the window hook on the same thread.
    extern std::recursive_mutex imguiInputMutex;

    // Handles overlay input before forwarding unhandled window messages.
    LRESULT __stdcall WndProc(HWND hWnd, UINT uMsg, WPARAM wParam, LPARAM lParam);
    // Dispatches game lifecycle events before calling the original ProcessEvent.
    void HookedProcessEvent(void* pObject, void* pFunction, void* pParms, __int64 pResult);

    // The game renders with D3D11 or D3D9. Both are hooked, and the first
    // Present to the game window decides which one the overlay draws with.
    // Each Present completes any pending product graphics pass and always
    // draws ImGui above the game UI before forwarding it.
    HRESULT __stdcall HookedPresent(IDXGISwapChain* pSwapChain, UINT SyncInterval, UINT Flags);
    // Releases back-buffer references before fullscreen changes or shutdown
    // and keeps windowed flip/tearing swap chains from failing exit teardown.
    HRESULT __stdcall HookedSetFullscreenState(IDXGISwapChain* pSwapChain, BOOL Fullscreen, IDXGIOutput* pTarget);
    // Releases and recreates graphics resources around swap-chain resizing.
    HRESULT __stdcall HookedResizeBuffers(IDXGISwapChain* pSwapChain, UINT BufferCount, UINT Width, UINT Height, DXGI_FORMAT NewFormat, UINT SwapChainFlags);
    HRESULT __stdcall HookedPresent9(IDirect3DDevice9* device, const RECT* sourceRect, const RECT* destinationRect, HWND destinationWindow, const RGNDATA* dirtyRegion);
    // Releases the overlay's default-pool resources, which D3D9 requires
    // before a device reset (resizing, fullscreen changes, a lost device).
    HRESULT __stdcall HookedReset9(IDirect3DDevice9* device, D3DPRESENT_PARAMETERS* parameters);
    // Detours IDirect3DDevice9 Present and Reset, found through a temporary
    // device. Needs d3d9.dll to be loaded.
    bool InstallD3D9Hooks();

    // Draws the product graphics pass ahead of Present when called on the
    // presentation thread; returns whether it is drawn for this frame.
    bool __cdecl RenderProductFrame();
    // The renderer a Present to the game window chose, or None before that.
    ProductRenderer Renderer();
    // The game's device once a Present chose the renderer. Presentation thread.
    ProductGraphicsDevice __cdecl GraphicsDevice();
} // namespace HookRuntime
