#pragma once

// Direct3D 11 over WebGPU for the browser build (runtime/src/Web/D3D11/README.md).

#include <webgpu/webgpu.h>

#include <cstdint>
#include <string>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11ShaderResourceView;

namespace D3D11Web {
    // The device over the page's WebGPU device, with one reference for the caller. Main thread; once. It hooks the
    // page's frames (Web::AddFrameHooks): what the immediate context recorded is submitted before ImGui draws.
    ID3D11Device* CreateDevice(WGPUDevice device);
    // The view ImGui's WebGPU renderer draws for a shader resource view (ImTextureID on the web). Main thread.
    WGPUTextureView ImGuiTexture(ID3D11ShaderResourceView* view);
    // Grows each time draws the immediate context left out can be made: their pipeline has compiled, or a new frame
    // brings translation time again (Context::PipelineFor). A picture drawn only when something changes is owed
    // another draw when this grows. Main thread.
    std::uint64_t DrawsOwed(ID3D11DeviceContext* context);

    // The ahead-of-time compiled shaders D3DCompile serves (Hlsl.cpp): recording what is asked instead, for the
    // build's bake, and writing it out as JSON.
    void RecordShaderRequests();
    bool WriteShaderRequests(const std::string& path);
} // namespace D3D11Web
