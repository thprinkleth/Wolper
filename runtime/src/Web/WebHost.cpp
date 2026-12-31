#include "src/Web/WebHost.h"

#include <emscripten/emscripten.h>
#include <emscripten/html5.h>
#include <GLFW/glfw3.h>
#include <GLFW/emscripten_glfw3.h>

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <utility>
#include <vector>

#include "ext/imgui/imgui.h"
#include "ext/imgui/imgui_internal.h"
#include "ext/imgui/web/imgui_impl_glfw.h"
#include "ext/imgui/web/imgui_impl_wgpu.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiFeedback.h"
#include "src/Overlay/UiScale.h"
#include "src/State/OverlayState.h"

// KeptPipelines.js
extern "C" void wolper_keep_pipelines(WGPUDevice device);

namespace Web {
    namespace {
        constexpr const char* Canvas = "#canvas";

        struct Host {
            Callbacks callbacks;
            WGPUInstance instance = nullptr;
            WGPUAdapter adapter = nullptr;
            WGPUDevice device = nullptr;
            WGPUQueue queue = nullptr;
            WGPUSurface surface = nullptr;
            WGPUSurfaceConfiguration configuration{};
            GLFWwindow* window = nullptr;
            ImU32 nextUnconvertedEvent = 0;
            double lastFrameTime = 0; // The browser's time of the last frame drawn, in milliseconds.
            bool compressedTextures = false;
            std::vector<std::function<void()>> frameBegins;
            std::vector<std::function<bool()>> frameEnds;
            std::vector<std::byte> interfaceShown; // What ImGui drew on the canvas last, and what it draws this frame.
            std::vector<std::byte> interfaceNow;
            double shownAt = 0; // The browser's time of the last frame put on the canvas, in milliseconds.
        };

        Host host;

        WGPUStringView Text(const char* text) {
            return {text, WGPU_STRLEN};
        }

        void Fail(const char* what, WGPUStringView message) {
            std::fprintf(stderr, "%s: %.*s\n", what, static_cast<int>(message.length), message.data ? message.data : "");
        }

        // The 3D view can't go on: the page says so (Module.onGraphicsFailed) rather than leave a frozen picture.
        void Stop(const char* what, WGPUStringView message) {
            Fail(what, message);
            EM_ASM({
                if (Module.onGraphicsFailed) Module.onGraphicsFailed();
            });
        }

        // The menu's faces and style, as the overlay sets them up in game (CommonImGuiInit). Segoe UI isn't the
        // page's to read, so Selawik, made to its measures, stands in (ext/fonts/selawik, embedded at /fonts).
        void SetUpMenuLook() {
            ImGuiIO& io = ImGui::GetIO();
            ImFontConfig fontConfig;
            fontConfig.OversampleH = 3;
            fontConfig.OversampleV = 1;
            fontConfig.PixelSnapH = false;
            constexpr float FontSize = 17.0f;
            if (!io.Fonts->AddFontFromFileTTF("/fonts/selawksb.ttf", FontSize, &fontConfig, io.Fonts->GetGlyphRangesDefault())) io.Fonts->AddFontDefault();
            if (io.Fonts->Fonts.Size == OverlayMenuTheme::kStrongFontIndex) io.Fonts->AddFontFromFileTTF("/fonts/selawkb.ttf", FontSize, &fontConfig, io.Fonts->GetGlyphRangesDefault());
            OverlayMenuTheme::ApplyMenuStyle(overlayState.uiAccent);
        }

        // GLFW keeps the canvas the page's size in CSS pixels and its buffer in the screen's pixels, which the
        // surface follows.
        bool FollowCanvasSize() {
            int width = 0, height = 0;
            glfwGetFramebufferSize(host.window, &width, &height);
            if (width <= 0 || height <= 0) return false;
            if (static_cast<std::uint32_t>(width) == host.configuration.width && static_cast<std::uint32_t>(height) == host.configuration.height) return true;
            host.configuration.width = static_cast<std::uint32_t>(width);
            host.configuration.height = static_cast<std::uint32_t>(height);
            wgpuSurfaceConfigure(host.surface, &host.configuration);
            host.interfaceShown.clear();
            return true;
        }

