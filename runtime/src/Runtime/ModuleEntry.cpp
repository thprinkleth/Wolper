#include <cstddef>

#include "src/Platform/RelativeAddress.h"
#include "src/Platform/ModuleScanner.h"
#include "src/Platform/DebugLog.h"
#include "src/Platform/ReadableMemory.h"
#include "src/Game/EngineTls.h"
#include "src/Game/GameContext.h"
#include "src/Hooks/AccountLevelHook.h"
#include "src/Hooks/CursorClipHook.h"
#include "src/Hooks/DetourTransaction.h"
#include "src/Hooks/DirectInputBatchHook.h"
#include "src/Hooks/MessagePumpHook.h"
#include "src/Hooks/HookRuntime.h"
#include "src/State/OverlayState.h"
#include "src/Runtime/ProductComposition.h"
#include "src/Runtime/ProductExtension.h"
#include "src/Runtime/ModuleState.h"
#include "src/Settings/Settings.h"
#include "ext/kiero/kiero.h"

std::uintptr_t engineTlsIndexMask = 0;

namespace {
    HANDLE g_runtimeInstance = nullptr;

    bool ClaimOverlayRuntime() {
        wchar_t mutexName[96]{};
        _snwprintf_s(mutexName, _countof(mutexName), _TRUNCATE, L"Local\\WolperOverlayRuntime-%lu", GetCurrentProcessId());

        HANDLE instance = CreateMutexW(nullptr, FALSE, mutexName);
        if (!instance) {
            DebugLog::Print(L"overlay runtime mutex creation failed: name=%ls error=%lu", mutexName, static_cast<unsigned long>(GetLastError()));
            return false;
        }
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            CloseHandle(instance);
            wchar_t message[192]{};
            _snwprintf_s(message, _countof(message), _TRUNCATE, L"[%s] another Wolper product owns the overlay runtime; this DLL will remain hook-inactive and advertise its feature to that owner.\n", BuildConfig::ProductName);
            if constexpr (DebugLog::Enabled) {
                OutputDebugStringW(message);
            }
            DebugLog::Print(L"overlay runtime already owned by another module: product=%ls mutex=%ls", BuildConfig::ProductName, mutexName);
            return false;
        }

