#include "ProductExtension.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <utility>
#include <tlhelp32.h>

#include "src/Hooks/HookRuntime.h"
#include "src/Platform/DebugLog.h"
#include "src/Platform/ProcessShared.h"
#include "src/Runtime/ModuleState.h"
#include "src/State/OverlayState.h"

namespace {
    constexpr ULONGLONG kScanIntervalMs = 1000;

    struct RegisteredExtension {
        HMODULE module = nullptr;
        const ProductExtensionApi* api = nullptr;
        bool builtIn = false;
    };

    struct ExtensionSnapshot {
        std::array<const ProductExtensionApi*, 16> apis{};
        std::size_t count = 0;
        bool operator==(const ExtensionSnapshot&) const = default;
    };

    struct ExtensionModule {
        HMODULE module = nullptr;
        const ProductModuleApi* api = nullptr;
    };

    std::mutex g_extensionsMutex;
    std::vector<RegisteredExtension> g_extensions;
    std::uint64_t g_extensionsGeneration = 0;
    // Every dispatch reads this, so it is a plain pointer: snapshots are
    // immutable, published only when the ready set changes (a handful of times
    // per session), and never freed, so a reader can never hold a dead one.
    std::atomic<const ExtensionSnapshot*> g_readyExtensions{nullptr};
    ULONGLONG g_lastScanTick = 0;
    std::uint64_t g_updateSequence = 0;
    // A module snapshot holds the loader lock, so it is rebuilt only after the
    // loader reports a DLL load or unload. Refresh re-queries the known Wolper
    // modules in between, since their extensions register after they load.
    std::atomic_bool g_modulesChanged{true};
    std::vector<ExtensionModule> g_extensionModules;

    // Set in every module that the overlay owner dispatches to.
    std::atomic<const ProductHostApi*> g_host{nullptr};
    // Owner only: a product replaced engine objects during the current Tick.
    std::atomic_bool g_engineObjectsInvalidated{false};

    void __cdecl NotifyOwnerOfInvalidatedObjects() {
        g_engineObjectsInvalidated.store(true, std::memory_order_release);
    }

    const ProductHostApi kOwnerHost{sizeof(ProductHostApi), HookRuntime::RenderProductFrame, NotifyOwnerOfInvalidatedObjects, HookRuntime::GraphicsDevice};

    std::atomic<std::uint32_t>* SharedWorldViewFlags() {
        static_assert(std::atomic<std::uint32_t>::is_always_lock_free);
        static std::atomic<std::uint32_t>* const flags = ProcessShared::Get<std::atomic<std::uint32_t>>(L"WolperWorldView");
        return flags;
    }

    struct SharedViewers {
        std::atomic<const ProductViewersApi*> viewers;
        std::atomic<std::uint32_t> ownerKnows;
    };

    SharedViewers* ViewersState() {
        static SharedViewers* const state = ProcessShared::Get<SharedViewers>(L"WolperViewers");
        return state;
    }

    VOID CALLBACK OnDllNotification(ULONG, const void*, void*) {
        // Runs under the loader lock: only record that the module list changed.
        g_modulesChanged.store(true, std::memory_order_release);
    }

