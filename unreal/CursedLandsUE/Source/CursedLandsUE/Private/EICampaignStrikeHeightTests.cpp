#if WITH_DEV_AUTOMATION_TESTS
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignRaisedStrikeTest, "CursedLands.Campaign.Combat.RaisedStrike",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignRaisedStrikeTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Attacker = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Params);
    AEIUnit* Defender = World->SpawnActor<AEIUnit>(FVector(40, 0, 100), FRotator::ZeroRotator, Params);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("native attack actors"), Attacker && Defender && AI)) return false;
    AI->Possess(Attacker);
    Attacker->ScriptId = 1000000001;
    Defender->ScriptId = 1000000002;
    Attacker->Stats.ToHit = Defender->Stats.Parry = 40.0f;
    Attacker->Stats.Actions = Defender->Stats.Actions = 15.0f;
    Attacker->Stats.HitRandom = 0.0f;
    Attacker->Stats.DamageTypes.Init(0.0f, 7);
    Defender->Stats.HeldWeaponType = Defender->Stats.WeaponTypeId = 1;

    // Both actors have the same use radius. Choose XY for a 0.04 distance penalty.
    const float SeparationCm = Defender->UseRadius() * 40.0f;
    Defender->SetActorLocation(FVector(SeparationCm, 0, 100));
    TestTrue(TEXT("level footing lands at equal attack and defence"), AI->RollBlow(Defender, -1, false));
    Defender->SetActorLocation(FVector(SeparationCm, 0, 160));
    TestFalse(TEXT("one raised foot plane exceeds the margin"), AI->RollBlow(Defender, -1, false));
    Attacker->SetActorLocation(FVector(0, 0, 160));
    TestTrue(TEXT("both units on the same raised plane land"), AI->RollBlow(Defender, -1, false));
    return true;
}
#endif
