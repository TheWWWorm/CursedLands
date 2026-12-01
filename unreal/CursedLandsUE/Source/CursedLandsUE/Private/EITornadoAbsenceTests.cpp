// Port audit AUD-bae217a and AUD-4893563: a revisit's catch-up keeps tornadoes and the spell countdown running,
// but the travelling party is deployed only after it (Godot's order), so a party unit still marked absent takes
// no tornado hit and its effects do not age. Production hit selection and BuffTick run on stub units.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIPlayGameMode.h"
#include "EISpells.h"
#include "EITornadoes.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICatchUpPartyTest, "CursedLands.Campaign.Absence.CatchUpParty",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
        EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICatchUpPartyTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    // Game coordinates (x, -y) in metres; the hit is at the origin with its 5 m radius.
    const auto Spawn = [&](float X, float Y, bool bParty, bool bAbsent) -> AEIUnit*
    {
        const FTransform Transform(FVector(X * 100.0f, -Y * 100.0f, 200.0f));
        AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!U) return nullptr;
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->bPlayerUnit = bParty;
        U->Side = bParty ? 0 : 1;
        U->FinishSpawning(Transform);
        U->HP = U->Stats.MaxHP = 100.0f;
        U->SetActorEnableCollision(false);
        U->bAbsent = bAbsent;
        return U;
    };
    AEIUnit* Deployed = Spawn(1.0f, 0.0f, true, false);
    AEIUnit* Absent = Spawn(0.0f, 1.0f, true, true);
    AEIUnit* Npc = Spawn(-1.0f, 0.0f, false, false);
    AEIUnit* AtRadius = Spawn(0.0f, -5.0f, true, false);
    AEITornadoes* Tornadoes = World->SpawnActor<AEITornadoes>();
    UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
    if (!TestTrue(TEXT("units, tornadoes and spells"), Deployed && Absent && Npc && AtRadius && Tornadoes && Spells)) return false;

    Tornadoes->HitAt({0.0f, 0.0f});
    TestEqual(TEXT("only the deployed party unit within the radius is struck"), Tornadoes->Struck, 1);

    // The same short effect on the absent hero and a resident NPC: the catch-up ages only the resident's.
    ei::spells::Buff Short;
    Short.ticks = 5;
    for (AEIUnit* U : {Absent, Npc})
    {
        U->AddBuff("protection", Short);
        Spells->RestoreBuffs(U, false);
    }
    for (int32 Tick = 0; Tick < 10; ++Tick) Spells->BuffTick();
    TestTrue(TEXT("the resident's effect ran out"), Npc->Buffs.empty());
    const auto Kept = Absent->Buffs.find("protection");
    TestTrue(TEXT("the absent hero's effect is unaged"), Kept != Absent->Buffs.end() && Kept->second.ticks == 5);

    // Deployed after catch-up, the same unit is struck and its effect ages again.
    Absent->bAbsent = false;
    Tornadoes->HitAt({0.0f, 0.0f});
    TestEqual(TEXT("the returned unit is struck once deployed"), Tornadoes->Struck, 3);
    Spells->BuffTick();
    const auto Aged = Absent->Buffs.find("protection");
    TestTrue(TEXT("its effect ages once deployed"), Aged != Absent->Buffs.end() && Aged->second.ticks == 4);
    return true;
}

// Port audit AUD-c9ec732: the catch-up hid every player unit, so a resident the zone's script had taken under control
// (restored with bPlayerUnit and bScriptControlled) was suspended as if it had travelled with the party.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICatchUpControlledResidentTest, "CursedLands.Campaign.Absence.ControlledResidentStays",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
        EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICatchUpControlledResidentTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    const auto Spawn = [&](bool bPlayer, bool bControlled) -> AEIUnit*
    {
        const FTransform Transform(FVector(0.0f, 0.0f, 200.0f));
        AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!U) return nullptr;
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->bPlayerUnit = bPlayer;
        U->bScriptControlled = bControlled;
        U->FinishSpawning(Transform);
        return U;
    };
    AEIUnit* Hero = Spawn(true, false);
    AEIUnit* Resident = Spawn(true, true);
    AEIUnit* Npc = Spawn(false, false);
    if (!TestTrue(TEXT("units"), Hero && Resident && Npc)) return false;
    TestTrue(TEXT("the travelling hero waits out the catch-up"), AEIPlayGameMode::AwayDuringAbsence(*Hero));
    TestFalse(TEXT("a controlled resident stays in the world"), AEIPlayGameMode::AwayDuringAbsence(*Resident));
    TestFalse(TEXT("an ordinary resident is simulated"), AEIPlayGameMode::AwayDuringAbsence(*Npc));
    TestTrue(TEXT("the controlled resident is still a player unit (a wake source)"), Resident->bPlayerUnit && !Resident->bAbsent);
    return true;
}
#endif
