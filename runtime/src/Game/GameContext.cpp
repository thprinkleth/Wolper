#include "GameContext.h"

#include "SDK.hpp"

namespace {
    constexpr int kHiddenReticleConfigValue = 9;
    constexpr int kClientSettingsRetryFrames = 120;

    std::atomic_bool g_gameReticleConfigDetected{false};
    int g_clientSettingsRetryFrames = 0;
    int g_clientSettingsObjectIndex = -1;
    std::uintptr_t g_matchIdentity = 0;
    int g_lastMatchSeconds = 0;
    bool g_matchLifecycleReady = false;

    struct HudClass {
        const char* name;
        UClass* type = nullptr;
        const UClass* lastChecked = nullptr;
        bool lastResult = false;
    };

    HudClass g_clientHud{"TgClientHUD"};
    HudClass g_lobbyHud{"TgLobbyHUD"};
    HudClass g_gameHud{"TgGameHUD"};

    bool MatchesHudClass(const UClass* hudClass, HudClass& expected) {
        for (auto* type = const_cast<UClass*>(hudClass); type; type = static_cast<UClass*>(type->SuperField)) {
            if (expected.type) {
                if (type == expected.type) return true;
                continue;
            }
            if (type->GetName() == expected.name && type->Outer && type->Outer->GetName() == "TgClient") {
                expected.type = type;
                return true;
            }
        }
        return false;
    }

    bool IsHudClass(const AHUD* hud, HudClass& expected) {
        const UClass* hudClass = hud ? hud->Class : nullptr;
        if (!hudClass) return false;
        if (hudClass != expected.lastChecked) {
            expected.lastResult = MatchesHudClass(hudClass, expected);
            expected.lastChecked = hudClass;
        }
        return expected.lastResult;
    }

    bool IsObjectAtIndex(UObject* object, int objectIndex) {
        if (!object || objectIndex < 0) return false;

        auto& objects = UObject::GetGlobalObjects();
        const auto index = static_cast<size_t>(objectIndex);
        if (index >= objects.Num()) return false;
        if (!objects.IsValidIndex(index)) return false;
        return objects.GetByIndex(index) == object;
    }

    UUIHudCenter* FindMappedHudCenter(int* objectIndex) {
        if (objectIndex) *objectIndex = -1;

        APlayerController* const controller = GameContext::LocalController;
        AHUD* const baseHud = controller ? controller->myHUD : nullptr;
        if (!IsHudClass(baseHud, g_gameHud)) return nullptr;

        UUIGameMoviePlayer* const movie = static_cast<ATgGameHUD*>(baseHud)->m_pMovie;
        if (!movie) return nullptr;

        static const FName hudCenterKey("UIHudCenter");
        UTgGfxScene* const* const sceneValue = FindMapValueByName(movie->m_Scenes, hudCenterKey);
        UTgGfxScene* const scene = sceneValue ? *sceneValue : nullptr;
        if (!scene || !scene->IsA(UUIHudCenter::StaticClass())) return nullptr;

        auto* const center = static_cast<UUIHudCenter*>(scene);
        const int index = center->ObjectInternalInteger;
        if (!IsObjectAtIndex(center, index)) return nullptr;

        if (objectIndex) *objectIndex = index;
        return center;
    }

    UUIHudCenter* FindHudCenter(int* objectIndex) {
        if (objectIndex) *objectIndex = -1;
        if (UUIHudCenter* const mapped = FindMappedHudCenter(objectIndex)) return mapped;

        return nullptr;
    }

