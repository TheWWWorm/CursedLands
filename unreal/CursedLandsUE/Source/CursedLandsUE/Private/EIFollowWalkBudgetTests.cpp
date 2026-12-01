#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-d5e7f40 (unit.gd _follow_walk(to, 3 x d + 10)): an ordinary follow walk planned its grid route with
// no budget, so a follower took any way round however long; the route now carries the walk's limit in metres.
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFollowWalkBudgetTest, "CursedLands.Campaign.Follow.WalkBudget",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFollowWalkBudgetTest::RunTest(const FString& Parameters)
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
    AEIUnit* Follower = Mode->SpawnUnit(Spec(TEXT("Zak"), FVector(1000, -2362.5, 0), 0), true);
    if (!TestNotNull(TEXT("a follower"), Follower)) return false;
    Mode->Party.Add(Follower);
    Follower->bAggressive = false;
    auto* AI = Cast<AEIUnitAI>(Follower->GetController());
    if (!TestNotNull(TEXT("its AI"), AI)) return false;
    Follower->HoldActionAtMost(0.0f);
    const FVector Far(3000, -2362.5, 0);  // 20 m along open ground

    // The grid plans the walk's route with the walk's limit (Grid::pathFits refuses a detour beyond it; a clear line
    // needs no block route, as in Godot).
    const auto RowLimit = [&]() -> double
    {
        const UEIGridNav::FRow* Row = Grid->RowOf(Follower);
        return Row ? Row->Limit : -1.0;
    };
    AI->FollowWalk(Far, 3.0 * 20.0 + 10.0);
    TestTrue(TEXT("the follow walk starts"), AI->bFollowMove && AI->IsOrdered());
    TestEqual(TEXT("its grid route carries the follow budget, 3 x distance + 10"), RowLimit(), 70.0);
    TestEqual(TEXT("the motor's next request starts unbounded again"), AI->GridLimit, 1e6);
    AI->StopMovement();
    AI->FollowWalk(Far);
    TestTrue(TEXT("no budget given: the walk starts"), AI->bFollowMove && AI->IsOrdered());
    TestEqual(TEXT("and its route is unbounded"), RowLimit(), 1e6);
    AI->StopMovement();
    return true;
}
#endif