    bool WatchModuleChanges() {
        static const bool watching = [] {
            using DllNotificationFn = VOID(CALLBACK*)(ULONG, const void*, void*);
            using RegisterDllNotificationFn = LONG(NTAPI*)(ULONG, DllNotificationFn, void*, void**);
            const auto registerNotification = reinterpret_cast<RegisterDllNotificationFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrRegisterDllNotification"));
            // The loader keeps calling back into this module, so it must never unload.
            HMODULE pinned = nullptr;
            if (!registerNotification || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&OnDllNotification), &pinned)) return false;
            void* cookie = nullptr;
            const bool registered = registerNotification(0, OnDllNotification, nullptr, &cookie) >= 0;
            DebugLog::Print("product-extension module watch: registered=%d", registered ? 1 : 0);
            return registered;
        }();
        return watching;
    }

    bool IsValidExtension(const ProductExtensionApi* api) {
        if (!api || api->structSize < sizeof(ProductExtensionApi) || api->apiVersion != ProductExtension::ApiVersion || api->productFlag == 0 || !api->isReady) return false;
        // A product may expose only overlays and keybinds, without a menu tab.
        return api->tabId < 0 || (api->tabLabel && *api->tabLabel && api->renderTab);
    }

    bool IsValidModule(const ProductModuleApi* api) {
        return api && api->structSize >= sizeof(ProductModuleApi) && api->apiVersion == ProductExtension::ApiVersion && api->product && api->attachHost;
    }

    void AddDiscoveredExtension(std::vector<RegisteredExtension>& discovered, HMODULE module, const ProductExtensionApi* api) {
        if (!IsValidExtension(api)) return;
        const auto duplicate = std::find_if(discovered.begin(), discovered.end(), [api](const RegisteredExtension& existing) { return existing.api->productFlag == api->productFlag; });
        if (duplicate == discovered.end()) {
            discovered.push_back({module, api, false});
        }
    }

    // Leaves the known modules untouched when the snapshot fails.
    bool FindExtensionModules(std::vector<ExtensionModule>& result) {
        HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, GetCurrentProcessId());
        if (snapshot == INVALID_HANDLE_VALUE) {
            DebugLog::Print("product-extension module snapshot failed: error=%lu", static_cast<unsigned long>(GetLastError()));
            return false;
        }

        std::vector<ExtensionModule> modules;

        MODULEENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        if (Module32FirstW(snapshot, &entry)) {
            do {
                // This module's own products are registered as built-ins.
                if (entry.hModule == ModuleState::module) continue;
                const auto query = reinterpret_cast<QueryProductModuleFn>(GetProcAddress(entry.hModule, "WolperQueryModule"));
                const ProductModuleApi* api = query ? query() : nullptr;
                if (IsValidModule(api)) modules.push_back({entry.hModule, api});
            } while (Module32NextW(snapshot, &entry));
        }
        CloseHandle(snapshot);
        result = std::move(modules);
        return true;
    }

    void ScanExtensions(const std::vector<ExtensionModule>& modules) {
        std::vector<RegisteredExtension> discovered;
        for (const ExtensionModule& module : modules) {
            module.api->attachHost(&kOwnerHost);
            for (std::uint32_t index = 0; index < 32; ++index) {
                const ProductExtensionApi* api = module.api->product(index);
                if (!api) break;
                AddDiscoveredExtension(discovered, module.module, api);
            }
        }

        std::sort(discovered.begin(), discovered.end(), [](const RegisteredExtension& left, const RegisteredExtension& right) { return left.api->productFlag < right.api->productFlag; });

        std::size_t registrySize = 0;
        std::uint32_t registryFlags = 0;
        std::uint64_t registryGeneration = 0;
        {
            std::scoped_lock lock(g_extensionsMutex);
            g_extensions.erase(std::remove_if(g_extensions.begin(), g_extensions.end(), [](const RegisteredExtension& extension) { return !extension.builtIn; }), g_extensions.end());
            for (const RegisteredExtension& extension : discovered) {
                const auto duplicate = std::find_if(g_extensions.begin(), g_extensions.end(), [&](const RegisteredExtension& existing) { return existing.api->productFlag == extension.api->productFlag; });
                if (duplicate == g_extensions.end()) {
                    g_extensions.push_back(extension);
                }
            }
            ++g_extensionsGeneration;
            for (const RegisteredExtension& extension : g_extensions) {
                if (extension.api) {
                    registryFlags |= extension.api->productFlag;
                }
            }
            registrySize = g_extensions.size();
            registryGeneration = g_extensionsGeneration;
        }
        static std::uint64_t previousRegistrySignature = UINT64_MAX;
        const std::uint64_t registrySignature = (static_cast<std::uint64_t>(registrySize) << 32) | registryFlags;
        if (registrySignature != previousRegistrySignature) {
            previousRegistrySignature = registrySignature;
            DebugLog::Print("product-extension registry changed: total=%zu discoveredThisScan=%zu flags=0x%08X generation=%llu", registrySize, discovered.size(), registryFlags, static_cast<unsigned long long>(registryGeneration));
        }
    }

    void PublishReadyExtensionSnapshot() {
        for (;;) {
            ExtensionSnapshot candidates;
            std::uint64_t generation = 0;
            {
                std::scoped_lock lock(g_extensionsMutex);
                generation = g_extensionsGeneration;
                for (const RegisteredExtension& extension : g_extensions) {
                    if (extension.api && candidates.count < candidates.apis.size()) {
                        candidates.apis[candidates.count++] = extension.api;
                    }
                }
            }

            ExtensionSnapshot ready;
            for (std::size_t index = 0; index < candidates.count; ++index) {
                const ProductExtensionApi* api = candidates.apis[index];
                if (api->isReady && api->isReady()) {
                    ready.apis[ready.count++] = api;
                }
            }

            {
                std::scoped_lock lock(g_extensionsMutex);
                if (generation != g_extensionsGeneration) continue;
                const ExtensionSnapshot* const current = g_readyExtensions.load(std::memory_order_relaxed);
                if (current ? *current == ready : ready.count == 0) return;
                g_readyExtensions.store(new ExtensionSnapshot(ready), std::memory_order_release);
            }

            std::uint32_t readyFlags = 0;
            for (std::size_t index = 0; index < ready.count; ++index) {
                readyFlags |= ready.apis[index]->productFlag;
            }
            DebugLog::Print("ready product-extension snapshot changed: readyCount=%zu flags=0x%08X generation=%llu", ready.count, readyFlags, static_cast<unsigned long long>(generation));
            return;
        }
    }

    const ProductExtensionApi* __cdecl BuiltInAt(const std::uint32_t index) {
        std::scoped_lock lock(g_extensionsMutex);
        std::uint32_t current = 0;
        for (const RegisteredExtension& extension : g_extensions) {
            if (!extension.builtIn || !extension.api) continue;
            if (current++ == index) return extension.api;
        }
        return nullptr;
    }

    void __cdecl AttachHost(const ProductHostApi* host) {
        if (host && host->structSize >= sizeof(ProductHostApi)) g_host.store(host, std::memory_order_release);
    }

    const ProductModuleApi kModuleApi{sizeof(ProductModuleApi), ProductExtension::ApiVersion, BuiltInAt, AttachHost};

    template<typename Callback>
    void ForEachReady(Callback&& callback) {
        const ExtensionSnapshot* const snapshot = g_readyExtensions.load(std::memory_order_acquire);
        if (!snapshot) return;
        for (std::size_t index = 0; index < snapshot->count; ++index) {
            callback(*snapshot->apis[index]);
        }
    }
} // namespace