    void ApplyLiveReticleVisibility(bool hideReticle) {
        static UUIHudCenter* hudCenter = nullptr;
        static int hudCenterObjectIndex = -1;
        static bool visibilityApplied = false;
        static bool lastHideReticle = false;

        if (hudCenter && !IsObjectAtIndex(hudCenter, hudCenterObjectIndex)) {
            hudCenter = nullptr;
            hudCenterObjectIndex = -1;
            visibilityApplied = false;
        }

        if (!hideReticle && !visibilityApplied) return;
        if (visibilityApplied && lastHideReticle == hideReticle) {
            if (hideReticle && hudCenter) {
                int currentIndex = -1;
                if (UUIHudCenter* const current = FindMappedHudCenter(&currentIndex)) {
                    hudCenter = current;
                    hudCenterObjectIndex = currentIndex;
                }
                hudCenter->m_bReticleVisible = false;
            }
            return;
        }

        if (!hudCenter) {
            hudCenter = FindHudCenter(&hudCenterObjectIndex);
        }
        if (!hudCenter) return;

        hudCenter->m_bReticleVisible = !hideReticle;
        visibilityApplied = true;
        lastHideReticle = hideReticle;
        if (!hideReticle) {
            hudCenter = nullptr;
            hudCenterObjectIndex = -1;
            visibilityApplied = false;
        }
    }
} // namespace

namespace GameContext {
    DWORD_PTR UEngineAddr = 0;
    DWORD_PTR FrameCounterAddr = 0;
    UEngine* Engine = nullptr;
    ULocalPlayer* LocalPlayer = nullptr;
    APlayerController* LocalController = nullptr;
    AHUD* LocalHud = nullptr;
    APawn* LocalPawn = nullptr;
    ATgRepInfo_Player* ReplicationInfo = nullptr;
    ATgPlayerCamera* PlayerCamera = nullptr;
    AWorldInfo* WorldInfo = nullptr;
    ATgDevice* LocalWeapon = nullptr;
    UTgClientSettings* ClientSettings = nullptr;

    std::atomic_bool isInGame{false};
    std::atomic_bool isInDraft{false};
    std::atomic_bool matchStarted{false};
    std::atomic_bool clientAcceptsInput{false};
    uintptr_t moduleBase = 0;

    bool RefreshObjects() {
        Engine = UEngineAddr ? reinterpret_cast<UEngine*>(*reinterpret_cast<uintptr_t*>(UEngineAddr)) : nullptr;
        LocalPlayer = nullptr;
        LocalController = nullptr;
        LocalHud = nullptr;
        LocalPawn = nullptr;
        ReplicationInfo = nullptr;
        PlayerCamera = nullptr;
        WorldInfo = nullptr;
        LocalWeapon = nullptr;

        if (!Engine || !Engine->GamePlayers.IsValidIndex(0)) {
            isInGame.store(false, std::memory_order_release);
            isInDraft.store(false, std::memory_order_release);
            clientAcceptsInput.store(false, std::memory_order_release);
            UpdateMatchLifecycle();
            return false;
        }

        LocalPlayer = Engine->GamePlayers[0];
        if (!LocalPlayer) {
            isInGame.store(false, std::memory_order_release);
            isInDraft.store(false, std::memory_order_release);
            clientAcceptsInput.store(false, std::memory_order_release);
            UpdateMatchLifecycle();
            return false;
        }

        LocalController = LocalPlayer->Actor;
        if (!LocalController) {
            isInGame.store(false, std::memory_order_release);
            isInDraft.store(false, std::memory_order_release);
            clientAcceptsInput.store(false, std::memory_order_release);
            UpdateMatchLifecycle();
            return false;
        }

        WorldInfo = LocalController->WorldInfo;

        LocalHud = LocalController->myHUD;
        auto* hud = IsHudClass(LocalHud, g_clientHud) ? static_cast<ATgClientHUD*>(LocalHud) : nullptr;
        const bool acceptsInput = hud && hud->m_pMovie ? !hud->m_pMovie->bCaptureInput : true;
        clientAcceptsInput.store(acceptsInput, std::memory_order_release);
        const bool inDraft = IsHudClass(hud, g_lobbyHud) && (static_cast<ATgLobbyHUD*>(hud)->m_nQueueState == 3 || static_cast<ATgLobbyHUD*>(hud)->m_nQueueState == 4);
        isInDraft.store(inDraft, std::memory_order_release);

        LocalPawn = LocalController->AcknowledgedPawn;
        if (!LocalPawn) LocalPawn = LocalController->Pawn;
        ReplicationInfo = static_cast<ATgRepInfo_Player*>(LocalController->PlayerReplicationInfo);
        PlayerCamera = static_cast<ATgPlayerCamera*>(LocalController->PlayerCamera);
        if (LocalPawn) LocalWeapon = static_cast<ATgDevice*>(LocalPawn->Weapon);

        const bool inGame = WorldInfo && IsHudClass(hud, g_gameHud) && ReplicationInfo && PlayerCamera;
        isInGame.store(inGame, std::memory_order_release);
        // Tick callbacks can refresh again between UpdateCamera and PostRender.
        // Publish lifecycle readiness with every completed object refresh so
        // those callbacks cannot disarm the owner's HUD match-start signal.
        UpdateMatchLifecycle();
        return inGame;
    }

