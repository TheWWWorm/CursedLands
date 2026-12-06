#if WITH_DEV_AUTOMATION_TESTS
// CL-566 (owner, Q-129): move orders felt delayed. A unit ordered from standing still took its first step at the next
// 55 ms grid tick (0-55 ms after the click, as the original and Godot). A player's ground order (every seat's one
// path, AEIPlayerController::IssueGroundOrder) now steps it in the order's own frame, drawn from that frame on; a
// script's or an AI's order keeps the tick, and a unit already walking is not stepped twice.
#include "EIFormats_arena_terrain.h"
#include "EIGridNav.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIPlayerController.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFirstStepNowTest, "CursedLands.Campaign.Order.FirstStepAtOnce",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFirstStepNowTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance()) { Game = Context.World()->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Grid = UEIGridNav::Get(World);
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestTrue(TEXT("grid, map and hostility"), Mode && Grid && Grid->Applies() && Map && Hostility)) return false;
    Mode->CurrentZone = TEXT("gz1g");
    ei::Bytes Header(38, 0);
    const auto Put = [&](int32 Offset, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[Offset + I] = uint8(Value >> (I * 8)); };
    Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
    auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
    if (!TestTrue(TEXT("flat field"), Terrain != nullptr)) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});
    Mode->Map = Map;
    if (!TestTrue(TEXT("grid ready"), Grid->EnsureReady())) return false;

    const auto Spawn = [&](const FVector& At) -> AEIUnit*
    {
        const FTransform Transform(FRotator::ZeroRotator, At);
        auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!U) return nullptr;
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->Side = 2;
        U->FinishSpawning(Transform);
        U->bPlayerUnit = true;
        U->HP = U->Stats.MaxHP = 100.0f;
        U->Body.empty = true;
        U->WalkSpeed = 240.0f;
        U->RunSpeed = 350.0f;
        U->TurnRate = 720.0f;
        U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        auto* AI = World->SpawnActor<AEIUnitAI>();
        if (!AI) return nullptr;
        AI->Possess(U);
        Hostility->Register(U, 0.0f);
        Grid->AddUnit(U);
        return U;
    };
    AEIUnit* Hero = Spawn(FVector(500, -1600, 150));
    AEIUnit* Scripted = Spawn(FVector(500, -2600, 150));
    if (!TestTrue(TEXT("two heroes"), Hero && Scripted)) return false;
    World->BeginPlay();
    const auto Frame = [&](float Seconds) { ++GFrameCounter; World->Tick(LEVELTICK_All, Seconds); };
    for (int32 I = 0; I < 4; ++I) Frame(float(ei::nav::TickSeconds));  // settled, standing
    const ei::controls::Circle NoLimit;

    // A frame's phase a little into the interval: the next tick is 40 ms away.
    Frame(0.015f);
    const float Phase = Grid->Accumulated / float(ei::nav::TickSeconds);
    const int64 TicksAtOrder = Grid->CompletedTicks;
    const FVector HeroAt = Hero->LogicLocation(), HeroDrawnAt = Hero->GetActorLocation(), ScriptedAt = Scripted->LogicLocation();
    AEIPlayerController::IssueGroundOrder(*Hero, FVector(3000, -1600, 150), 0, NoLimit, true, {}, nullptr);
    CastChecked<AEIUnitAI>(Scripted->GetController())->OrderMove(FVector(3000, -2600, 150), true);  // a script's order
    Frame(0.016f);
    AddInfo(FString::Printf(TEXT("phase %.2f, ticks %lld -> %lld, hero logic moved %.1f cm, drawn %.1f cm, scripted %.1f cm"), Phase,
        TicksAtOrder, Grid->CompletedTicks, FVector::Dist2D(HeroAt, Hero->LogicLocation()), FVector::Dist2D(HeroDrawnAt, Hero->GetActorLocation()),
        FVector::Dist2D(ScriptedAt, Scripted->LogicLocation())));
    TestEqual(TEXT("no grid tick in the order's frame"), Grid->CompletedTicks, TicksAtOrder);
    // Before: the hero stood until the next tick, 40 ms after the click.
    TestTrue(TEXT("the player's hero stepped in its order's frame"), FVector::Dist2D(HeroAt, Hero->LogicLocation()) > 1.0);
    TestEqual(TEXT("one first step taken at once"), Grid->FirstStepsNow, 1);
    TestTrue(TEXT("a script's order keeps the tick"), FVector::Dist2D(ScriptedAt, Scripted->LogicLocation()) < 1.0);

    // Drawn from where it stood, forward every frame, through the next ticks without a jump back.
    FVector Was = HeroDrawnAt;
    double Longest = 0.0;
    int32 Backward = 0;
    for (const float Step : {0.016f, 0.016f, 0.033f, 0.016f, 0.05f, 0.016f})
    {
        Frame(Step);
        const FVector Now = Hero->GetActorLocation();
        Backward += Now.X < Was.X - 0.5 ? 1 : 0;
        Longest = FMath::Max(Longest, FVector::Dist2D(Was, Now));
        Was = Now;
    }
    AddInfo(FString::Printf(TEXT("longest frame move %.1f cm"), Longest));
    TestEqual(TEXT("never drawn backward"), Backward, 0);
    TestTrue(TEXT("no jump: under a step and a half a frame at running speed"), Longest < 350.0 * 0.055 * 1.5);
    TestTrue(TEXT("the hero ran on"), Was.X > HeroDrawnAt.X + 50.0);

    // A unit already walking is not stepped again by a new order.
    const int32 Before = Grid->FirstStepsNow;
    AEIPlayerController::IssueGroundOrder(*Hero, FVector(3000, -1500, 150), 0, NoLimit, true, {}, nullptr);
    Frame(0.005f);
    TestEqual(TEXT("no extra step for a walking unit"), Grid->FirstStepsNow, Before);
    return !HasAnyErrors();
}
#endif