namespace ProductExtension {
    bool RegisterBuiltIn(const ProductExtensionApi* api) {
        if (!IsValidExtension(api)) {
            DebugLog::Print("built-in product extension rejected: api=%p", api);
            return false;
        }

        bool duplicateFound = false;
        bool sameApi = false;
        {
            std::scoped_lock lock(g_extensionsMutex);
            const auto duplicate = std::find_if(g_extensions.begin(), g_extensions.end(), [&](const RegisteredExtension& existing) { return existing.api->productFlag == api->productFlag; });
            if (duplicate != g_extensions.end()) {
                duplicateFound = true;
                sameApi = duplicate->api == api;
            } else {
                g_extensions.push_back({nullptr, api, true});
                ++g_extensionsGeneration;
            }
        }
        if (duplicateFound) {
            DebugLog::Print("built-in product extension duplicate: flag=0x%08X sameApi=%d", api->productFlag, sameApi ? 1 : 0);
            return sameApi;
        }
        DebugLog::Print("built-in product extension registered: flag=0x%08X tab=%d label=%s", api->productFlag, api->tabId, api->tabLabel ? api->tabLabel : "<null>");
        PublishReadyExtensionSnapshot();
        return true;
    }

    const ProductModuleApi* ModuleApi() {
        return &kModuleApi;
    }

    void BecomeHost() {
        g_host.store(&kOwnerHost, std::memory_order_release);
        if (SharedViewers* const state = ViewersState()) state->ownerKnows.store(1, std::memory_order_release);
    }

