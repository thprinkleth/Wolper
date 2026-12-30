#pragma once

#include "SDK.hpp"

namespace GameContext {
    extern DWORD_PTR UEngineAddr;
    // The engine's frame counter (GFrameCounter), or 0 when its signature
    // was not found.
    extern DWORD_PTR FrameCounterAddr;
    extern UEngine* Engine;
    extern ULocalPlayer* LocalPlayer;
    extern APlayerController* LocalController;
    extern AHUD* LocalHud;
    extern APawn* LocalPawn;
    extern ATgRepInfo_Player* ReplicationInfo;
    extern ATgPlayerCamera* PlayerCamera;
    extern AWorldInfo* WorldInfo;
    extern ATgDevice* LocalWeapon;
    extern UTgClientSettings* ClientSettings;

    extern std::atomic_bool isInGame;
    extern std::atomic_bool isInDraft;
    extern std::atomic_bool matchStarted;
    extern std::atomic_bool clientAcceptsInput;
    extern uintptr_t moduleBase;

    // Refreshes the object chain and match lifecycle together on the game thread.
    bool RefreshObjects();
    void UpdateMatchLifecycle();
    void NotifyHudPostRender(UObject* object);
    // The player's own character is alive and under their control in a started match with no pointer
    // on screen, so the mouse aims. Game thread only.
    bool MouseAims();
    void FindClientSettings();
    bool IsGameReticleDisabledByConfig();
    bool IsGameReticleConfigDetected();
    void UpdateNativeReticle(bool hideReticle);
    void SetOverlayLookInputSuppressed(bool suppressed);
    // Blurs the match and hides the game's HUD, or undoes both. False when no match HUD is up.
    bool ApplyBlurredBackdrop(bool blurred);
    bool ApplyMenuHudState(bool menuOpen);
    int CountHudScenesExcludingVgs();
    // The match's public ID, the one match histories show, from the match server's URL. 0 outside a
    // match. The game's own match data only has its internal ID. Game thread only.
    std::uint32_t PublicMatchId();

    // Some modes have the server play a killcam or the play of the game as a time lapse: until it ends, everyone's
    // places, health and scores on this client are those of back then. Game thread only.
    inline bool InTimeLapse() {
        return LocalController && LocalController->bIsInTimelapse;
    }

    // Gates, siege engines and pets have a player's info of their own. TgRepInfo_Player.IsBot tells them from the players,
    // AI champions among those.
    inline bool TakesPart(const ATgRepInfo_Player& player) {
        return !player.bBot || player.r_bForceNotBot;
    }
} // namespace GameContext
