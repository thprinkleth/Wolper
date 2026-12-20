#include "OverlayController.h"

#include "src/Game/GameContext.h"
#include "src/Game/MatchInvite.h"
#include "src/Hooks/HookRuntime.h"
#include "src/Hooks/CursorClipHook.h"
#include "src/Hooks/StreamerModeHook.h"
#include "src/Overlay/OverlayInput.h"
#include "src/Platform/DebugLog.h"
#include "src/Runtime/ProductExtension.h"
#include "src/Settings/Settings.h"
#include "src/State/OverlayState.h"
#include "src/State/StreamerMode.h"

namespace {
    bool ShouldConfineGameplayCursor() {
        if (!GameContext::isInGame.load(std::memory_order_acquire) || !GameContext::matchStarted.load(std::memory_order_acquire) || !GameContext::clientAcceptsInput.load(std::memory_order_acquire)) return false;

        auto* controller = GameContext::LocalController;
        auto* pawn = controller ? controller->Pawn : nullptr;
        auto* hud = static_cast<ATgClientHUD*>(GameContext::LocalHud);
        auto* viewport = GameContext::LocalPlayer ? GameContext::LocalPlayer->ViewportClient : nullptr;
        if (!controller || !controller->IsA(ATgPlayerController::StaticClass()) || !pawn || pawn->Controller != controller || pawn->Health <= 0 || pawn->bDeleteMe || pawn->bPendingDelete) return false;
        if (controller->bIgnoreMoveInput || controller->bIgnoreLookInput || controller->bCinematicMode || static_cast<ATgPlayerController*>(controller)->bEnableMouseCursor) return false;
        if (!hud || !hud->m_pMovie || hud->m_bShowCursor || hud->m_pMovie->bCaptureInput) return false;
        if (!viewport || viewport->bShowSystemMouseCursor || !GameContext::WorldInfo || GameContext::WorldInfo->Pauser) return false;
        return !GameContext::ReplicationInfo->bIsSpectator && !GameContext::ReplicationInfo->bOnlySpectator;
    }

    struct ObjectSnapshot {
        const void* engine = nullptr;
        const void* localPlayer = nullptr;
        const void* localController = nullptr;
        const void* hud = nullptr;
        const void* localPawn = nullptr;
        const void* replicationInfo = nullptr;
        const void* playerCamera = nullptr;
        const void* worldInfo = nullptr;
        const void* gameReplicationInfo = nullptr;
        const void* localWeapon = nullptr;
        const void* clientSettings = nullptr;
        HWND hostWindow = nullptr;
        bool inGame = false;
        bool inDraft = false;
        bool matchStarted = false;
        bool clientAcceptsInput = false;
        bool foreground = false;

        bool operator==(const ObjectSnapshot&) const = default;
    };

    void LogObjectState(const bool inGame, const bool inDraft, const bool matchStarted, const bool foreground) {
        auto* hud = GameContext::LocalHud;
        auto* gameReplicationInfo = GameContext::WorldInfo ? GameContext::WorldInfo->GRI : nullptr;
        const ObjectSnapshot current{
            GameContext::Engine, GameContext::LocalPlayer, GameContext::LocalController, hud, GameContext::LocalPawn, GameContext::ReplicationInfo, GameContext::PlayerCamera, GameContext::WorldInfo, gameReplicationInfo, GameContext::LocalWeapon, GameContext::ClientSettings, HookRuntime::window, inGame, inDraft, matchStarted, GameContext::clientAcceptsInput.load(std::memory_order_acquire),
            foreground,
        };
        static bool stateKnown = false;
        static ObjectSnapshot previous;
        if (stateKnown && current == previous) return;

        stateKnown = true;
        previous = current;
        DebugLog::Print("game-object state: inGame=%d inDraft=%d matchStarted=%d "
                        "acceptsInput=%d foreground=%d window=%p Engine=%p "
                        "LocalPlayer=%p LocalController=%p HUD=%p LocalPawn=%p "
                        "ReplicationInfo=%p PlayerCamera=%p WorldInfo=%p GRI=%p "
                        "LocalWeapon=%p ClientSettings=%p",
                        current.inGame ? 1 : 0, current.inDraft ? 1 : 0, current.matchStarted ? 1 : 0, current.clientAcceptsInput ? 1 : 0, current.foreground ? 1 : 0, current.hostWindow, current.engine, current.localPlayer, current.localController, current.hud, current.localPawn, current.replicationInfo, current.playerCamera, current.worldInfo, current.gameReplicationInfo, current.localWeapon,
                        current.clientSettings);
    }
} // namespace

