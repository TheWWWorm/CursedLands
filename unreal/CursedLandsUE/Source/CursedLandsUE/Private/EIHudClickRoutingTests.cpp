#if WITH_DEV_AUTOMATION_TESTS
#include "EIHUD.h"
#include "EIPlayerController.h"
#include "EIFormats_hud.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// CL-532: the host (AEIHUD::ClickHud) and every co-op seat (AEIHUD::ClickCoopHud) routed HUD presses through two
// separate lists in different orders; the guest alone kept a fallback for the unit panel's body (at 180 x 220), and the
// host let a press on the body through to the field. Both now call ClickFieldHud, which takes UnitPanel._has_point's
// toggle and 185 x 225 body. The guest seat's half is in CursedLands.Coop.Player.NormalHUD; this is the host seat's.
// Both are rendered tests: test_unreal_arena_ai with EI_UE_AI_RENDERED=1.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHudClickRoutingTest, "CursedLands.Campaign.Hud.SharedClickRouting",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)  // a sized viewport to press on
bool FEIHudClickRoutingTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* W = Context.World(); W && W->GetGameInstance())
            {
                GI = W->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    UGameViewportClient* Viewport = GI->GetGameViewportClient();
    if (!TestNotNull(TEXT("game viewport"), Viewport)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ULocalPlayer* Player = nullptr;
    AEIPlayerController* PC = nullptr;
    ON_SCOPE_EXIT
    {
        if (PC) PC->Player = nullptr;
        if (Player) { Player->PlayerRemoved(); Player->PlayerController = nullptr; Player->ViewportClient = nullptr; }
        GEngine->DestroyWorldContext(World);
        World->DestroyWorld(false);
    };
    World->InitializeActorsForPlay(FURL());
    PC = World->SpawnActor<AEIPlayerController>();
    if (!TestNotNull(TEXT("host seat"), PC)) return false;
    Player = NewObject<ULocalPlayer>(GEngine);
    Player->PlayerAdded(Viewport, INDEX_NONE);
    PC->Player = Player;
    Player->PlayerController = PC;
    PC->ClientSetHUD(AEIHUD::StaticClass());
    AEIHUD* HUD = Cast<AEIHUD>(PC->GetHUD());
    if (!TestNotNull(TEXT("the host's game HUD"), HUD)) return false;
    int32 W = 0, H = 0;
    PC->GetViewportSize(W, H);
    if (!TestTrue(TEXT("a viewport to press on"), W > 0 && H > 0)) return false;
    if (!TestTrue(TEXT("the field's widgets show"), HUD->FieldWidgetsVisible())) return false;
    const float K = ei::hud::topScale(float(W), float(H));
    // Before: the host's list had no body test, so this press went on to the field.
    TestTrue(TEXT("the unit panel's body takes the host's press"), HUD->ClickHud(120.f * K, 120.f * K));
    TestTrue(TEXT("up to its 185 x 225 edge"), HUD->ClickHud(183.f * K, 223.f * K));
    TestFalse(TEXT("past the body the press reaches the field"), HUD->ClickHud(188.f * K, 300.f * K));
    const int32 Keys = HUD->PanelClicks;
    TestTrue(TEXT("a tab still turns the page"), HUD->ClickHud(10.f * K, 115.f * K) && HUD->PanelClicks == Keys + 1);
    return true;
}
#endif
