#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-7df2360 (unit.gd _set_hp): a save that holds the unit's total health but no body parts (an older or
// imported save, or incomplete part arrays) set HP alone and left every part full, so the next update read the body's
// total and the unit was healed to full. The missing health now becomes body damage.
#include "EIGameData.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAggregateHealthTest, "CursedLands.Campaign.Save.AggregateHealth",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAggregateHealthTest::RunTest(const FString& Parameters)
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

    auto* Unit = World->SpawnActor<AEIUnit>();
    if (!TestNotNull(TEXT("unit"), Unit)) return false;
    Unit->Prototype = TEXT("Human Hero");
    Unit->ApplyStats(Stats);
    FEIUnitSpawn Look;
    Look.Prototype = Unit->Prototype;
    Look.Template = Stats.Figure;
    Look.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("model setup"), Unit->SetupGear(Look))) return false;
    if (!TestFalse(TEXT("the unit has a body of parts"), Unit->Body.empty)) return false;

    const auto Probe = [&](const FString& Label, const TFunction<void(FEISavedUnit&)>& Strip)
    {
        FEISavedUnit S;
        Unit->SaveState(S);
        S.HP = 0.42f * Unit->Stats.MaxHP;
        Strip(S);
        Unit->RestoreState(S);
        const float Expected = FMath::Min(S.HP, Unit->Stats.MaxHP);
        TestTrue(Label + TEXT(": the unit keeps its saved health"), FMath::IsNearlyEqual(Unit->HP, Expected, 0.01f * Unit->Stats.MaxHP));
        TestTrue(Label + TEXT(": its body holds the same health, so the next update does not heal it to full"),
            FMath::IsNearlyEqual(ei::play::bodyHp(Unit->Body), Unit->HP, 0.001f));
        TestTrue(Label + TEXT(": wounded, not full"), Unit->HP < 0.9f * Unit->Stats.MaxHP);
    };
    Probe(TEXT("a save with the total only"), [](FEISavedUnit& S) { S.PartStates.Reset(); S.PartFractions.Reset(); });
    Probe(TEXT("a save with part states but no fractions"), [](FEISavedUnit& S)
    {
        S.PartStates.SetNum(6);
        S.PartFractions.Reset();
    });
    return !HasAnyErrors();
}
#endif