void UpdateOverlayRuntime() {
    static bool wasInGame = false;
    static bool wasHostMatchStarted = false;
    static bool wasMenuOpen = false;
    static bool wasProductInputCaptured = false;
    static bool menuHudStateApplied = false;
    static ATgClientHUD* menuHud = nullptr;
    static bool menuHudRestorePending = false;
    static bool menuHudRestoreAfterExit = false;

    ProductExtension::Refresh();
    MatchInvite::EnsureInstalled();

    const bool inGame = GameContext::RefreshObjects();
    const StreamerMode::Options streamerOptions{overlayState.streamerHideLocal, overlayState.streamerHideOthers, overlayState.streamerHideFriends};
    const bool streamerHidesAny = overlayState.streamerMode && (streamerOptions.hideLocal || streamerOptions.hideOthers);
    StreamerMode::Configure(streamerHidesAny && !overlayState.streamerGameOnly, streamerOptions);
    StreamerModeHook::Update(streamerHidesAny, streamerOptions);
    const bool inDraft = GameContext::isInDraft.load(std::memory_order_acquire);
    const bool foreground = HookRuntime::window && GetForegroundWindow() == HookRuntime::window;
    const bool hostMatchStarted = GameContext::matchStarted.load(std::memory_order_acquire);
    const bool matchEnded = wasHostMatchStarted && !hostMatchStarted;
    wasHostMatchStarted = hostMatchStarted;
    LogObjectState(inGame, inDraft, hostMatchStarted, foreground);

    const bool leftGame = !inGame && wasInGame;
    const bool gameplaySessionEnded = matchEnded || leftGame;
    if (gameplaySessionEnded) {
        if (menuHudStateApplied) {
            menuHudRestorePending = true;
            menuHudRestoreAfterExit = matchEnded && !leftGame;
        }
        if (leftGame && menuHudRestoreAfterExit) {
            menuHudRestorePending = true;
            menuHudRestoreAfterExit = false;
        }
        ResetOverlaySessionState();
        ResetFeatureKeybindState();
    }
    wasInGame = inGame;

    const bool menuOpen = overlayState.menuOpen.load(std::memory_order_acquire);
    if (!menuOpen) RefreshSettingsStorage();

    if (foreground) {
        HandleFeatureKeybinds();
    }

    auto* currentHud = static_cast<ATgClientHUD*>(GameContext::LocalHud);
    if (hostMatchStarted) {
        menuHudRestorePending = false;
        menuHudRestoreAfterExit = false;
    } else if (menuHudRestorePending && !menuOpen && GameContext::ApplyMenuHudState(false)) {
        menuHudRestorePending = false;
        menuHudStateApplied = false;
        menuHud = nullptr;
    }
    if (menuOpen && inGame && currentHud && (!wasMenuOpen || currentHud != menuHud)) {
        menuHudStateApplied = GameContext::ApplyMenuHudState(true);
        menuHud = menuHudStateApplied ? currentHud : nullptr;
    } else if (menuOpen && inGame && currentHud && menuHudStateApplied) {
        GameContext::SetOverlayLookInputSuppressed(true);
    } else if (wasMenuOpen && !menuOpen) {
        if (menuHudStateApplied && currentHud == menuHud) {
            GameContext::ApplyMenuHudState(false);
        }
        menuHudStateApplied = false;
        menuHud = nullptr;
        SaveSettings();
    }
    wasMenuOpen = menuOpen;

    ProductExtension::UpdateFrame(HookRuntime::window, HookRuntime::originalWndProc, menuOpen, foreground, hostMatchStarted);

    const bool productInputCaptured = ProductExtension::ShouldCaptureInput();
    if (productInputCaptured) {
        GameContext::SetOverlayLookInputSuppressed(true);
    } else if (wasProductInputCaptured && !menuOpen) {
        GameContext::SetOverlayLookInputSuppressed(false);
    }
    wasProductInputCaptured = productInputCaptured;
    CursorClipHook::SetGameplayCursorActive(!overlayState.menuOpen.load(std::memory_order_acquire) && !productInputCaptured && ShouldConfineGameplayCursor());
}
