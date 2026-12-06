#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

// AUD-7388ed7: a blocked step looked up its blocker's row, every hop of the wait chain the waiting row, the cycle
// recovery the blocker again, and each relocated unit its row, by searching every registered row for the grid handle.
// The rows are now also kept by handle (UEIGridNav::RowOfHandle). The map must follow every way a handle comes and
// goes: registration, a unit going absent and coming back (a new handle; the grid never reuses one) and a destroyed
// unit's row leaving at the next logic tick. CastersQueueOnSharedTarget covers the blocked decisions through it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGridHandleRowsTest, "CursedLands.Campaign.Movement.RowsByHandle",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGridHandleRowsTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance for native campaign Grid"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated Grid world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("actual campaign mode"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Grid = UEIGridNav::Get(World);
    auto* Map = World->SpawnActor<AEIMapActor>();
    if (!TestTrue(TEXT("real campaign grid and map"), Mode && Grid && Grid->Applies() && Map)) return false;
    Mode->CurrentZone = TEXT("gz1g");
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
    if (!TestTrue(TEXT("actual flat terrain"), Terrain != nullptr)) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});
    Mode->Map = Map;
    if (!TestTrue(TEXT("Grid ready"), Grid->EnsureReady())) return false;

    const auto Spawn = [&](const FVector& At)
    {
        const FTransform Transform(FRotator::ZeroRotator, At);
        AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!U) return U;
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->FinishSpawning(Transform);
        U->HP = U->Stats.MaxHP = 100.0f;
        U->Body.empty = true;
        U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        Grid->AddUnit(U);
        return U;
    };
    // Every row with a handle is found by it, and nothing else is.
    const auto Consistent = [&](const TCHAR* When)
    {
        int32 WithHandle = 0;
        for (const TUniquePtr<UEIGridNav::FRow>& R : Grid->Rows)
        {
            if (R->Handle < 0) continue;
            ++WithHandle;
            TestTrue(FString(When) + TEXT(": a row is found by its handle"), Grid->RowOfHandle(R->Handle) == R.Get());
        }
        TestEqual(FString(When) + TEXT(": only the rows with a handle are kept"), Grid->ByHandle.Num(), WithHandle);
    };
    AEIUnit* A = Spawn(FVector(1000, 1000, 150));
    AEIUnit* B = Spawn(FVector(1600, 1000, 150));
    AEIUnit* C = Spawn(FVector(2200, 1000, 150));
    if (!TestTrue(TEXT("units"), A && B && C)) return false;
    UEIGridNav::FRow* RowA = Grid->RowOf(A);
    UEIGridNav::FRow* RowB = Grid->RowOf(B);
    UEIGridNav::FRow* RowC = Grid->RowOf(C);
    if (!TestTrue(TEXT("registered rows"), RowA && RowB && RowC && RowA->Handle >= 0 && RowB->Handle >= 0 && RowC->Handle >= 0)) return false;
    Consistent(TEXT("registered"));
    TestTrue(TEXT("no row for a handle never given"), Grid->RowOfHandle(-1) == nullptr && Grid->RowOfHandle(RowC->Handle + 100) == nullptr);

    // Absent (in a building, carried off by a script): the handle goes; back, a new one.
    const int32 OldB = RowB->Handle;
    Grid->SetAbsent(B, true);
    TestEqual(TEXT("an absent unit has no handle"), RowB->Handle, -1);
    TestTrue(TEXT("its old handle finds nothing"), Grid->RowOfHandle(OldB) == nullptr);
    Consistent(TEXT("absent"));
    Grid->SetAbsent(B, false);
    TestTrue(TEXT("back with a new handle"), RowB->Handle >= 0 && RowB->Handle != OldB);
    TestTrue(TEXT("found by it"), Grid->RowOfHandle(RowB->Handle) == RowB);
    TestTrue(TEXT("and not by the old one"), Grid->RowOfHandle(OldB) == nullptr);
    Consistent(TEXT("back"));

    // A destroyed unit's row leaves at the next logic tick; the rows after it shift, the map keeps pointing right.
    const int32 OldA = RowA->Handle;
    A->Destroy();
    Grid->LogicTick(World->GetTimeSeconds());
    TestTrue(TEXT("the destroyed unit's handle finds nothing"), Grid->RowOfHandle(OldA) == nullptr);
    TestTrue(TEXT("the others are still found"), Grid->RowOfHandle(RowB->Handle) == RowB && Grid->RowOfHandle(RowC->Handle) == RowC);
    Consistent(TEXT("after a removal"));
    return !HasAnyErrors();
}
#endif