    void Refresh(bool force) {
        const ULONGLONG now = GetTickCount64();
        if (!force && now - g_lastScanTick < kScanIntervalMs) return;
        g_lastScanTick = now;
        // Register before scanning, and clear the flag before scanning, so no
        // load can slip between the snapshot and the notification.
        const bool watching = WatchModuleChanges();
        const bool modulesChanged = g_modulesChanged.exchange(false, std::memory_order_acq_rel);
        if ((force || !watching || modulesChanged) && !FindExtensionModules(g_extensionModules)) {
            g_modulesChanged.store(true, std::memory_order_release);
        }
        ScanExtensions(g_extensionModules);
        PublishReadyExtensionSnapshot();
    }

    void UpdateFrame(HWND window, WNDPROC windowProc, bool menuOpen, bool foreground, bool hostMatchStarted) {
        ++g_updateSequence;
        if (g_updateSequence == 0) ++g_updateSequence;
        const ProductFrameUpdate frame{sizeof(ProductFrameUpdate), g_updateSequence, window, windowProc, menuOpen, foreground, hostMatchStarted};
        ForEachReady([&](const ProductExtensionApi& api) {
            if (api.onFrameUpdate) api.onFrameUpdate(&frame);
        });
    }

    void OnGameTick() {
        ForEachReady([](const ProductExtensionApi& api) {
            if (api.onGameTick) api.onGameTick();
        });
    }

    bool RenderHostFrame() {
        const ProductHostApi* host = g_host.load(std::memory_order_acquire);
        return host && host->renderFrame && host->renderFrame();
    }

    void NotifyEngineObjectsInvalidated() {
        const ProductHostApi* host = g_host.load(std::memory_order_acquire);
        if (host && host->notifyEngineObjectsInvalidated) host->notifyEngineObjectsInvalidated();
    }

    bool ConsumeEngineObjectsInvalidated() {
        return g_engineObjectsInvalidated.exchange(false, std::memory_order_acq_rel);
    }

    ProductGraphicsDevice GraphicsDevice() {
        const ProductHostApi* host = g_host.load(std::memory_order_acquire);
        return host && host->graphicsDevice ? host->graphicsDevice() : ProductGraphicsDevice{};
    }

    void SetWorldViewReplaced(const std::uint32_t productFlag, const bool replaced) {
        if (productFlag == 0) return;
        std::atomic<std::uint32_t>* const flags = SharedWorldViewFlags();
        if (!flags) return;
        const bool isSet = (flags->load(std::memory_order_relaxed) & productFlag) != 0;
        if (isSet == replaced) return;
        if (replaced) {
            flags->fetch_or(productFlag, std::memory_order_release);
        } else {
            flags->fetch_and(~productFlag, std::memory_order_release);
        }
    }

    bool IsWorldViewReplaced() {
        const std::atomic<std::uint32_t>* const flags = SharedWorldViewFlags();
        return flags && flags->load(std::memory_order_acquire) != 0;
    }

    void SetViewers(const ProductViewersApi* viewers) {
        if (SharedViewers* const state = ViewersState()) state->viewers.store(viewers, std::memory_order_release);
    }

    const ProductViewersApi* Viewers() {
        const SharedViewers* const state = ViewersState();
        const ProductViewersApi* const viewers = state ? state->viewers.load(std::memory_order_acquire) : nullptr;
        return viewers && viewers->structSize >= sizeof(ProductViewersApi) ? viewers : nullptr;
    }

    bool NamesHiddenFromViewers() {
        const ProductViewersApi* const viewers = Viewers();
        return viewers && viewers->hidesNames();
    }

    bool OwnerKnowsViewers() {
        const SharedViewers* const state = ViewersState();
        return state && state->ownerKnows.load(std::memory_order_acquire) != 0;
    }

    void OnRenderFrame(const ProductPresentFrame& frame) {
        ForEachReady([&](const ProductExtensionApi& api) {
            if (api.onRenderFrame) api.onRenderFrame(&frame);
        });
    }

    void OnPresent(const ProductPresentFrame& frame) {
        ForEachReady([&](const ProductExtensionApi& api) {
            if (api.onPresent) api.onPresent(&frame);
        });
    }

