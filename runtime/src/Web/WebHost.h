#pragma once

#include <webgpu/webgpu.h>

#include <functional>

// The browser page's WebGPU device and ImGui, drawn on #canvas on the browser's main thread.
namespace Web {
    struct Frame {
        WGPUDevice device = nullptr;
        WGPUQueue queue = nullptr;
        WGPUTextureView target = nullptr;
        WGPUTextureFormat format = WGPUTextureFormat_Undefined;
        int width = 0;
        int height = 0;
    };

    struct Callbacks {
        // Once the device is ready, before the first frame.
        std::function<void(WGPUDevice device)> ready;
        // Every animation frame, between ImGui::NewFrame and ImGui::Render.
        std::function<void(const Frame& frame)> build;
        // After the ImGui frame is built: work recorded before ImGui draws over the target.
        std::function<void(WGPUCommandEncoder encoder, const Frame& frame)> render;
    };

    // Asks the browser for the device and returns; the callbacks then run from the page's event loop.
    void Run(Callbacks callbacks);

    // Whether the device takes BC-compressed textures (desktop GPUs).
    bool HasCompressedTextures();

    // The page's device and queue once ready, else null. Browser main thread.
    WGPUDevice Device();
    WGPUQueue Queue();

    // Runs `begin` at each frame's start, before build, and `end` once the ImGui frame is built, before the page's own
    // work is submitted. Browser main thread.
    void AddFrameHooks(std::function<void()> begin, std::function<void()> end);
} // namespace Web
