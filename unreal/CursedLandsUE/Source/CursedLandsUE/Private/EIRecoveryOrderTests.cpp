#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-6ce58aa (unit.gd _tick, world.gd's post-unit item spells): passive recovery runs before the automatic
// item spells, so a 0.5-point pulse that fills a 99.75/100 wound leaves a Healing charm's charge unspent. The
// controller's tick runs the recovery pulse; the pawn's tick, which casts the constant item spells, waits for it.
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRecoveryOrderTest, "CursedLands.Campaign.Regen.RecoveryBeforeItemSpells",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRecoveryOrderTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AEIUnit* Unit = World->SpawnActor<AEIUnit>();
    if (!TestNotNull(TEXT("unit"), Unit)) return false;
    AEIUnitAI* AI = Cast<AEIUnitAI>(Unit->GetController());
    if (!AI)
    {
        AI = World->SpawnActor<AEIUnitAI>();
        if (AI) AI->Possess(Unit);
    }
    if (!TestTrue(TEXT("the unit is driven by its AI"), AI && Unit->GetController() == AI)) return false;
    bool bWaits = false;
    for (const FTickPrerequisite& Pre : Unit->PrimaryActorTick.GetPrerequisites())
        bWaits = bWaits || Pre.PrerequisiteObject.Get() == AI;
    TestTrue(TEXT("the pawn's tick (the item spells) waits for the controller's (the recovery)"), bWaits);
    // A driven unit's own Regenerate leaves the recovery pulse to the controller: it does not recover first and
    // then again, nor cast before the controller has recovered.
    Unit->bPlayerUnit = false;
    Unit->Stats.MaxHP = 100.0f;
    Unit->HP = 50.0f;
    Unit->Stats.HealthRegen = 10.0f;
    Unit->RestartRegenClock();
    Unit->Regenerate(ei::play::RegenSeconds * 2.0f);
    TestEqual(TEXT("the pawn's Regenerate runs no recovery pulse for a driven unit"), Unit->HP, 50.0f);
    TestEqual(TEXT("and leaves the pulse clock to the controller"), Unit->RegenClock, 0.0f);
    Unit->RegenPulse(ei::play::RegenSeconds);
    TestTrue(TEXT("the controller's pulse recovers"), Unit->HP > 50.0f);
    // AUD-de215e4: the pulse heals through Heal, the one healing path (Arena Venom); a dead unit regenerates nothing.
    Unit->HP = 0.0f;
    Unit->bDead = true;
    Unit->RegenPulse(ei::play::RegenSeconds);
    TestEqual(TEXT("a dead unit's pulse heals nothing (before: HP rose)"), Unit->HP, 0.0f);
    Unit->bDead = false;
    return !HasAnyErrors();
}
#endif
