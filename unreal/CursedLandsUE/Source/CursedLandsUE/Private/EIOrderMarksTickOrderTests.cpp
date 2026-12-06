#if WITH_DEV_AUTOMATION_TESTS
// CL-566: the selection triangle trailed a running hero. The grid draws the units in the world's tickable pass (after
// the physics tick groups) and the order marks ticked in the default group before it, so every frame they read where
// the hero had been drawn the frame before. They now tick after the units are drawn.
#include "EIFormats_arena_terrain.h"
#include "EIGridNav.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIOrderMarks.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFigureComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOrderMarksTickOrderTest, "CursedLands.Campaign.Selection.MarksFollowThisFrame",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOrderMarksTickOrderTest::RunTest(const FString& Parameters)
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

    // A hero running on the grid, its AI ticking in its own actor tick as in a game.
    const FTransform Transform(FRotator::ZeroRotator, FVector(500, -1600, 150));
    auto* Hero = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!TestNotNull(TEXT("hero"), Hero)) return false;
    Hero->AutoPossessAI = EAutoPossessAI::Disabled;
    Hero->Side = 2;
    Hero->FinishSpawning(Transform);
    Hero->bPlayerUnit = true;
    Hero->HP = Hero->Stats.MaxHP = 100.0f;
    Hero->Body.empty = true;
    Hero->WalkSpeed = 240.0f;
    Hero->RunSpeed = 350.0f;
    Hero->TurnRate = 720.0f;
    Hero->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
    auto* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestNotNull(TEXT("its AI"), AI)) return false;
    AI->Possess(Hero);
    Hostility->Register(Hero, 0.0f);
    Grid->AddUnit(Hero);
    auto* Marks = World->SpawnActor<AEIOrderMarks>();
    if (!TestNotNull(TEXT("the order marks"), Marks)) return false;
    World->BeginPlay();
    AI->OrderMove(FVector(3000, -1600, 150), true);

    // Real world frames of the engine's tick framework, shorter and longer than the 55 ms grid tick.
    int32 Frames = 0, Behind = 0, Moved = 0;
    FString Trace;
    FVector Was = Hero->GetActorLocation();
    for (const float Step : {0.016f, 0.033f, 0.07f, 0.016f, 0.05f, 0.016f, 0.033f, 0.1f, 0.016f, 0.033f})
    {
        ++GFrameCounter;  // an engine frame each: a tick function runs once per frame counter
        World->Tick(LEVELTICK_All, Step);
        ++Frames;
        Behind += Marks->GridPassesAtTick != Grid->DrawPasses ? 1 : 0;
        Trace += FString::Printf(TEXT(" %d/%d"), Marks->GridPassesAtTick, Grid->DrawPasses);
        Moved += FVector::Dist2D(Was, Hero->GetActorLocation()) > 1.0 ? 1 : 0;
        Was = Hero->GetActorLocation();
    }
    AddInfo(FString::Printf(TEXT("%d frames, the hero moved in %d, the grid drew %d times, the marks read a frame behind in %d (marks/grid:%s)"),
        Frames, Moved, Grid->DrawPasses, Behind, *Trace));
    TestTrue(TEXT("the grid drew the hero every frame"), Grid->DrawPasses >= Frames);
    TestTrue(TEXT("the hero ran"), Moved >= Frames / 2);
    // Before: the marks ticked before the grid drew the frame, in every frame.
    TestEqual(TEXT("the marks read the units after this frame drew them"), Behind, 0);
    TestEqual(TEXT("the marks tick after the units are drawn"), int32(Marks->PrimaryActorTick.TickGroup), int32(TG_PostUpdateWork));
    return !HasAnyErrors();
}
#endif
