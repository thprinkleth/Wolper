#include "ReadableScreen.h"

#include <windows.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstddef>

#include "src/Hooks/DetourTransaction.h"

namespace {
    using CreateSwapChainFn = HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);

    CreateSwapChainFn g_createSwapChain = nullptr;
    bool (*g_wanted)() = nullptr;

    HRESULT STDMETHODCALLTYPE CreateSwapChain(IDXGIFactory* factory, IUnknown* device, DXGI_SWAP_CHAIN_DESC* description, IDXGISwapChain** swapChain) {
        if (description && g_wanted()) {
            DXGI_SWAP_CHAIN_DESC readable = *description;
            readable.BufferUsage |= DXGI_USAGE_SHADER_INPUT;
            if (const HRESULT result = g_createSwapChain(factory, device, &readable, swapChain); SUCCEEDED(result)) return result;
        }
        return g_createSwapChain(factory, device, description, swapChain);
    }
} // namespace

namespace Capture {
    void MakeScreenReadable(bool (*const wanted)()) {
        Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;
        g_wanted = wanted;
        // Behind the three methods of IUnknown, four of IDXGIObject and three of IDXGIFactory. All factories share it.
        constexpr std::size_t slot = 10;
        g_createSwapChain = reinterpret_cast<CreateSwapChainFn>((*reinterpret_cast<void***>(factory.Get()))[slot]);
        DetourTransaction transaction("Swap chain creation");
        transaction.Attach(&g_createSwapChain, CreateSwapChain);
        transaction.Commit();
    }
} // namespace Capture