        g_runtimeInstance = instance;
        DebugLog::Print(L"overlay runtime claimed: product=%ls mutex=%ls handle=%p", BuildConfig::ProductName, mutexName, instance);
        return true;
    }

    bool InitializeProductState(bool ownsOverlayRuntime) {
        DebugLog::Print(L"product-state initialization started: product=%ls ownsOverlayRuntime=%d", BuildConfig::ProductName, ownsOverlayRuntime ? 1 : 0);
        if (ownsOverlayRuntime) ProductExtension::BecomeHost();
        RegisterBuiltInProductExtensions();
        DebugLog::Print("built-in product extensions registered");
        InitializeSettings(ownsOverlayRuntime);
        LoadSettings();
        DebugLog::Print("settings initialization and load completed");

        auto* module = ModuleScanner::GetModuleBase(L"Paladins.exe");
        if (!module) {
            DebugLog::Print("Paladins.exe module lookup failed");
            return false;
        }
        GameContext::moduleBase = reinterpret_cast<uintptr_t>(module);
        DebugLog::Print("Paladins.exe module base=%p", module);

        void* gObjectsPattern = ModuleScanner::FindPattern("48 8B 05 ? ? ? ? 4C 8B 04 0A 4C 33 04 F0 44", L"Paladins.exe");
        void* gNamesPattern = ModuleScanner::FindPattern("48 8B 05 ? ? ? ? B9 ? ? ? ? 48 8B 0C 0A 48 BA", L"Paladins.exe");
        void* enginePattern = ModuleScanner::FindPattern("48 8B 0D ? ? ? ? 48 85 C9 0F 84 ? ? ? ? 48 39 B9 ? ? ? ?", L"Paladins.exe");
        void* processEventPattern = ModuleScanner::FindPattern("E8 ? ? ? ? 8D 4E ? 41 3B CD", L"Paladins.exe");
        void* xorPattern = ModuleScanner::FindPattern("E8 ? ? ? ? 85 C0 75 0F 48 8B 03", L"Paladins.exe");
        DebugLog::Print("signature scan: GObjects=%p GNames=%p Engine=%p ProcessEvent=%p Xor=%p", gObjectsPattern, gNamesPattern, enginePattern, processEventPattern, xorPattern);
        if (!gObjectsPattern || !gNamesPattern || !enginePattern || !processEventPattern || !xorPattern) {
            DebugLog::Print("signature scan incomplete: GObjects=%d GNames=%d Engine=%d ProcessEvent=%d Xor=%d", gObjectsPattern ? 1 : 0, gNamesPattern ? 1 : 0, enginePattern ? 1 : 0, processEventPattern ? 1 : 0, xorPattern ? 1 : 0);
            return false;
        }

        auto* gObjectsAddress = RelativeAddress::ResolveRipRelativeTarget<PBYTE>(gObjectsPattern);
        auto* gNamesAddress = RelativeAddress::ResolveRipRelativeTarget<PBYTE>(gNamesPattern);
        GameContext::UEngineAddr = RelativeAddress::ResolveRipRelativeTarget<DWORD_PTR>(enginePattern);
        // FEngineLoop::Tick increments GFrameCounter right after the engine tick.
        if (void* frameCounterPattern = ModuleScanner::FindPattern("48 FF 05 ? ? ? ? E8 ? ? ? ? C7 45 40 01 00 00 00", L"Paladins.exe")) {
            GameContext::FrameCounterAddr = RelativeAddress::ResolveRipRelativeTarget<DWORD_PTR>(frameCounterPattern);
        }
        DebugLog::Print("frame counter=%p", reinterpret_cast<void*>(GameContext::FrameCounterAddr));
        ProcessEventOriginal = RelativeAddress::ResolveCallTarget<ProcessEvent_t>(processEventPattern);
        void* xorFunction = RelativeAddress::ResolveCallTarget<void*>(xorPattern);
        DebugLog::Print("resolved engine addresses: GObjects=%p GNames=%p UEngineAddress=%p ProcessEvent=%p XorFunction=%p", gObjectsAddress, gNamesAddress, reinterpret_cast<void*>(GameContext::UEngineAddr), reinterpret_cast<void*>(ProcessEventOriginal), xorFunction);
        if (!gObjectsAddress || !gNamesAddress || !GameContext::UEngineAddr || !ProcessEventOriginal || !xorFunction) {
            DebugLog::Print("one or more resolved engine addresses are null");
            return false;
        }

        GObject = reinterpret_cast<decltype(GObject)>(gObjectsAddress);
        UObject::GObjects = reinterpret_cast<TAntiCheatArray<UObject*>*>(gObjectsAddress);
        GName = gNamesAddress;
        FName::GNames = reinterpret_cast<TAntiCheatArray<FNameEntry*>*>(gNamesAddress);
        engineTlsIndexMask = RelativeAddress::ReadImmediate32<std::uintptr_t>(reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(xorFunction) + 0x63));

        DebugLog::Print("product-state initialization complete: GObject=%p GName=%p engineTlsIndexMask=0x%llX", reinterpret_cast<void*>(GObject), reinterpret_cast<void*>(GName), static_cast<unsigned long long>(engineTlsIndexMask));

        // Only the owner dispatches, so only it discovers the other modules.
        if (ownsOverlayRuntime) ProductExtension::Refresh(true);
        return true;
    }

    bool AttachGameHook() {
        DebugLog::Print("attaching ProcessEvent detour: target=%p hook=%p", reinterpret_cast<void*>(ProcessEventOriginal), reinterpret_cast<void*>(HookRuntime::HookedProcessEvent));
        DetourTransaction transaction("ProcessEvent");
        transaction.Attach(&ProcessEventOriginal, HookRuntime::HookedProcessEvent);
        const bool attached = transaction.Commit();
        DebugLog::Print("ProcessEvent detour attached=%d trampoline=%p", attached ? 1 : 0, reinterpret_cast<void*>(ProcessEventOriginal));
        return attached;
    }

    // The game sets its window procedure with `lea r8, proc; mov edx,
    // GWLP_WNDPROC; call SetWindowLongPtrW` when it places the window.
    void ResolveGameWindowProc() {
        if (void* pattern = ModuleScanner::FindPattern("4C 8D 05 ? ? ? ? BA FC FF FF FF FF 15", L"Paladins.exe")) {
            HookRuntime::gameWndProc = RelativeAddress::ResolveRipRelativeTarget<WNDPROC>(pattern);
        }
        DebugLog::Print("game window procedure=%p", reinterpret_cast<void*>(HookRuntime::gameWndProc));
    }

    bool InitializeGameHook() {
        if (!InitializeProductState(true)) return false;
        ResolveGameWindowProc();
        return AttachGameHook();
    }

    bool InstallD3D11Hooks() {
        const auto initStatus = kiero::init(kiero::RenderType::D3D11);
        if (initStatus != kiero::Status::Success) {
            DebugLog::Print("kiero D3D11 init status=%d", static_cast<int>(initStatus));
            return false;
        }
        const auto presentStatus = kiero::bind(8, reinterpret_cast<void**>(&HookRuntime::originalPresent), reinterpret_cast<void*>(HookRuntime::HookedPresent));
        const auto fullscreenStatus = kiero::bind(10, reinterpret_cast<void**>(&HookRuntime::originalSetFullscreenState), reinterpret_cast<void*>(HookRuntime::HookedSetFullscreenState));
        const auto resizeStatus = kiero::bind(13, reinterpret_cast<void**>(&HookRuntime::originalResizeBuffers), reinterpret_cast<void*>(HookRuntime::HookedResizeBuffers));
        DebugLog::Print("kiero bind results: Present(status=%d original=%p hook=%p) SetFullscreenState(status=%d original=%p hook=%p) ResizeBuffers(status=%d original=%p hook=%p)", static_cast<int>(presentStatus), reinterpret_cast<void*>(HookRuntime::originalPresent), reinterpret_cast<void*>(HookRuntime::HookedPresent), static_cast<int>(fullscreenStatus),
                        reinterpret_cast<void*>(HookRuntime::originalSetFullscreenState), reinterpret_cast<void*>(HookRuntime::HookedSetFullscreenState), static_cast<int>(resizeStatus), reinterpret_cast<void*>(HookRuntime::originalResizeBuffers), reinterpret_cast<void*>(HookRuntime::HookedResizeBuffers));
        if (presentStatus == kiero::Status::Success && fullscreenStatus == kiero::Status::Success && resizeStatus == kiero::Status::Success) return true;
        DebugLog::Print("D3D11 binding incomplete; shutting kiero down before retry");
        kiero::shutdown();
        return false;
    }

    // The game links d3d9.dll and loads d3d11.dll only when it renders with
    // D3D11, so each renderer is hooked once its DLL is present and the first
    // Present to the game window picks one.
    bool InitializeGraphicsHook() {
        DebugLog::Print("graphics-hook initialization started");
        bool d3d11Ready = false;
        bool d3d9Ready = false;
        unsigned int attempts = 0;
        while (!ModuleState::unloadRequested.load(std::memory_order_acquire)) {
            // A failed D3D9 lookup creates a device each time, so it retries slowly.
            if (!d3d9Ready && attempts++ % 50 == 0 && GetModuleHandleW(L"d3d9.dll")) {
                d3d9Ready = HookRuntime::InstallD3D9Hooks();
                DebugLog::Print("D3D9 graphics hooks installed=%d", d3d9Ready ? 1 : 0);
            }
            if (!d3d11Ready && GetModuleHandleW(L"d3d11.dll")) {
                d3d11Ready = InstallD3D11Hooks();
                if (d3d11Ready) DebugLog::Print("D3D11 graphics hooks installed successfully");
            }
            const ProductRenderer renderer = HookRuntime::Renderer();
            if ((d3d11Ready && d3d9Ready) || (renderer == ProductRenderer::D3D11 && d3d11Ready) || (renderer == ProductRenderer::D3D9 && d3d9Ready)) return true;
            Sleep(100);
        }
        DebugLog::Print("graphics-hook initialization stopped by unload request");
        return false;
    }
} // namespace

