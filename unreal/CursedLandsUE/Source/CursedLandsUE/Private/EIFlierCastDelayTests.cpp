#if WITH_DEV_AUTOMATION_TESTS
// AUD-fcbf18c: a cast with extra actions stood every caster's clip on its hit frame for the hold. The original's
// animation queue (as unit.gd _cast_anim records it) does that only for walkers: a flier (race locomotion 2) goes on
// with the clip it was playing for the hold and then plays the cast clip through. The port now delays a flier's clip
// instead of freezing it mid-clip; a walker and a cast without a hold are unchanged, and a save keeps the wait.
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFlierCastDelayTest, "CursedLands.Campaign.Combat.FlierCastDelay",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFlierCastDelayTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Walker = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("protagonist prototype"), Walker.bFound && !Walker.Figure.IsEmpty())) return false;
    TestEqual(TEXT("the hero walks"), Walker.Locomotion, 1);
    auto Flier = Walker;
    Flier.Locomotion = 2;  // the same figure and clips, as a flier
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    const auto Spawn = [&](const FEIUnitStats& Stats) -> AEIUnit*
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
            if (AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>()) AI->Possess(Unit);
        return Unit->SetupGear(Look) && Unit->Figure ? Unit : nullptr;
    };
    AEIUnit* Bird = Spawn(Flier);
    AEIUnit* Loaded = Spawn(Flier);
    AEIUnit* Man = Spawn(Walker);
    AEIUnit* Quick = Spawn(Flier);
    if (!TestTrue(TEXT("four figures"), Bird && Loaded && Man && Quick)) return false;
    TestEqual(TEXT("the stats carry the race's locomotion"), Bird->Stats.Locomotion, 2);

    constexpr int32 Hold = 10;
    constexpr float Tick = 0.055f;
    // The flier: the clip it had goes on, the cast clip waits the hold.
    const FString Before = Bird->Figure->CurrentClip();
    int32 Frames = -1, HitFrame = -1;
    const float Len = Bird->PlayCast(Frames, HitFrame);
    if (!TestTrue(TEXT("a cast clip"), Len > 0.2f)) return false;
    const FString CastClip = Bird->Figure->CurrentClip();
    Bird->HoldCast(Hold, 0.5f, Len, HitFrame);
    TestFalse(TEXT("a flier does not stand on its hit frame (before: held mid-clip)"), Bird->CastHolding());
    TestTrue(TEXT("its cast clip waits the hold"), Bird->CastDelaying() && FMath::IsNearlyEqual(Bird->CastDelaySeconds(), Hold * Tick, 1e-4f));
    if (!Before.IsEmpty() && Before != CastClip)
        TestEqual(TEXT("the clip it had goes on"), Bird->Figure->CurrentClip(), Before);
    Bird->Tick(0.1f);
    TestTrue(TEXT("still waiting"), (Bird->CastDelaying() && Bird->Figure->CurrentClip() != CastClip) || Before == CastClip);

    // A save during the wait keeps it.
    FEISavedUnit S;
    Bird->SaveState(S);
    TestEqual(TEXT("the save keeps the late clip"), S.PhaseCastPreClip, CastClip);
    TestTrue(TEXT("and its wait"), FMath::IsNearlyEqual(S.PhaseCastPreLeft, Bird->CastDelaySeconds(), 1e-4f));
    Loaded->RestoreActionPhase(S.PhaseLock, S.PhaseClip, S.PhaseKind, S.PhaseCrossFrom, S.PhaseClipTime, S.PhaseClipRate);
    Loaded->RestoreCastHold(S.PhaseCastHoldAt, S.PhaseCastHoldLeft);
    Loaded->RestoreCastDelay(S.PhaseCastPreClip, S.PhaseCastPreLeft);
    TestTrue(TEXT("the load waits the rest"), Loaded->CastDelaying() && FMath::IsNearlyEqual(Loaded->CastDelaySeconds(), S.PhaseCastPreLeft, 1e-4f));

    // Past the wait the cast clip starts from its first frame and plays on (rate 1, never 0).
    for (int32 I = 0; I < 12 && Bird->CastDelaying(); ++I) Bird->Tick(0.05f);
    TestFalse(TEXT("the wait ends"), Bird->CastDelaying());
    TestEqual(TEXT("the cast clip plays"), Bird->Figure->CurrentClip(), CastClip);
    TestTrue(TEXT("from its start"), Bird->Figure->ClipTime() < 0.1f);
    TestEqual(TEXT("one late start"), Bird->CastDelaysDone, 1);
    for (int32 I = 0; I < 20; ++I)
    {
        Bird->Tick(0.05f);
        if (Bird->Figure->ClipRate() <= 0.0f) { AddError(TEXT("the flier's cast clip froze")); break; }
    }
    for (int32 I = 0; I < 12 && Loaded->CastDelaying(); ++I) Loaded->Tick(0.05f);
    TestEqual(TEXT("the loaded flier's cast clip plays after its wait"), Loaded->Figure->CurrentClip(), CastClip);

    // Control: a walker still stands on its hit frame.
    Frames = HitFrame = -1;
    const float ManLen = Man->PlayCast(Frames, HitFrame);
    const FString ManClip = Man->Figure->CurrentClip();  // a cast clip is picked among its variants
    Man->HoldCast(Hold, 0.5f, ManLen, HitFrame);
    TestTrue(TEXT("a walker holds on its hit frame"), Man->CastHolding() && !Man->CastDelaying());
    TestEqual(TEXT("its cast clip starts at once"), Man->Figure->CurrentClip(), ManClip);

    // Control: a flier's cast without a hold plays at once.
    Frames = HitFrame = -1;
    const float QuickLen = Quick->PlayCast(Frames, HitFrame);
    const FString QuickClip = Quick->Figure->CurrentClip();
    Quick->HoldCast(0, 0.5f, QuickLen, HitFrame);
    TestTrue(TEXT("no hold: no wait and no freeze"), !Quick->CastDelaying() && !Quick->CastHolding());
    TestEqual(TEXT("no hold: the cast clip at once"), Quick->Figure->CurrentClip(), QuickClip);
    return !HasAnyErrors();
}
#endif
