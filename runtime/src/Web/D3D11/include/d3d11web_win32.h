#pragma once

// The Win32 and COM basics the Direct3D 11 headers of this folder are written in, for the browser build only.

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

using BYTE = std::uint8_t;
using UINT8 = std::uint8_t;
using INT8 = std::int8_t;
using UINT16 = std::uint16_t;
using INT = int;
using UINT = unsigned int;
using UINT32 = std::uint32_t;
using INT32 = std::int32_t;
using BOOL = int;
using LONG = std::int32_t;
using ULONG = std::uint32_t;
using DWORD = std::uint32_t;
using WORD = std::uint16_t;
using FLOAT = float;
using HRESULT = std::int32_t;
using SIZE_T = std::size_t;
using UINT64 = std::uint64_t;
using INT64 = std::int64_t;
using ULONGLONG = std::uint64_t;
using LONGLONG = std::int64_t;
using LPCSTR = const char*;
using LPSTR = char*;
using LPCVOID = const void*;
using LPVOID = void*;
using WCHAR = wchar_t;
using HANDLE = void*;
using HMODULE = void*;

#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

#define STDMETHODCALLTYPE
#define WINAPI

constexpr HRESULT S_OK = 0;
constexpr HRESULT S_FALSE = 1;
constexpr HRESULT E_NOTIMPL = static_cast<HRESULT>(0x80004001u);
constexpr HRESULT E_NOINTERFACE = static_cast<HRESULT>(0x80004002u);
constexpr HRESULT E_POINTER = static_cast<HRESULT>(0x80004003u);
constexpr HRESULT E_FAIL = static_cast<HRESULT>(0x80004005u);
constexpr HRESULT E_OUTOFMEMORY = static_cast<HRESULT>(0x8007000Eu);
constexpr HRESULT E_INVALIDARG = static_cast<HRESULT>(0x80070057u);

#define SUCCEEDED(hr) (static_cast<HRESULT>(hr) >= 0)
#define FAILED(hr) (static_cast<HRESULT>(hr) < 0)

struct GUID {
    std::uint32_t Data1;
    std::uint16_t Data2;
    std::uint16_t Data3;
    std::uint8_t Data4[8];
    friend bool operator==(const GUID& a, const GUID& b) {
        return std::memcmp(&a, &b, sizeof(GUID)) == 0;
    }
};

using IID = GUID;
using REFIID = const IID&;
using REFGUID = const GUID&;

struct RECT {
    LONG left;
    LONG top;
    LONG right;
    LONG bottom;
};

union LARGE_INTEGER {
    struct {
        DWORD LowPart;
        LONG HighPart;
    };
    LONGLONG QuadPart;
};

// Interface ids come from the interface types themselves: no compiler support for __declspec(uuid) is needed.
template<class Interface>
struct D3D11WebInterfaceId;

#define D3D11WEB_INTERFACE_ID(Interface, number)                                                                                             \
    template<>                                                                                                                               \
    struct D3D11WebInterfaceId<Interface> {                                                                                                  \
        static constexpr GUID value{0xd3d11000u + (number), 0x5745, 0x4257, {0x9a, 0x11, 0, 0, 0, 0, 0, static_cast<std::uint8_t>(number)}}; \
    };

#define __uuidof(type) (D3D11WebInterfaceId<std::remove_cv_t<type>>::value)

struct IUnknown {
    virtual HRESULT QueryInterface(REFIID id, void** object) = 0;
    virtual ULONG AddRef() = 0;
    virtual ULONG Release() = 0;

protected:
    virtual ~IUnknown() = default;
};

D3D11WEB_INTERFACE_ID(IUnknown, 0)
