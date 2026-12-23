#include "MenuLogo.h"

#include <algorithm>
#include <vector>
#include <wincodec.h>

#include "src/Overlay/OverlayTexture.h"
#include "src/Runtime/ModuleState.h"

namespace {
    constexpr wchar_t kLogoResource[] = L"WOLPERLOGO";
    // Twice the toolbar's: sharp on a larger interface, and still enough pixels for its thin lines not to break up.
    constexpr UINT kLoadedHeight = 60;

    OverlayTexture g_logo;
    IUnknown* g_logoDevice = nullptr;
    IWICImagingFactory* g_factory = nullptr;
    int g_width = 0;
    int g_height = 0;
    bool g_attempted = false;
    bool g_comInitialized = false;

    template<typename T>
    void Release(T*& object) {
        if (!object) return;
        object->Release();
        object = nullptr;
    }

    bool EnsureImagingFactory() {
        if (g_factory) return true;

        const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        g_comInitialized = SUCCEEDED(comResult);
        if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE) return false;

        return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_factory)));
    }

    OverlayTexture Load() {
        if (!ModuleState::module || !EnsureImagingFactory()) {
            return {};
        }

        HRSRC resource = FindResourceW(ModuleState::module, kLogoResource, MAKEINTRESOURCEW(10));
        if (!resource) return {};

        const DWORD resourceSize = SizeofResource(ModuleState::module, resource);
        HGLOBAL loadedResource = LoadResource(ModuleState::module, resource);
        const void* resourceBytes = loadedResource ? LockResource(loadedResource) : nullptr;
        if (!resourceBytes || resourceSize == 0) return {};

        IWICStream* stream = nullptr;
        IWICBitmapDecoder* decoder = nullptr;
        IWICBitmapFrameDecode* frame = nullptr;
        IWICFormatConverter* blended = nullptr;
        IWICBitmapScaler* scaler = nullptr;
        IWICFormatConverter* converter = nullptr;

        HRESULT result = g_factory->CreateStream(&stream);
        if (SUCCEEDED(result)) {
            result = stream->InitializeFromMemory(static_cast<BYTE*>(const_cast<void*>(resourceBytes)), resourceSize);
        }
        if (SUCCEEDED(result)) {
            result = g_factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder);
        }
        if (SUCCEEDED(result)) result = decoder->GetFrame(0, &frame);
        UINT width = 0;
        UINT height = 0;
        if (SUCCEEDED(result)) result = frame->GetSize(&width, &height);
        if (SUCCEEDED(result) && (width == 0 || height == 0)) result = E_FAIL;

        // Scaled with its alpha multiplied in, or the clear pixels' colour would darken the edges.
        if (SUCCEEDED(result)) result = g_factory->CreateFormatConverter(&blended);
        if (SUCCEEDED(result)) {
            result = blended->Initialize(frame, GUID_WICPixelFormat32bppPRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
        }
        if (SUCCEEDED(result)) result = g_factory->CreateBitmapScaler(&scaler);
        if (SUCCEEDED(result)) {
            if (height > kLoadedHeight) {
                width = (std::max)(1u, (width * kLoadedHeight + height / 2) / height);
                height = kLoadedHeight;
            }
            result = scaler->Initialize(blended, width, height, WICBitmapInterpolationModeFant);
        }
        if (SUCCEEDED(result)) result = g_factory->CreateFormatConverter(&converter);
        if (SUCCEEDED(result)) {
            result = converter->Initialize(scaler, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);
        }

        std::vector<BYTE> pixels;
        if (SUCCEEDED(result)) {
            pixels.resize(static_cast<size_t>(width) * height * 4);
            result = converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(pixels.size()), pixels.data());
        }

        OverlayTexture texture;
        if (SUCCEEDED(result)) texture = OverlayTexture::Create(pixels.data(), width, height);
        if (texture) {
            g_width = static_cast<int>(width);
            g_height = static_cast<int>(height);
        }

        Release(converter);
        Release(scaler);
        Release(blended);
        Release(frame);
        Release(decoder);
        Release(stream);
        return texture;
    }
} // namespace

namespace MenuLogo {
    ImTextureID Get(int* outWidth, int* outHeight) {
        // Reload if the device was recreated (e.g. after a swap-chain reset).
        IUnknown* device = OverlayTexture::CurrentDevice();
        if (device && g_logoDevice != device) {
            g_logo.Reset();
            g_logoDevice = device;
            g_attempted = false;
        }
        if (!g_attempted && device) {
            g_logo = Load();
            g_attempted = true;
        }

        if (outWidth) *outWidth = g_width;
        if (outHeight) *outHeight = g_height;
        return g_logo.Id();
    }

    void Shutdown() {
        g_logo.Reset();
        Release(g_factory);
        g_logoDevice = nullptr;
        g_attempted = false;
        g_width = 0;
        g_height = 0;
        if (g_comInitialized) {
            CoUninitialize();
            g_comInitialized = false;
        }
    }
} // namespace MenuLogo
