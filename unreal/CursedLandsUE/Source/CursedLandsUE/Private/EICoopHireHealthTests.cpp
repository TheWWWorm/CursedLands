#if WITH_DEV_AUTOMATION_TESTS
// PAR-440befb: a companion hired in co-op with monster scaling on ended with its maximum health divided by the
// scaling factor. Hiring trains it (ApplyTraining), which set MaxHP from its experience pool without the scaling it
// still carried (CoopHealthMul); the party's reset to scale 1 then divided that by the factor. The maximum now keeps
// the scaling until SetCoopScale changes it, so the reset leaves the unscaled pool (Godot's MobScaling).
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopHireHealthTest, "CursedLands.Coop.Scaling.HiredCompanionKeepsHealth",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopHireHealthTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("a human prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    const auto Spawn = [&](const FVector& At) -> AEIUnit*
    {
        auto* Unit = World->SpawnActor<AEIUnit>(At, FRotator::ZeroRotator);
        if (!Unit) return nullptr;
        Unit->Prototype = TEXT("Human Hero");
        Unit->ApplyStats(Stats);
        FEIUnitSpawn Look;
        Look.Prototype = Unit->Prototype;
        Look.Template = Stats.Figure;
        Look.Complexion = Stats.Complexion;
        return Unit->SetupGear(Look) && Unit->Figure ? Unit : nullptr;
    };
    AEIUnit* Unit = Spawn(FVector(0.0, 0.0, 100.0));
    if (!TestNotNull(TEXT("a human unit"), Unit)) return false;
    Unit->TotalExperience = 5000.0f;
    Unit->Skills.SetNum(ei::play::SkillCount);
    ei::play::Training T;
    for (int32 I = 0; I < ei::play::SkillCount; ++I) T.skills[size_t(I)] = Unit->Skills[I];
    Unit->ApplyTraining(T, 0.0f);
    const float Pool = Unit->Stats.MaxHP;
    if (!TestTrue(TEXT("an unscaled maximum"), Pool > 1.0f && Unit->CoopHealthMul == 1.0f)) return false;

    // The zone's monster scaling (two players: health x2) is on the unit before it is hired.
    Unit->SetCoopScale(2.0f, 1.0f);
    TestEqual(TEXT("scaled"), Unit->Stats.MaxHP, 2.0f * Pool, 0.01f);
    // Hiring trains it.
    Unit->ApplyTraining(T, 0.0f);
    TestEqual(TEXT("training keeps the scaling on the maximum (before: the unscaled pool)"), Unit->Stats.MaxHP, 2.0f * Pool, 0.01f);
    // The party resets its members to scale 1.
    Unit->SetCoopScale(1.0f, 1.0f);
    TestEqual(TEXT("the hired companion has its whole pool (before: pool / 2)"), Unit->Stats.MaxHP, Pool, 0.01f);
    TestTrue(TEXT("and its health within it"), Unit->HP > 0.0f && Unit->HP <= Unit->Stats.MaxHP + 0.01f);
    return !HasAnyErrors();
}
#endif
