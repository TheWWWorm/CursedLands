#if WITH_DEV_AUTOMATION_TESTS
#include "EIHostilitySubsystem.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ACC-2457ef6: in the original every awake unit refreshes its nearby list each 8-11 ticks, and that refresh makes
// it trade hostility claims with the allies in its call radius whether or not a relation changed
// (AIViewer::Refresh, UnitServer::PropagateHostility). A unit that came to hate a side without being marked (a
// restored mask) passes it on within a few refreshes.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHostilityReshareTest, "CursedLands.Campaign.AI.HostilityReshare",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIHostilityReshareTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated hostility world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Net = World->GetSubsystem<UEIHostilitySubsystem>();
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Knows = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
    AEIUnit* Ally = World->SpawnActor<AEIUnit>(FVector(300, 0, 100), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("hostility subsystem and two allies"), Net && Knows && Ally)) return false;
    for (AEIUnit* U : {Knows, Ally})
    {
        U->HP = U->Stats.MaxHP = 100.0f;
        U->Side = 3;
        Net->Register(U, 10.0f);
    }
    Net->RestoreMask(Knows, {5});
    if (!TestTrue(TEXT("one ally hates side 5, the other not yet"), Net->Hates(Knows, 5) && !Net->Hates(Ally, 5))) return false;

    for (int32 Tick = 0; Tick < 60 && !Net->Hates(Ally, 5); ++Tick)
    {
        Net->TickAuthority(ei::play::LogicTick);
    }
    TestTrue(TEXT("the periodic refresh marked units for the claim trade"), Net->Reshares > 0);
    TestTrue(TEXT("the ally took over the hostility without any attack or new relation"), Net->Hates(Ally, 5));
    return true;
}
#endif
