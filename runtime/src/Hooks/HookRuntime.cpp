#include "HookRuntime.h"

namespace HookRuntime {
    IDXGISwapChain_Present_t originalPresent = nullptr;
    IDXGISwapChain_SetFullscreenState_t originalSetFullscreenState = nullptr;
    IDXGISwapChain_ResizeBuffers_t originalResizeBuffers = nullptr;
    IDirect3DDevice9_Present_t originalPresent9 = nullptr;
    IDirect3DDevice9_Reset_t originalReset9 = nullptr;

    HWND window = nullptr;
    WNDPROC originalWndProc = nullptr;
    WNDPROC gameWndProc = nullptr;

    bool graphicsInitialized = false;

    std::recursive_mutex imguiInputMutex;
} // namespace HookRuntime
