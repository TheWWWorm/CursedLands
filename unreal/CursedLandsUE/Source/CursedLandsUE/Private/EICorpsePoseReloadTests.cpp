#if WITH_DEV_AUTOMATION_TESTS
// AUD-c6a91b7: a saved body kept no death clip: the load's EnterDeath rolled the random death clip again (nine on the
// human male figure) and held that clip's end, so the body could lie in another pose, away from its blood pool. The
// record now keeps the clip (PhaseClip of a dead unit, as Godot's blood_pool_state "clip") and the load holds its end.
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICorpsePoseReloadTest, "CursedLands.Campaign.Combat.CorpseKeepsDeathPose",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICorpsePoseReloadTest::RunTest(const FString& Parameters)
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
    AEIUnit* Body = Spawn();
    if (!TestNotNull(TEXT("a hero with a figure"), Body)) return false;
    TSet<FString> Clips;
    for (int32 I = 0; I < 60; ++I) Clips.Add(Body->PickActionClip(TEXT("death"), ei::anim::BlowSide::Front).ToLower());
    if (Clips.Num() < 2)
    {
        AddInfo(TEXT("this figure has one death clip: nothing to tell apart"));
        return true;
    }
    Body->Kill(ei::anim::BlowSide::Front);
    if (!TestFalse(TEXT("dead"), Body->IsAlive())) return false;
    const FString Clip = Body->Figure->CurrentClip();
    FEISavedUnit S;
    Body->SaveState(S);
    TestTrue(TEXT("the record is a body's"), S.bDead);
    TestEqual(TEXT("and keeps its death clip"), S.PhaseClip, Clip);
    TestTrue(TEXT("with no action to resume"), S.PhaseLock <= 0.0f);
    // Loads roll the random pick again each time (before: a different clip on most of them).
    for (int32 I = 0; I < 12; ++I)
    {
        AEIUnit* Loaded = Spawn();
        if (!TestNotNull(TEXT("a loaded hero"), Loaded)) return false;
        Loaded->RestoreState(S);
        TestFalse(TEXT("loaded dead"), Loaded->IsAlive());
        TestTrue(FString::Printf(TEXT("load %d lies in the saved death pose"), I), Loaded->Figure->CurrentClip().Equals(Clip, ESearchCase::IgnoreCase));
        TestTrue(FString::Printf(TEXT("load %d holds its end"), I), Loaded->Figure->ClipTime() >= Loaded->Figure->ClipLength() - 0.06f);
        Loaded->Destroy();
    }
    return !HasAnyErrors();
}
#endif
