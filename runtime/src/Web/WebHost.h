#pragma once

#include <webgpu/webgpu.h>

#include <functional>

// The browser page's WebGPU device and ImGui, drawn on #canvas on the browser's main thread.
namespace Web {
    struct Callbacks {
        // Once the device is ready, before the first frame.
        std::function<void(WGPUDevice device)> ready;
        // Every animation frame, between ImGui::NewFrame and ImGui::Render.
        std::function<void()> build;
    };

    // Asks the browser for the device and returns; the callbacks then run from the page's event loop.
    void Run(Callbacks callbacks);

    // Whether the device takes BC-compressed textures (desktop GPUs).
    bool HasCompressedTextures();

    // The page's device and queue once ready, else null. Browser main thread.
    WGPUDevice Device();
    WGPUQueue Queue();

    // Runs `begin` at each frame's start, before build, and `end` once the ImGui frame is built, before the page's own
    // work is submitted. `end` says whether it drew anything ImGui may show. Browser main thread.
    void AddFrameHooks(std::function<void()> begin, std::function<bool()> end);
} // namespace Web
