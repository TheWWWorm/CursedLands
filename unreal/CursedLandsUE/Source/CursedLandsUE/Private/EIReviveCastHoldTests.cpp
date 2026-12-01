#if WITH_DEV_AUTOMATION_TESTS
// AUD-6e3f4fe: a cast cut short by death kept its hold on the hit frame (CastHoldAt, CastHoldLeft), so the unit's tick
// stopped the death clip, and after a revival the get-up clip, at that time (rate 0). Death and rising now drop it.
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIReviveCastHoldTest, "CursedLands.Campaign.Combat.DeathDropsCastHold",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIReviveCastHoldTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("protagonist prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto* Unit = World->SpawnActor<AEIUnit>();
    if (!TestNotNull(TEXT("a hero"), Unit)) return false;
    Unit->Prototype = TEXT("Human Hero");
    Unit->ApplyStats(Stats);
    FEIUnitSpawn Look;
    Look.Prototype = Unit->Prototype;
    Look.Template = Stats.Figure;
    Look.Complexion = Stats.Complexion;
    if (!Cast<AEIUnitAI>(Unit->GetController()))
        if (AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>()) AI->Possess(Unit);
    if (!TestTrue(TEXT("its figure"), Unit->SetupGear(Look) && Unit->Figure)) return false;

    // A cast holding on its hit frame for a long while.
    int32 Frames = -1, HitFrame = -1;
    const float Len = Unit->PlayCast(Frames, HitFrame);
    if (!TestTrue(TEXT("a cast clip"), Len > 0.2f)) return false;
    Unit->HoldCast(40, 0.5f, Len, HitFrame);
    if (!TestTrue(TEXT("the cast holds"), Unit->CastHolding())) return false;

    // Killed mid-cast: the hold goes with the cast (before: kept, and it stopped the death clip at its time).
    Unit->Kill();
    if (!TestFalse(TEXT("dead"), Unit->IsAlive())) return false;
    TestFalse(TEXT("death drops the cast's hold"), Unit->CastHolding());
    Unit->Figure->Resume(Unit->Figure->CurrentClip(), 1.0f, FMath::Min(Len, Unit->Figure->ClipLength() * 0.5f));
    Unit->Tick(0.05f);
    TestTrue(TEXT("the death clip plays on"), Unit->Figure->ClipRate() > 0.0f);

    // A hold left on a body (as a load could) does not carry into the get-up clip.
    Unit->RestoreCastHold(0.0f, 2.0f);
    Unit->Rise(Unit->Stats.MaxHP);
    if (!TestTrue(TEXT("risen"), Unit->IsAlive())) return false;
    TestFalse(TEXT("rising drops a leftover hold"), Unit->CastHolding());
    Unit->Tick(0.05f);
    TestTrue(TEXT("the get-up clip plays (rate 1, not held at 0)"), Unit->Figure->ClipRate() > 0.0f);
    return !HasAnyErrors();
}
#endif
