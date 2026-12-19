#pragma once

// WIC's imaging factory in name only, for the browser build: images decode with stb there, and code shared with Windows
// creates and passes its factory as on Windows, through CoCreateInstance, which hands out a stand-in.

#include <type_traits>

#include "d3d11web_win32.h"

struct IWICImagingFactory : IUnknown {};

D3D11WEB_INTERFACE_ID(IWICImagingFactory, 40)

inline constexpr GUID CLSID_WICImagingFactory{0xcacaf262u, 0x9370, 0x4615, {0xa1, 0x3b, 0x9f, 0x55, 0x39, 0xda, 0x4c, 0x0a}};
constexpr DWORD CLSCTX_INPROC_SERVER = 0x1;

namespace D3D11Web {
    class ImagingFactory final : public IWICImagingFactory {
    public:
        HRESULT QueryInterface(REFIID id, void** out) override {
            if (id != __uuidof(IWICImagingFactory) && id != __uuidof(IUnknown)) return E_NOINTERFACE;
            *out = this;
            return S_OK;
        }
        ULONG AddRef() override {
            return 1;
        }
        ULONG Release() override {
            return 1;
        }
    };
} // namespace D3D11Web

inline HRESULT CoCreateInstance(REFGUID classId, IUnknown*, DWORD, REFIID id, void** out) {
    static D3D11Web::ImagingFactory factory;
    if (!out) return E_POINTER;
    *out = nullptr;
    if (!(classId == CLSID_WICImagingFactory)) return E_NOINTERFACE;
    return factory.QueryInterface(id, out);
}

template<class T>
void** D3D11WebPpvArgs(T** pointer) {
    return reinterpret_cast<void**>(pointer);
}

#define IID_PPV_ARGS(pointer) __uuidof(std::remove_pointer_t<std::remove_pointer_t<decltype(pointer)>>), D3D11WebPpvArgs(pointer)