DWORD WINAPI InitThread(LPVOID) {
    struct Guard {
        ~Guard() {
            ModuleState::initializationActive.store(false, std::memory_order_release);
        }
    } guard;

    const bool consoleReady = DebugLog::OpenConsole();
    DebugLog::Print("diagnostic console initialization: ready=%d", consoleReady ? 1 : 0);
    DebugLog::Print(L"initialization thread started: product=%ls module=%p", BuildConfig::ProductName, ModuleState::module);
    // Owners and companions alike validate engine reads with ReadableMemory.
    ReadableMemory::WatchChanges();
    if (!ClaimOverlayRuntime()) {
        const bool companionReady = InitializeProductState(false);
        DebugLog::Print("module is hook-inactive companion; product-state result=%d", companionReady ? 1 : 0);
        return 0;
    }
    if (!InitializeGameHook()) {
        DebugLog::Print("game-hook initialization failed; overlay runtime will not start");
        CloseHandle(g_runtimeInstance);
        g_runtimeInstance = nullptr;
        return 0;
    }
    const bool cursorClipReady = CursorClipHook::Install();
    const bool messagePumpReady = MessagePumpHook::Install();
    const bool directInputBatchReady = DirectInputBatchHook::Install();
    const bool accountLevelReady = AccountLevelHook::Install();
    DebugLog::Print("game hook installed; cursorClipHook=%d messagePumpHook=%d directInputBatchHook=%d accountLevelHook=%d; continuing with graphics hooks", cursorClipReady ? 1 : 0, messagePumpReady ? 1 : 0, directInputBatchReady ? 1 : 0, accountLevelReady ? 1 : 0);
    const bool graphicsReady = InitializeGraphicsHook();
    DebugLog::Print("initialization thread finished: graphicsReady=%d", graphicsReady ? 1 : 0);
    return 0;
}

BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    // Without `reserved` only this module is unloaded.
    if (reason == DLL_PROCESS_DETACH && reserved) ModuleState::processEnding.store(true, std::memory_order_relaxed);
    if (reason == DLL_PROCESS_ATTACH) {
        if constexpr (DebugLog::Enabled) {
            OutputDebugStringA("[Wolper debug] DLL_PROCESS_ATTACH received; starting deferred initialization.\n");
        }
        ModuleState::module = module;
        DisableThreadLibraryCalls(module);
        ModuleState::initializationActive.store(true, std::memory_order_release);
        HANDLE thread = CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr);
        if (thread) {
            CloseHandle(thread);
            if constexpr (DebugLog::Enabled) {
                OutputDebugStringA("[Wolper debug] Initialization thread was created successfully.\n");
            }
        } else {
            if constexpr (DebugLog::Enabled) {
                OutputDebugStringA("[Wolper debug] Initialization thread creation failed.\n");
            }
            ModuleState::initializationActive.store(false, std::memory_order_release);
        }
    }
    return TRUE;
}
