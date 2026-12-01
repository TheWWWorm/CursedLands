#if WITH_DEV_AUTOMATION_TESTS
#include "EIUnitAI.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIElementalStrikeAccuracyTest, "CursedLands.Campaign.Combat.ElementalStrikeAccuracy",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIElementalStrikeAccuracyTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated accuracy world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Attacker = World->SpawnActor<AEIUnit>(FVector(0, 0, 200), FRotator::ZeroRotator, Spawn);
    AEIUnit* Defender = World->SpawnActor<AEIUnit>(FVector(50, 0, 200), FRotator::ZeroRotator, Spawn);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("combat actors"), Attacker && Defender && AI)) return false;
    AI->Possess(Attacker);
    if (!TestTrue(TEXT("controller owns the attacker"), AI->GetPawn() == Attacker)) return false;

    constexpr int32 Unaimed = -1;
    constexpr int32 Head = 0;
    Attacker->Stats.ToHit = 10.0f;
    Attacker->Stats.HitRandom = 0.0f;
    Defender->Stats.Parry = 100.0f;
    Defender->Stats.WeaponTypeId = 8;
    Attacker->Stats.DamageTypes = {0.0f, 0.0f, 1.0f};
    TestFalse(TEXT("physical strike misses high parry"), AI->RollBlow(Defender, Unaimed, false));
    TestTrue(TEXT("physical backstab still lands"), AI->RollBlow(Defender, Head, true));

    Attacker->Stats.DamageTypes = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f};
    TestTrue(TEXT("fire lands despite parry and the head penalty"), AI->RollBlow(Defender, Head, false));
    Attacker->Stats.DamageTypes = {0.0f, 0.0f, 0.5f, 0.0f, 0.5f, 0.0f, 0.0f};
    TestTrue(TEXT("mixed physical and acid strike lands"), AI->RollBlow(Defender, Head, false));
    Attacker->Stats.DamageTypes = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    TestTrue(TEXT("lightning lands despite parry"), AI->RollBlow(Defender, Unaimed, false));
    Attacker->Stats.DamageTypes[5] = -0.25f;
    TestTrue(TEXT("the original elemental test checks nonzero"), AI->RollBlow(Defender, Unaimed, false));

    ei::direct::Shot PhysicalShot;
    PhysicalShot.types[2] = 1.0f;
    PhysicalShot.aim = Head;
    const int32 InitialHits = AI->Hits;
    AI->DirectMissileContact(Defender, PhysicalShot, {});
    TestEqual(TEXT("physical shot misses after the attacker changes to elemental damage"), AI->Hits, InitialHits);

    Attacker->Stats.DamageTypes = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    TestFalse(TEXT("general damage alone still rolls accuracy"), AI->RollBlow(Defender, Unaimed, false));
    ei::direct::Shot ElementalShot;
    ElementalShot.types[3] = 1.0f;
    ElementalShot.aim = Head;
    AI->DirectMissileContact(Defender, ElementalShot, {});
    TestEqual(TEXT("elemental shot lands using its launch types after the attacker changes damage"), AI->Hits, InitialHits + 1);
    return true;
}
#endif