        // GLFW measures the page in CSS pixels, the menus the picture in its own pixels as in game, which UiScale
        // then turns into interface units. ImGui can hold a pointer event back for a later frame, so each is
        // converted once.
        void InScreenPixels() {
            ImGuiContext& context = *ImGui::GetCurrentContext();
            ImGuiIO& io = context.IO;
            const ImVec2 ratio = io.DisplayFramebufferScale;
            io.DisplaySize = ImVec2(static_cast<float>(host.configuration.width), static_cast<float>(host.configuration.height));
            io.DisplayFramebufferScale = ImVec2(1.0f, 1.0f);
            for (ImGuiInputEvent& event : context.InputEventsQueue) {
                if (event.EventId < host.nextUnconvertedEvent || event.Type != ImGuiInputEventType_MousePos) continue;
                const ImVec2 position(event.MousePos.PosX, event.MousePos.PosY);
                if (!ImGui::IsMousePosValid(&position)) continue;
                event.MousePos.PosX *= ratio.x;
                event.MousePos.PosY *= ratio.y;
            }
            if (!context.InputEventsQueue.empty()) host.nextUnconvertedEvent = context.InputEventsQueue.back().EventId + 1;
        }

        // Whether ImGui draws anything else than what the canvas shows, textures aside.
        bool InterfaceChanged(const ImDrawData& drawn) {
            std::vector<std::byte>& now = host.interfaceNow;
            now.clear();
            const auto add = [&now](const void* data, std::size_t size) {
                const auto* bytes = static_cast<const std::byte*>(data);
                now.insert(now.end(), bytes, bytes + size);
            };
            for (const ImDrawList* list : drawn.CmdLists) {
                for (const ImDrawCmd& command : list->CmdBuffer) {
                    const ImTextureID texture = command.GetTexID();
                    add(&command.ClipRect, sizeof(command.ClipRect));
                    add(&texture, sizeof(texture));
                    add(&command.ElemCount, sizeof(command.ElemCount));
                }
                add(list->IdxBuffer.Data, static_cast<std::size_t>(list->IdxBuffer.size_in_bytes()));
                add(list->VtxBuffer.Data, static_cast<std::size_t>(list->VtxBuffer.size_in_bytes()));
            }
            const bool changed = now != host.interfaceShown;
            if (changed) host.interfaceShown.swap(now);
            return changed;
        }

        bool TexturesWaiting(const ImDrawData& drawn) {
            return drawn.Textures && std::any_of(drawn.Textures->begin(), drawn.Textures->end(), [](const ImTextureData* texture) { return texture->Status != ImTextureStatus_OK; });
        }

        void ShowFrame() {
            WGPUSurfaceTexture surfaceTexture{};
            wgpuSurfaceGetCurrentTexture(host.surface, &surfaceTexture);
            if (surfaceTexture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal && surfaceTexture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) {
                if (surfaceTexture.texture) wgpuTextureRelease(surfaceTexture.texture);
                wgpuSurfaceConfigure(host.surface, &host.configuration);
                host.interfaceShown.clear();
                return;
            }
            WGPUTextureView target = wgpuTextureCreateView(surfaceTexture.texture, nullptr);
            WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(host.device, nullptr);
            WGPURenderPassColorAttachment color{};
            color.view = target;
            color.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
            color.loadOp = WGPULoadOp_Clear;
            color.storeOp = WGPUStoreOp_Store;
            color.clearValue = {0.06, 0.06, 0.07, 1};
            WGPURenderPassDescriptor passDescription{};
            passDescription.colorAttachmentCount = 1;
            passDescription.colorAttachments = &color;
            WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &passDescription);
            ImGui_ImplWGPU_RenderDrawData(ImGui::GetDrawData(), pass);
            wgpuRenderPassEncoderEnd(pass);
            wgpuRenderPassEncoderRelease(pass);
            WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
            wgpuQueueSubmit(host.queue, 1, &commands);
            wgpuCommandBufferRelease(commands);
            wgpuCommandEncoderRelease(encoder);
            wgpuTextureViewRelease(target);
            wgpuTextureRelease(surfaceTexture.texture);
        }

