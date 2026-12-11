#if WITH_DEV_AUTOMATION_TESTS
// PAR-32bd440: the camera's see-through fade needed the authority's game mode and followed its whole Party, so a
// co-op guest (no game mode) never had it. It now follows the seat's own living units through the seat primitives,
// on the host and on every guest (camera_fade.gd runs on every peer). This world has no game mode, as a guest's.
#include "EICameraPawn.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraSeeThroughSeatTest, "CursedLands.Campaign.Camera.SeeThroughFollowsTheSeat",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICameraSeeThroughSeatTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance()) { Game = Context.World()->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    const int32 OldStyle = EIOptions::Get("camera_style"), OldSee = EIOptions::Get("cam_see_through");
    ON_SCOPE_EXIT { EIOptions::Set("camera_style", OldStyle); EIOptions::Set("cam_see_through", OldSee); };
    EIOptions::Set("camera_style", 1);
    EIOptions::Set("cam_see_through", 1);
    if (!TestNull(TEXT("no game mode, as on a guest"), World->GetAuthGameMode())) return false;
    auto* PC = World->SpawnActor<AEIPlayerController>();
    AEIUnit* Hero = World->SpawnActor<AEIUnit>(FVector(0.0, 0.0, 200.0), FRotator::ZeroRotator);
    AEICameraPawn* Camera = World->SpawnActor<AEICameraPawn>();
    AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
    if (!TestTrue(TEXT("a seat, a hero, a camera and a map"), PC && Hero && Camera && Map)) return false;
    if (World->GetFirstPlayerController() != PC)
    {
        if (APlayerController* First = World->GetFirstPlayerController()) World->RemoveController(First);
        World->AddController(PC);
    }
    Hero->bPlayerUnit = true;
    Hero->Stats.MaxHP = Hero->HP = 50.0f;
    PC->SetParty({Hero});
    Camera->SetMap(Map);
    if (!PC->PlayerCameraManager) PC->SpawnPlayerCameraManager();  // an isolated world's controller has none yet
    PC->SetViewTarget(Camera);
    if (!TestTrue(TEXT("the seat views through the camera"), PC->GetViewTarget() == Camera)) return false;
    TArray<uint64> Mine;
    PC->SeatOwnLivingUnits(Mine);
    if (!TestEqual(TEXT("the seat's own living unit"), Mine.Num(), 1)) return false;
    FVector Feet;
    TestTrue(TEXT("the host's feet primitive gives the feet"), PC->SeatUnitFeet(Mine[0], Feet)
        && FMath::IsNearlyEqual(Feet.Z, Hero->GetActorLocation().Z - Hero->GetSimpleCollisionHalfHeight(), 0.01));
    Camera->SeeThroughTick(0.1f);
    TestTrue(TEXT("the fade runs without a game mode (before: off)"), Camera->bSeeThroughActive);
    EIOptions::Set("cam_see_through", 0);
    Camera->SeeThroughTick(0.1f);
    TestFalse(TEXT("the option off clears it"), Camera->bSeeThroughActive);
    return !HasAnyErrors();
}
#endif
