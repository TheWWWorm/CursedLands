#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-b8886c6: a cast holds its clip on the hit frame (rate 0) for its extra actions. A save during the hold
// recorded that rate 0, which no resume accepts, so the load restarted the clip from its first frame, and the hold
// itself was not saved. The phase now keeps the hold and the rate the clip plays on at.
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICastHoldReloadTest, "CursedLands.Campaign.Save.CastHoldReload",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICastHoldReloadTest::RunTest(const FString& Parameters)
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
    const auto Spawn = [&]() -> AEIUnit*
    {
        auto* Unit = World->SpawnActor<AEIUnit>();
        if (!Unit) return nullptr;
        Unit->Prototype = TEXT("Human Hero");
        Unit->ApplyStats(Stats);
        FEIUnitSpawn Look;
        Look.Prototype = Unit->Prototype;
        Look.Template = Stats.Figure;
        Look.Complexion = Stats.Complexion;
        if (!Cast<AEIUnitAI>(Unit->GetController()))
            if (AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>()) AI->Possess(Unit);  // the phase is the AI's record
        return Unit->SetupGear(Look) && Unit->Figure ? Unit : nullptr;
    };
    AEIUnit* Caster = Spawn();
    AEIUnit* Loaded = Spawn();
    if (!TestTrue(TEXT("two heroes with figures"), Caster && Loaded)) return false;

    int32 Frames = -1, HitFrame = -1;
    const float Len = Caster->PlayCast(Frames, HitFrame);
    if (!TestTrue(TEXT("a cast clip"), Len > 0.2f)) return false;
    Caster->HoldCast(20, 0.5f, Len, HitFrame);  // a long hold on the hit frame
    if (!TestTrue(TEXT("the cast holds"), Caster->CastHolding())) return false;
    // Into the hold: the clip past its hit frame (the figure keeps its own clock), then the unit's tick holds it.
    Caster->Figure->Resume(Caster->Figure->CurrentClip(), 1.0f, FMath::Max(Len - 0.02f, 0.0f));
    Caster->Tick(0.02f);
    if (!TestTrue(TEXT("the clip stands on its hit frame"), Caster->Figure->ClipRate() <= 0.0f && Caster->CastHolding())) return false;
    const float HeldAt = Caster->Figure->ClipTime();
    const float HoldLeft = Caster->CastHoldSeconds();

    FEISavedUnit S;
    Caster->SaveState(S);
    TestTrue(TEXT("the save keeps the hold"), S.PhaseCastHoldAt >= 0.0f && FMath::IsNearlyEqual(S.PhaseCastHoldLeft, HoldLeft, 1e-4f));
    TestTrue(TEXT("and a rate the clip can resume at (before: 0)"), S.PhaseClipRate > 0.0f);

    // ResumeSavedAction's two calls for the zone it was saved in.
    Loaded->RestoreActionPhase(S.PhaseLock, S.PhaseClip, S.PhaseKind, S.PhaseCrossFrom, S.PhaseClipTime, S.PhaseClipRate);
    Loaded->RestoreCastHold(S.PhaseCastHoldAt, S.PhaseCastHoldLeft);
    TestTrue(TEXT("the loaded clip is where it was held (before: its first frame)"), FMath::IsNearlyEqual(Loaded->Figure->ClipTime(), HeldAt, 0.02f));
    TestTrue(TEXT("and the hold is back"), Loaded->CastHolding() && FMath::IsNearlyEqual(Loaded->CastHoldSeconds(), HoldLeft, 1e-4f));
    Loaded->Tick(0.02f);
    TestTrue(TEXT("the next tick holds it on the hit frame"), Loaded->Figure->ClipRate() <= 0.0f);
    return !HasAnyErrors();
}
#endif
