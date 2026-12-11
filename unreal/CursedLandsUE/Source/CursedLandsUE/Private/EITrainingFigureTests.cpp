#if WITH_DEV_AUTOMATION_TESTS
// AUD-7ec1c81: each accepted training step (a skill raised or unlearnt, a perk, a refund) refreshed the hero's
// equipment and rebuilt its figure, so a held skill increase on the camp screen rebuilt the same figure on every
// step. Training changes no figure input; a script's GiveStrength changes the build and still rebuilds, as a gear
// change does.
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITrainingFigureTest, "CursedLands.Campaign.Training.StepsKeepTheFigure",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITrainingFigureTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FEIUnitStats Stats = Game->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("the hero's figure"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Hero = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("a hero"), Hero && Hero->Figure)) return false;
    Hero->bPlayerUnit = true;
    Hero->Prototype = TEXT("Human Hero");
    Hero->ApplyStats(Stats);
    FEIUnitSpawn Body;
    Body.Prototype = Hero->Prototype;
    Body.Template = Stats.Figure;
    Body.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("the hero's figure is built"), Hero->SetupGear(Body))) return false;
    Hero->RebuildFigure(true);  // as a hero is shown, in its own gear
    Hero->Skills.Init(0, 6);
    Hero->Experience = 1.0e6f;
    Hero->TotalExperience = Hero->Stats.TotalExperience = 1.0e6f;
    if (!TestTrue(TEXT("the hero trains"), Hero->HasTraining())) return false;

    // A held increase: ten steps of a skill, then two unlearnt.
    const int32 Rebuilds = Hero->FigureRebuilds;
    const int32 Trainings = Hero->Trainings;
    for (int32 I = 0; I < 10; ++I) TestTrue(TEXT("a melee step"), Hero->Train(false, TEXT("melee")));
    TestEqual(TEXT("ten steps taken"), Hero->Trainings, Trainings + 10);
    TestEqual(TEXT("melee raised"), Hero->Skills[0], 10);
    for (int32 I = 0; I < 2; ++I) TestTrue(TEXT("a step unlearnt"), Hero->Untrain(false, TEXT("melee")));
    TestEqual(TEXT("melee lowered"), Hero->Skills[0], 8);
    TestEqual(TEXT("the figure is kept through training (before: one rebuild a step)"), Hero->FigureRebuilds, Rebuilds);
    // The stats still follow the training.
    const float MaxBefore = Hero->Stats.MaxHP;
    TestTrue(TEXT("the pools stay set"), MaxBefore > 0.0f && Hero->Stats.MaxMana > 0.0f);

    // A script's GiveStrength changes the build: that figure is rebuilt.
    TestTrue(TEXT("GiveStrength"), Hero->ScriptGrant(TEXT("GiveStrength"), FString(), 3));
    TestEqual(TEXT("the new build is drawn"), Hero->FigureRebuilds, Rebuilds + 1);
    TestTrue(TEXT("its build shown"), Hero->FigureComplexion().Equals(Hero->ShownComplexion, 1e-6));
    // A gear change still rebuilds outside training.
    Hero->RefreshEquipment();
    TestEqual(TEXT("an equipment refresh rebuilds"), Hero->FigureRebuilds, Rebuilds + 2);

    // PAR-d4ab858: a script's GiveSkill / GiveDexterity raises the maximum stamina only (RaiseSkill 0x528ab0 writes the
    // new maximum, the current stays). Before: the current was scaled with the maximum.
    Hero->Mana = Hero->Stats.MaxMana * 0.5f;
    const float Stamina = Hero->Mana, MaxStamina = Hero->Stats.MaxMana;
    TestTrue(TEXT("GiveDexterity"), Hero->ScriptGrant(TEXT("GiveDexterity"), FString(), 5));
    TestTrue(TEXT("the maximum stamina grows"), Hero->Stats.MaxMana > MaxStamina);
    TestEqual(TEXT("the current stamina stays (before: half the new maximum)"), Hero->Mana, Stamina);
    TestTrue(TEXT("GiveSkill"), Hero->ScriptGrant(TEXT("GiveSkill"), TEXT("melee"), 5));
    TestEqual(TEXT("GiveSkill keeps it too"), Hero->Mana, Stamina);
    return !HasAnyErrors();
}
#endif
