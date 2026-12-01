#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-b4bcf38: the recovery pulse comes every 15 logic ticks (RegenClock). The original streams its
// counter with the unit's stats block (0x528800 / 0x5287a0, the counter at +4), but the save kept only health and
// stamina, so a load just before a pulse put the next one a whole interval later than uninterrupted play.
#include "EIGameData.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRegenClockSaveTest, "CursedLands.Campaign.Save.RegenClockSurvivesLoad",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRegenClockSaveTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance())
            {
                GI = W->GetGameInstance();
                break;
            }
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
        return Unit->SetupGear(Look) ? Unit : nullptr;
    };
    AEIUnit* Saved = Spawn();
    AEIUnit* Loaded = Spawn();
    if (!TestTrue(TEXT("two heroes"), Saved && Loaded)) return false;

    // Fourteen ticks into the interval: the next pulse is one tick away.
    const float Ran = ei::play::LogicTick * 14.0f;
    Saved->RestartRegenClock();
    Saved->RegenClock = Ran;
    FEISavedUnit S;
    Saved->SaveState(S);
    TestTrue(TEXT("the save keeps the time towards the pulse"), FMath::IsNearlyEqual(S.RegenClock, Ran, 1e-5f));
    Loaded->RestartRegenClock();
    Loaded->RestoreState(S);
    TestTrue(TEXT("the load goes on from it, so the pulse is still one tick away"), FMath::IsNearlyEqual(Loaded->RegenClock, Ran, 1e-5f));

    // An older save has no clock: the loaded unit's own (fresh) clock stays.
    FEISavedUnit Older = S;
    Older.RegenClock = -1.0f;
    Loaded->RestartRegenClock();
    Loaded->RestoreState(Older);
    TestEqual(TEXT("an older save starts the clock afresh"), Loaded->RegenClock, 0.0f);

    // A UI shot's held (negative) clock saves as no time run.
    Saved->HoldRegenClock(60.0f);
    FEISavedUnit Held;
    Saved->SaveState(Held);
    TestEqual(TEXT("a held clock saves as 0"), Held.RegenClock, 0.0f);
    return !HasAnyErrors();
}
#endif
