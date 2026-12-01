#if WITH_DEV_AUTOMATION_TESTS
#include "EIUnitAI.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ACC-edd7267: the original's unaimed roll (555bd0) adds the attacker's AttackParams.speed over the defender's x 20.
// That speed is the held weapon item's weight for a named unit holding one, else the prototype's weapon_weight;
// the attack rate (Actions) plays no part.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHitSpeedTermTest, "CursedLands.Campaign.Combat.HitSpeedTerm",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIHitSpeedTermTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated hit roll world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Attacker = World->SpawnActor<AEIUnit>(FVector(0, 0, 200), FRotator::ZeroRotator, Spawn);
    AEIUnit* Defender = World->SpawnActor<AEIUnit>(FVector(50, 0, 200), FRotator::ZeroRotator, Spawn);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("combat actors"), Attacker && Defender && AI)) return false;
    AI->Possess(Attacker);

    Attacker->Stats.ToHit = 10.0f;
    Attacker->Stats.HitRandom = 0.0f;
    Attacker->Stats.DamageTypes = {0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    Defender->Stats.Parry = 5.0f;
    // Rates that would give 30 / (10 x 20) = 0.15 if the roll used them.
    Attacker->Stats.Actions = 30.0f;
    Defender->Stats.Actions = 10.0f;
    Attacker->Stats.ProtoWeaponWeight = 2.0f;
    Defender->Stats.ProtoWeaponWeight = 8.0f;
    Attacker->Stats.HeldWeaponWeight = 6.0f;

    constexpr int32 Unaimed = -1;
    AI->RollBlow(Defender, Unaimed, false);
    TestTrue(TEXT("an unnamed unit uses its prototype's weapon_weight"),
        FMath::IsNearlyEqual(AI->LastHitAdjust.Y, 2.0 / 160.0, 1e-5));

    Attacker->Stats.bArmed = true;
    AI->RollBlow(Defender, Unaimed, false);
    TestTrue(TEXT("an unnamed unit holding a weapon still uses the prototype's weight"),
        FMath::IsNearlyEqual(AI->LastHitAdjust.Y, 2.0 / 160.0, 1e-5));

    Attacker->bPlayerUnit = true;
    AI->RollBlow(Defender, Unaimed, false);
    TestTrue(TEXT("a named unit holding a weapon uses the item's weight"),
        FMath::IsNearlyEqual(AI->LastHitAdjust.Y, 6.0 / 160.0, 1e-5));

    Attacker->Stats.bArmed = false;
    AI->RollBlow(Defender, Unaimed, false);
    TestTrue(TEXT("a named unit without a weapon uses its prototype's weight"),
        FMath::IsNearlyEqual(AI->LastHitAdjust.Y, 2.0 / 160.0, 1e-5));
    return true;
}
#endif
