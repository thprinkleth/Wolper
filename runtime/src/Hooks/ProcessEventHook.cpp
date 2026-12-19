#include "HookRuntime.h"

#include <atomic>
#include <cstdint>

#include "WindowHookHelpers.h"
#include "src/Platform/DebugLog.h"
#include "src/Runtime/ProductExtension.h"
#include "src/Game/GameContext.h"
#include "src/Overlay/OverlayController.h"

namespace {
    thread_local unsigned int g_processEventDepth = 0;

    class ProcessEventDepthScope {
    public:
        ProcessEventDepthScope() noexcept : depth_(++g_processEventDepth) {}
        ~ProcessEventDepthScope() {
            --g_processEventDepth;
        }

        ProcessEventDepthScope(const ProcessEventDepthScope&) = delete;
        ProcessEventDepthScope& operator=(const ProcessEventDepthScope&) = delete;

        [[nodiscard]] bool Outermost() const noexcept {
            return depth_ == 1;
        }

    private:
        unsigned int depth_ = 0;
    };

    struct TrackedFunctions {
        int32_t updateCamera;
        int32_t postRender;
        int32_t tick;
    };

    // Resolved on the first hooked call, once the name table is populated. One
    // guard check per ProcessEvent instead of one per name.
    const TrackedFunctions& Tracked() {
        static const TrackedFunctions tracked = [] {
            const TrackedFunctions names{FName("UpdateCamera").Index, FName("PostRender").Index, FName("Tick").Index};
            DebugLog::Print("tracked ProcessEvent FName indices: UpdateCamera=%d PostRender=%d Tick=%d", names.updateCamera, names.postRender, names.tick);
            return names;
        }();
        return tracked;
    }

    // Whether this is the first call that reaches `lastFrame` in the current
    // frame. Without the frame counter every call counts.
    bool FirstThisFrame(std::atomic<std::uint64_t>& lastFrame) {
        if (!GameContext::FrameCounterAddr) return true;
        const std::uint64_t frame = *reinterpret_cast<const volatile std::uint64_t*>(GameContext::FrameCounterAddr);
        return lastFrame.exchange(frame, std::memory_order_relaxed) != frame;
    }

    void LogFirstDispatch(bool& pending, const char* kind, void* object, void* function) {
        if constexpr (DebugLog::Enabled) {
            if (!pending) return;
            pending = false;
            DebugLog::Print("first %s ProcessEvent matched: object=%p function=%p", kind, object, function);
        }
    }
} // namespace

// Runs for every script call in the game; keep the untracked path minimal.
void HookRuntime::HookedProcessEvent(void* pObject, void* pFunction, void* pParms, __int64 pResult) {
    const ProcessEventDepthScope dispatch;
    auto* function = static_cast<UFunction*>(pFunction);

    if constexpr (DebugLog::Enabled) {
        static bool firstProcessEvent = true;
        if (firstProcessEvent) {
            firstProcessEvent = false;
            DebugLog::Print("first hooked ProcessEvent: object=%p function=%p params=%p result=0x%llX original=%p", pObject, pFunction, pParms, static_cast<unsigned long long>(pResult), reinterpret_cast<void*>(ProcessEventOriginal));
        }
    }

    if (function) {
        const TrackedFunctions& tracked = Tracked();
        const int32_t name = function->Name.Index;
        if (name == tracked.updateCamera) {
            static bool firstUpdateCamera = true;
            LogFirstDispatch(firstUpdateCamera, "UpdateCamera", pObject, pFunction);
            // A match updates several cameras every frame (the player's, the
            // play of the game, the spectator), and the frame update must run
            // once per frame.
            static std::atomic<std::uint64_t> lastCameraFrame{~0ull};
            if (FirstThisFrame(lastCameraFrame)) {
                // Once per frame is enough to install or verify the WndProc chain.
                WindowHookHelpers::TryHookWndProc();
                UpdateOverlayRuntime();
            }
        } else if (name == tracked.postRender) {
            static bool firstPostRender = true;
            LogFirstDispatch(firstPostRender, "PostRender", pObject, pFunction);
            GameContext::NotifyHudPostRender(static_cast<UObject*>(pObject));
        } else if (name == tracked.tick) {
            static bool firstTick = true;
            LogFirstDispatch(firstTick, "Tick", pObject, pFunction);
            // Every actor with a script Tick sends one each frame; products
            // get the first.
            static std::atomic<std::uint64_t> lastTickFrame{~0ull};
            if (dispatch.Outermost() && FirstThisFrame(lastTickFrame)) {
                ProductExtension::OnGameTick();

                if (ProductExtension::ConsumeEngineObjectsInvalidated()) {
                    DebugLog::Print("skipping interrupted Tick dispatch: a product replaced engine objects (object=%p)", pObject);
                    return;
                }
            }
        }
    }

    ProcessEventOriginal(static_cast<UObject*>(pObject), static_cast<UFunction*>(pFunction), pParms, pResult);
}
