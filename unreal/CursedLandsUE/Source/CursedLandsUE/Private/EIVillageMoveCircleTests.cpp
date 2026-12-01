#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-d088680 (unit.gd _outside_village_move, session.gd "move"'s village_limit): a village move order keeps
// its circle. The clamped destination is inside, but a detour that leads out of the circle fails the order with
// "no path"; before, only Follow orders carried the circle and a detour round an obstacle walked 19 steps outside.
#include "EICampaignSubsystem.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Navigation/PathFollowingComponent.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/UnrealType.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIVillageMoveCircleTest, "CursedLands.Campaign.Navigation.VillageMoveCircle",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIVillageMoveCircleTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with an open campaign"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated native campaign world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("actual campaign authority installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Grid = UEIGridNav::Get(World);
    auto* Campaign = UEICampaignSubsystem::Get(World);
    if (!TestTrue(TEXT("actual mode, map, Grid and campaign state"),
        Mode && Map && Grid && Grid->Applies() && Campaign)) return false;
    TGuardValue<bool> Resume(Campaign->bArrivalResume, false);
    Mode->Map = Map;
    Mode->CurrentZone = TEXT("bz1g");
    Mode->CurrentMap = TEXT("basegipat");
    Mode->CurrentMob = TEXT("basecam");

    ei::Bytes Header(38, 0);
    const auto Put = [&](int32 Offset, uint32 Value)
    {
        for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
    };
    Put(0, ei::Terrain::MP_MAGIC);
    Put(8, 2);
    Put(12, 2);
    Put(16, 2);
    Put(20, 256);
    Put(28, 64);
    auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
    if (!TestTrue(TEXT("flat terrain for the exact restriction test"), Terrain != nullptr)) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});
    if (!TestTrue(TEXT("campaign Grid built"), Grid->EnsureReady())) return false;

    const auto Hero = Game->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"), true);
    if (!TestTrue(TEXT("stock unit appearance"), Hero.bFound && !Hero.Figure.IsEmpty())) return false;
    const ei::controls::Circle Circle{25.375f, 23.625f, 6.375f};
    const FVector Outside(3190, -2362.5, 0);
    const auto Spec = [&](const TCHAR* Name, const FVector& Location, int32 Side)
    {
        FEIUnitSpawn S;
        S.Name = Name;
        S.Prototype = TEXT("Human Hero");
        S.Template = Hero.Figure;
        S.Complexion = Hero.Complexion;
        S.Location = Location;
        S.Side = Side;
        return S;
    };
    AEIUnit* Walker = Mode->SpawnUnit(Spec(TEXT("Zak"), Outside, 0), true);
    if (!TestNotNull(TEXT("a party unit"), Walker)) return false;
    Mode->Party.Add(Walker);
    Walker->bAggressive = false;
    auto* AI = Cast<AEIUnitAI>(Walker->GetController());
    if (!TestNotNull(TEXT("its AI"), AI)) return false;
    const FVector Inside(2900, -2362.5, 0);

    // Issue: the order, from just outside the circle (an older save's position) towards a point inside.
    // Then a step back in, and a step outwards; returns whether the outward step ended the order.
    const auto Probe = [&](const FString& Label, const TFunction<void()>& Issue) -> bool
    {
        Walker->SetActorLocation(FVector(Outside.X, Outside.Y, Walker->GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
        Walker->HoldActionAtMost(0.0f);
        Issue();
        static_cast<AActor*>(AI)->Tick(0.0f);
        const FAIRequestID Route = AI->GetCurrentMoveRequestID();
        if (!TestTrue(Label + TEXT(" starts a real route"), Route.IsValid() && AI->GetMoveStatus() == EPathFollowingStatus::Moving)) return false;
        const int32 Stops = AI->VillageMoveStops;
        auto* Move = Walker->GetCharacterMovement();
        Move->Velocity = FVector(-100, 0, 0);
        static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);
        TestTrue(Label + TEXT(" lets a unit outside the circle walk back in"),
            AI->VillageMoveStops == Stops && AI->GetCurrentMoveRequestID() == Route);
        Move->Velocity = FVector(100, 0, 0);
        static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);
        Move->Velocity = FVector::ZeroVector;
        const bool bStopped = AI->VillageMoveStops == Stops + 1;
        TestEqual(Label + TEXT(": the route ends exactly when the order is stopped"), !AI->GetCurrentMoveRequestID().IsValid(), bStopped);
        return bStopped;
    };

    TestTrue(TEXT("a village ground click: the detour out of the circle fails the order"), Probe(TEXT("ground click"), [&]
    {
        AEIPlayerController::IssueGroundOrder(*Walker, Inside, 0, Circle, false);
    }));
    TestTrue(TEXT("a village swarm click carries the circle too"), Probe(TEXT("swarm click"), [&]
    {
        AEIPlayerController::IssueGroundOrder(*Walker, Inside, 0, Circle, false, TOptional<int32>(-1));
    }));
    TestFalse(TEXT("no circle (a field, or an open exit's click): the order walks on"), Probe(TEXT("unrestricted click"), [&]
    {
        AEIPlayerController::IssueGroundOrder(*Walker, Inside, 0, ei::controls::Circle(), false);
    }));
    TestFalse(TEXT("the stick's walk_exit: a step on an open exit's corridor is allowed"), Probe(TEXT("stick on the corridor"), [&]
    {
        AI->OrderMove(Inside, false);
        AI->LimitOrderToCircle(Circle, [](const FVector&) { return true; });
    }));
    TestTrue(TEXT("the stick's walk_exit off the corridor is held to the circle"), Probe(TEXT("stick off the corridor"), [&]
    {
        AI->OrderMove(Inside, false);
        AI->LimitOrderToCircle(Circle, [](const FVector&) { return false; });
    }));
    TestFalse(TEXT("a later order (a script's walk) carries no circle of its own"), Probe(TEXT("later order"), [&]
    {
        AEIPlayerController::IssueGroundOrder(*Walker, Inside, 0, Circle, false);
        Walker->MoveTo(Inside, false);
    }));
    return true;
}
#endif