    void UpdateMatchLifecycle() {
        AGameReplicationInfo* game = WorldInfo ? WorldInfo->GRI : nullptr;
        const std::uintptr_t identity = reinterpret_cast<std::uintptr_t>(game);
        const int elapsedSeconds = game ? game->ElapsedTime : 0;
        const bool restarted = game && identity == g_matchIdentity && elapsedSeconds + 5 < g_lastMatchSeconds;

        if (identity != g_matchIdentity || restarted) {
            g_matchIdentity = identity;
            matchStarted.store(false, std::memory_order_release);
        }

        g_matchLifecycleReady = isInGame.load(std::memory_order_acquire) && game && !game->bMatchIsOver;
        if (!g_matchLifecycleReady) {
            matchStarted.store(false, std::memory_order_release);
        }
        g_lastMatchSeconds = game ? elapsedSeconds : 0;
    }

    void NotifyHudPostRender(UObject* object) {
        if (!object || !LocalHud || object != LocalHud) {
            return;
        }

        if (!isInGame.load(std::memory_order_acquire) || !g_matchLifecycleReady) {
            matchStarted.store(false, std::memory_order_release);
            return;
        }
        matchStarted.store(true, std::memory_order_release);
    }

    bool MouseAims() {
        if (!isInGame.load(std::memory_order_acquire) || !matchStarted.load(std::memory_order_acquire) || !clientAcceptsInput.load(std::memory_order_acquire)) return false;

        auto* controller = LocalController;
        auto* pawn = controller ? controller->Pawn : nullptr;
        auto* hud = static_cast<ATgClientHUD*>(LocalHud);
        auto* viewport = LocalPlayer ? LocalPlayer->ViewportClient : nullptr;
        if (!controller || !controller->IsA(ATgPlayerController::StaticClass()) || !pawn || pawn->Controller != controller || pawn->Health <= 0 || pawn->bDeleteMe || pawn->bPendingDelete) return false;
        if (controller->bIgnoreMoveInput || controller->bIgnoreLookInput || controller->bCinematicMode || static_cast<ATgPlayerController*>(controller)->bEnableMouseCursor) return false;
        if (!hud || !hud->m_pMovie || hud->m_bShowCursor || hud->m_pMovie->bCaptureInput) return false;
        if (!viewport || viewport->bShowSystemMouseCursor || !WorldInfo || WorldInfo->Pauser) return false;
        return !ReplicationInfo->bIsSpectator && !ReplicationInfo->bOnlySpectator;
    }

    void FindClientSettings() {
        ClientSettings = nullptr;
        g_clientSettingsObjectIndex = -1;
        auto& objects = UObject::GetGlobalObjects();
        for (int i = static_cast<int>(objects.Num()) - 1; i >= 0; --i) {
            if (!objects.IsValidIndex(i)) continue;
            UObject* object = objects.GetByIndex(i);
            if (!object || !object->IsA(UTgClientSettings::StaticClass())) continue;
            if (object->GetName() == "Default__TgClientSettings") continue;
            ClientSettings = static_cast<UTgClientSettings*>(object);
            g_clientSettingsObjectIndex = i;
            break;
        }
        g_clientSettingsRetryFrames = ClientSettings ? 0 : kClientSettingsRetryFrames;
    }