        void DrawFrame(double frameTime) {
            // The GLFW port applies a change of the page's size to the window only when polled.
            glfwPollEvents();
            if (!FollowCanvasSize()) return;

            ImGui_ImplWGPU_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            // Time moves by the browser's frame times, which step by whole refreshes as the picture does; the clock
            // GLFW reads moves by when each frame's work began, which a busy frame before it delays.
            if (host.lastFrameTime > 0 && frameTime > host.lastFrameTime) ImGui::GetIO().DeltaTime = static_cast<float>((frameTime - host.lastFrameTime) / 1000.0);
            host.lastFrameTime = frameTime;
            InScreenPixels();
            UiScale::ApplyToFrame();
            ImGui::NewFrame();
            UiFeedback::BeginFrame(overlayState.uiSounds, overlayState.uiSoundVolume / 100.0f, overlayState.uiSoundPitch / 100.0f);
            for (const auto& begin : host.frameBegins)
                begin();
            if (host.callbacks.build) host.callbacks.build();
            UiFeedback::EndFrame();
            ImGui::Render();

            // The canvas keeps its picture until it is drawn on again, so one that would come out the same costs nothing,
            // as while a replay is paused. Drawn now and then all the same, for what can't be told from here: a texture
            // written over, or a page that was hidden.
            constexpr double ShownAgainAfterMs = 500;
            const ImDrawData& drawn = *ImGui::GetDrawData();
            bool changed = InterfaceChanged(drawn) || TexturesWaiting(drawn) || frameTime - host.shownAt >= ShownAgainAfterMs;
            for (const auto& end : host.frameEnds)
                changed = end() || changed;
            if (!changed) return;
            host.shownAt = frameTime;
            ShowFrame();
        }

        void Start() {
            WGPUEmscriptenSurfaceSourceCanvasHTMLSelector canvas{};
            canvas.chain.sType = WGPUSType_EmscriptenSurfaceSourceCanvasHTMLSelector;
            canvas.selector = Text(Canvas);
            WGPUSurfaceDescriptor surfaceDescription{};
            surfaceDescription.nextInChain = &canvas.chain;
            host.surface = wgpuInstanceCreateSurface(host.instance, &surfaceDescription);

            WGPUSurfaceCapabilities capabilities{};
            wgpuSurfaceGetCapabilities(host.surface, host.adapter, &capabilities);
            host.configuration.device = host.device;
            host.configuration.format = capabilities.formats[0];
            host.configuration.usage = WGPUTextureUsage_RenderAttachment;
            host.configuration.presentMode = WGPUPresentMode_Fifo;
            host.configuration.alphaMode = WGPUCompositeAlphaMode_Auto;
            wgpuSurfaceCapabilitiesFreeMembers(capabilities);

            glfwInit();
            glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
            double width = 0, height = 0;
            emscripten_get_element_css_size(Canvas, &width, &height);
            host.window = glfwCreateWindow(width > 0 ? static_cast<int>(width) : 1280, height > 0 ? static_cast<int>(height) : 720, "Wolper", nullptr, nullptr);
            emscripten::glfw3::MakeCanvasResizable(host.window, "window");

            IMGUI_CHECKVERSION();
            ImGui::CreateContext();
            ImGui::GetIO().IniFilename = nullptr;
            SetUpMenuLook();
            ImGui_ImplGlfw_InitForOther(host.window, true);
            ImGui_ImplGlfw_InstallEmscriptenCallbacks(host.window, Canvas);
            ImGui_ImplWGPU_InitInfo init;
            init.Device = host.device;
            init.NumFramesInFlight = 3;
            init.RenderTargetFormat = host.configuration.format;
            init.DepthStencilFormat = WGPUTextureFormat_Undefined;
            ImGui_ImplWGPU_Init(&init);

            if (host.callbacks.ready) host.callbacks.ready(host.device);
            emscripten_request_animation_frame_loop(
                [](double frameTime, void*) -> bool {
                    DrawFrame(frameTime);
                    return true;
                },
                nullptr);
        }

