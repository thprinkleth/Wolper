#pragma once

#include "d3d11.h"

enum D3D11_1_CREATE_DEVICE_CONTEXT_STATE_FLAG {
    D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED = 0x1
};

struct ID3DDeviceContextState : ID3D11DeviceChild {};

struct ID3D11DeviceContext1 : ID3D11DeviceContext {
    virtual void DiscardView(ID3D11View* view) = 0;
    virtual void SwapDeviceContextState(ID3DDeviceContextState* state, ID3DDeviceContextState** previous) = 0;
};

struct ID3D11Device1 : ID3D11Device {
    virtual HRESULT CreateDeviceContextState(UINT flags, const D3D_FEATURE_LEVEL* levels, UINT levelCount, UINT sdkVersion, REFIID emulatedInterface, D3D_FEATURE_LEVEL* chosen, ID3DDeviceContextState** state) = 0;
};

D3D11WEB_INTERFACE_ID(ID3DDeviceContextState, 22)
D3D11WEB_INTERFACE_ID(ID3D11DeviceContext1, 23)
D3D11WEB_INTERFACE_ID(ID3D11Device1, 24)
