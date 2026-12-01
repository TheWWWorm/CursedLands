#if WITH_DEV_AUTOMATION_TESTS
#include "EIUnitAI.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ACC-71015af: the original keeps a unit's next attack time apart from the swing and rescales it when the unit's
// rate changes (UnitServer::RefreshVitals: remaining x old / new, rounded), so a haste or slow cast while a strike
// is pending applies to that strike, not one swing late.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStrikeRescaleTest, "CursedLands.Campaign.Combat.StrikeRescale",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIStrikeRescaleTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("rescale rounds the remaining ticks"), ei::play::rescaledStrikeTicks(40.0f, 15.0f, 30.0f), 20.0f);
    TestEqual(TEXT("rescale rounds half to even"), ei::play::rescaledStrikeTicks(5.0f, 15.0f, 30.0f), 2.0f);
    TestEqual(TEXT("a slow lengthens the wait"), ei::play::rescaledStrikeTicks(10.0f, 20.0f, 10.0f), 20.0f);

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated strike world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Attacker = World->SpawnActor<AEIUnit>(FVector(0, 0, 200), FRotator::ZeroRotator, Spawn);
    AEIUnit* Defender = World->SpawnActor<AEIUnit>(FVector(60, 0, 200), FRotator::ZeroRotator, Spawn);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("combat actors"), Attacker && Defender && AI)) return false;
    AI->Possess(Attacker);
    for (AEIUnit* U : {Attacker, Defender})
    {
        U->HP = U->Stats.MaxHP = 1000.0f;
        U->Body.empty = true;
    }
    Attacker->Side = 0;
    Defender->Side = 1;
    Attacker->Stats.Actions = 15.0f;
    Attacker->Stats.TuningActions = 50.0f;  // 50 x 15 / 15 = 50 ticks between strikes
    Attacker->Stats.bArmed = false;

    AI->OrderAttack(Defender);
    constexpr float Step = ei::play::LogicTick;
    for (int32 Tick = 0; Tick < 40 && AI->StrikeCooldown() <= 0.0f; ++Tick)
    {
        static_cast<AActor*>(AI)->Tick(Step);
    }
    const float Before = AI->StrikeCooldown();
    if (!TestTrue(TEXT("a strike started with its 50-tick wait"), Before > 40.0f * Step)) return false;
    for (int32 Tick = 0; Tick < 10; ++Tick) static_cast<AActor*>(AI)->Tick(Step);
    const float Left = AI->StrikeCooldown();
    Attacker->Stats.Actions = 30.0f;  // twice the rate: haste
    static_cast<AActor*>(AI)->Tick(Step);
    TestEqual(TEXT("the pending strike was rescheduled once"), AI->StrikeRescales, 1);
    const float Expected = ei::play::rescaledStrikeTicks(Left / Step, 15.0f, 30.0f) * Step - Step;
    TestTrue(FString::Printf(TEXT("the wait halves (%.3f s left, %.3f s expected)"), AI->StrikeCooldown(), Expected),
        FMath::Abs(AI->StrikeCooldown() - Expected) < 0.5f * Step);
    static_cast<AActor*>(AI)->Tick(Step);
    TestEqual(TEXT("an unchanged rate rescales nothing more"), AI->StrikeRescales, 1);
    return true;
}
#endif