    bool IsGameReticleDisabledByConfig() {
        if (ClientSettings && !IsObjectAtIndex(ClientSettings, g_clientSettingsObjectIndex)) {
            ClientSettings = nullptr;
            g_clientSettingsObjectIndex = -1;
            g_clientSettingsRetryFrames = 0;
        }

        if (!ClientSettings) {
            if (g_clientSettingsRetryFrames > 0) {
                --g_clientSettingsRetryFrames;
                g_gameReticleConfigDetected.store(false, std::memory_order_release);
                return false;
            }
            FindClientSettings();
        }

        const bool detected = ClientSettings && ClientSettings->nReticleType == kHiddenReticleConfigValue && ClientSettings->nReticleColor == kHiddenReticleConfigValue;
        g_gameReticleConfigDetected.store(detected, std::memory_order_release);
        return detected;
    }

    bool IsGameReticleConfigDetected() {
        return g_gameReticleConfigDetected.load(std::memory_order_acquire);
    }

    void UpdateNativeReticle(bool hideReticle) {
        ApplyLiveReticleVisibility(hideReticle);
    }

    std::uint32_t PublicMatchId() {
        auto* const engine = static_cast<UGameEngine*>(Engine);
        if (!engine || !engine->IsA(UGameEngine::StaticClass())) return 0;
        constexpr std::wstring_view kOption = L"map_instance_id=";
        const TArray<FString>& options = engine->LastURL.Op;
        for (size_t index = 0; index < options.Num(); ++index) {
            if (!options[index].IsValid() || !std::wstring_view(options[index].c_str()).starts_with(kOption)) continue;
            const wchar_t* const digits = options[index].c_str() + kOption.size();
            wchar_t* end = nullptr;
            const unsigned long matchId = std::wcstoul(digits, &end, 10);
            return end != digits && *end == L'\0' ? static_cast<std::uint32_t>(matchId) : 0;
        }
        return 0;
    }

    int CountHudScenesExcludingVgs() {
        if (!LocalHud) return 0;

        auto* hud = static_cast<ATgClientHUD*>(LocalHud);
        int count = 0;
        for (int i = 0; i < hud->m_SceneStack.Num(); ++i) {
            if (!hud->m_SceneStack.IsValidIndex(i)) continue;
            auto* scene = hud->m_SceneStack[i];
            if (!scene) continue;
            if (scene->IsA(UUIHudVGS::StaticClass())) continue;
            ++count;
        }
        return count;
    }

    void SetOverlayLookInputSuppressed(const bool suppressed) {
        if (!LocalController) return;
        auto* const controller = static_cast<ATgPlayerController*>(LocalController);
        controller->bIgnoreLookInput = suppressed;
    }

    bool ApplyBlurredBackdrop(const bool blurred) {
        if (!LocalController || !LocalHud || !LocalController->IsA(ATgPlayerController::StaticClass()) || !IsHudClass(LocalHud, g_clientHud)) {
            return false;
        }
        if (blurred && !isInGame.load(std::memory_order_acquire)) return false;

        auto* hud = static_cast<ATgClientHUD*>(LocalHud);
        auto* controller = static_cast<ATgPlayerController*>(LocalController);

        if (blurred) {
            controller->SetBlur(1.0f, 2.0f, 2.0f);
            hud->HideHUD();
            return true;
        }

        controller->SetBlur(0.0f, 0.0f, 0.0f);
        hud->ShowHUD();
        return true;
    }

    bool ApplyMenuHudState(bool menuOpen) {
        if (!ApplyBlurredBackdrop(menuOpen)) return false;
        SetOverlayLookInputSuppressed(menuOpen);
        return true;
    }

} // namespace GameContext