    void OnFrameDrawn(const ProductPresentFrame& frame) {
        ForEachReady([&](const ProductExtensionApi& api) {
            if (api.onFrameDrawn) api.onFrameDrawn(&frame);
        });
    }

    void OnResize() {
        ForEachReady([](const ProductExtensionApi& api) {
            if (api.onResize) api.onResize();
        });
    }

    bool HandleWndProc(const UINT message, const WPARAM wParam, const LPARAM lParam) {
        bool handled = false;
        ForEachReady([&](const ProductExtensionApi& api) {
            if (!handled && api.handleWndProc) {
                handled = api.handleWndProc(message, wParam, lParam);
            }
        });
        return handled;
    }

    std::vector<Tab> Tabs() {
        std::vector<Tab> tabs;
        ForEachReady([&](const ProductExtensionApi& api) {
            if (api.tabId < 0 || !api.tabLabel || !*api.tabLabel || !api.renderTab) {
                return;
            }
            tabs.push_back({api.tabId, api.railGlyph, api.tabLabel, api.drawRailGlyph});
        });
        std::sort(tabs.begin(), tabs.end(), [](const Tab& left, const Tab& right) { return left.id < right.id; });
        return tabs;
    }

    bool RenderTab(int tabId, ImGuiContext* context, int accent, bool* widePage, bool* rebinding) {
        bool rendered = false;
        *widePage = false;
        *rebinding = false;
        ForEachReady([&](const ProductExtensionApi& api) {
            if (api.tabId != tabId || rendered || !api.renderTab) return;
            ImGuiMemAllocFunc alloc = nullptr;
            ImGuiMemFreeFunc free = nullptr;
            void* userData = nullptr;
            ImGui::GetAllocatorFunctions(&alloc, &free, &userData);
            const std::uint32_t result = api.renderTab(context, accent, alloc, free, userData);
            rendered = (result & Rendered) != 0;
            *widePage = (result & WidePage) != 0;
            *rebinding = (result & Rebinding) != 0;
            if ((result & CloseMenu) != 0) {
                overlayState.menuOpen.store(false, std::memory_order_release);
            }
        });
        return rendered;
    }

    std::vector<KeyList> KeyLists() {
        std::vector<KeyList> lists;
        ForEachReady([&](const ProductExtensionApi& api) {
            if (api.renderKeybinds && api.tabLabel && *api.tabLabel) lists.push_back({{api.tabId, api.railGlyph, api.tabLabel, api.drawRailGlyph}, api.renderKeybinds});
        });
        return lists;
    }

    bool RenderKeyList(const KeyList& list, ImGuiContext* context, int accent) {
        ImGuiMemAllocFunc alloc = nullptr;
        ImGuiMemFreeFunc free = nullptr;
        void* userData = nullptr;
        ImGui::GetAllocatorFunctions(&alloc, &free, &userData);
        return (list.render(context, accent, alloc, free, userData) & Rebinding) != 0;
    }

    bool ShouldRenderOverlays() {
        bool shouldRender = false;
        ForEachReady([&](const ProductExtensionApi& api) {
            if (api.shouldRenderOverlay) {
                shouldRender = shouldRender || api.shouldRenderOverlay();
            }
        });
        return shouldRender;
    }

    bool ShouldCaptureInput() {
        bool shouldCapture = false;
        ForEachReady([&](const ProductExtensionApi& api) {
            if (api.shouldCaptureInput) {
                shouldCapture = shouldCapture || api.shouldCaptureInput();
            }
        });
        return shouldCapture;
    }

    void RenderOverlays(int activeSection) {
        ImGuiContext* context = ImGui::GetCurrentContext();
        if (!context) return;

        ImGuiMemAllocFunc alloc = nullptr;
        ImGuiMemFreeFunc free = nullptr;
        void* userData = nullptr;
        ImGui::GetAllocatorFunctions(&alloc, &free, &userData);
        ForEachReady([&](const ProductExtensionApi& api) {
            if (!api.renderOverlay) return;
            api.renderOverlay(context, alloc, free, userData, activeSection == api.tabId);
        });
    }
} // namespace ProductExtension
