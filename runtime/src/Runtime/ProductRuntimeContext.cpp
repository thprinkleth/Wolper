#include "ProductRuntimeContext.h"

#include "src/Game/GameContext.h"
#include "src/Hooks/HookRuntime.h"
#include "src/Input/InputBinding.h"
#include "src/Runtime/ProductExtension.h"
#include "src/State/OverlayState.h"

namespace {
    ProductRuntimeContext::Update g_update;
    bool g_updateKnown = false;
    bool g_menuCloseConsumed = false;
    bool g_wasInGame = false;
    bool g_wasMenuOpen = false;
    bool g_wasHostMatchStarted = false;
    std::uint64_t g_lastUpdateSequence = 0;
    HWND g_lastUpdateWindow = nullptr;
} // namespace

namespace ProductRuntimeContext {
    bool IsReady() {
        return GameContext::moduleBase != 0;
    }

    bool BeginUpdate(const ProductFrameUpdate& frame, Update* result) {
        if (!IsReady()) return false;
        const HWND hostWindow = frame.hostWindow;
        const bool menuOpen = frame.menuOpen;
        const bool hostMatchStarted = frame.hostMatchStarted;
        if (g_updateKnown && g_lastUpdateWindow == hostWindow && g_lastUpdateSequence == frame.sequence) {
            if (result) *result = g_update;
            return true;
        }

        g_lastUpdateWindow = hostWindow;
        g_lastUpdateSequence = frame.sequence;
        g_updateKnown = true;
        g_menuCloseConsumed = false;

        HookRuntime::window = hostWindow;
        HookRuntime::originalWndProc = frame.hostWindowProc;
        overlayState.menuOpen.store(menuOpen, std::memory_order_release);

        const bool inGame = GameContext::RefreshObjects();
        const bool inDraft = GameContext::isInDraft.load(std::memory_order_acquire);
        GameContext::matchStarted.store(inGame && hostMatchStarted, std::memory_order_release);

        g_update = {
            inGame, inDraft, inGame && hostMatchStarted, menuOpen, g_wasMenuOpen && !menuOpen, g_wasHostMatchStarted && !hostMatchStarted, !inGame && g_wasInGame, frame.foreground,
        };
        g_wasMenuOpen = menuOpen;
        g_wasInGame = inGame;
        g_wasHostMatchStarted = hostMatchStarted;

        InputBinding::InvalidateGamepad();
        if (result) *result = g_update;
        return true;
    }

    bool ConsumeMenuClosed() {
        if (!g_updateKnown || !g_update.menuClosed || g_menuCloseConsumed) {
            return false;
        }
        g_menuCloseConsumed = true;
        return true;
    }
} // namespace ProductRuntimeContext