        void OnDevice(WGPURequestDeviceStatus status, WGPUDevice device, WGPUStringView message, void*, void*) {
            if (status != WGPURequestDeviceStatus_Success) {
                Stop("WebGPU device", message);
                return;
            }
            host.device = device;
            host.queue = wgpuDeviceGetQueue(device);
            wolper_keep_pipelines(device);
            Start();
        }

        void OnAdapter(WGPURequestAdapterStatus status, WGPUAdapter adapter, WGPUStringView message, void*, void*) {
            if (status != WGPURequestAdapterStatus_Success) {
                Stop("WebGPU adapter", message);
                return;
            }
            host.adapter = adapter;
            host.compressedTextures = wgpuAdapterHasFeature(adapter, WGPUFeatureName_TextureCompressionBC);
            // What the Direct3D 11 renderers (src/Web/D3D11) lean on where the adapter has it.
            std::vector<WGPUFeatureName> features;
            for (const WGPUFeatureName feature : {WGPUFeatureName_TextureCompressionBC, WGPUFeatureName_Float32Filterable, WGPUFeatureName_Float32Blendable, WGPUFeatureName_DepthClipControl, WGPUFeatureName_TextureFormatsTier1, WGPUFeatureName_RG11B10UfloatRenderable})
                if (wgpuAdapterHasFeature(adapter, feature)) features.push_back(feature);
            // The adapter's own limits: a game's shaders bind more than WebGPU's defaults allow.
            WGPULimits limits = WGPU_LIMITS_INIT;
            const bool haveLimits = wgpuAdapterGetLimits(adapter, &limits) == WGPUStatus_Success;
            WGPUDeviceDescriptor description{};
            description.requiredFeatureCount = features.size();
            description.requiredFeatures = features.data();
            if (haveLimits) description.requiredLimits = &limits;
            description.uncapturedErrorCallbackInfo.callback = [](const WGPUDevice*, WGPUErrorType, WGPUStringView text, void*, void*) { Fail("WebGPU", text); };
            description.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowSpontaneous;
            description.deviceLostCallbackInfo.callback = [](const WGPUDevice*, WGPUDeviceLostReason reason, WGPUStringView text, void*, void*) {
                if (reason == WGPUDeviceLostReason_Destroyed || reason == WGPUDeviceLostReason_CallbackCancelled) return;
                Stop("WebGPU device lost", text);
            };
            WGPURequestDeviceCallbackInfo onDevice{};
            onDevice.mode = WGPUCallbackMode_AllowSpontaneous;
            onDevice.callback = OnDevice;
            wgpuAdapterRequestDevice(adapter, &description, onDevice);
        }
    } // namespace

    void Run(Callbacks callbacks) {
        host.callbacks = std::move(callbacks);
        host.instance = wgpuCreateInstance(nullptr);
        WGPURequestAdapterOptions options{};
        options.powerPreference = WGPUPowerPreference_HighPerformance;
        WGPURequestAdapterCallbackInfo onAdapter{};
        onAdapter.mode = WGPUCallbackMode_AllowSpontaneous;
        onAdapter.callback = OnAdapter;
        wgpuInstanceRequestAdapter(host.instance, &options, onAdapter);
    }

    bool HasCompressedTextures() {
        return host.compressedTextures;
    }

    WGPUDevice Device() {
        return host.device;
    }

    WGPUQueue Queue() {
        return host.queue;
    }

    void AddFrameHooks(std::function<void()> begin, std::function<bool()> end) {
        if (begin) host.frameBegins.push_back(std::move(begin));
        if (end) host.frameEnds.push_back(std::move(end));
    }
} // namespace Web
