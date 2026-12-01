#if WITH_DEV_AUTOMATION_TESTS
// AUD-69e80ab: the Wisp star registry kept a dead Wisp's entry while its stopped emitter drained, so the same actor
// alive again was refused new stars ("already registered") and stayed without them. A registered Wisp whose stars no
// longer emit now gets new ones, one emitting source at a time.
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EIParticles.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWispStarsReviveTest, "CursedLands.Campaign.Fx.WispStarsAfterRevive",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWispStarsReviveTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("a prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    AEIParticles* Fx = AEIParticles::Find(World);
    if (!Fx) Fx = World->SpawnActor<AEIParticles>();
    auto* Unit = World->SpawnActor<AEIUnit>(FVector(1000.0, -1000.0, 100.0), FRotator::ZeroRotator);
    if (!TestTrue(TEXT("particles and a unit"), Fx && Unit)) return false;
    Unit->Prototype = TEXT("Human Hero");
    Unit->ApplyStats(Stats);
    FEIUnitSpawn Look;
    Look.Prototype = Unit->Prototype;
    Look.Template = Stats.Figure;
    Look.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("its figure"), Unit->SetupGear(Look) && Unit->Figure)) return false;

    // AddWisp gives the stars to any unit (the smoke tests' entry); a second call keeps the one.
    if (!TestTrue(TEXT("the stars"), Fx->AddWisp(Unit))) return false;
    TestFalse(TEXT("one set while they emit"), Fx->AddWisp(Unit));
    TestEqual(TEXT("one registered"), Fx->NumWisps(), 1);

    // Killed: the effect tick stops the stars, which drain while the actor stays registered.
    Unit->Kill();
    const int32 Stops = Fx->CarrierDeathStops;
    static_cast<AActor*>(Fx)->Tick(0.055f);
    if (!TestEqual(TEXT("death stops the stars"), Fx->CarrierDeathStops, Stops + 1)) return false;

    // Alive again before the old stars drained: new stars (before: refused as already registered).
    Unit->Rise(Unit->Stats.MaxHP);
    if (!TestTrue(TEXT("risen"), Unit->IsAlive())) return false;
    TestTrue(TEXT("the risen Wisp gets its stars back"), Fx->AddWisp(Unit));
    TestEqual(TEXT("still one registered"), Fx->NumWisps(), 1);
    TestFalse(TEXT("and only one emitting set"), Fx->AddWisp(Unit));
    return !HasAnyErrors();
}
#endif
