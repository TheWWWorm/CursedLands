// Regressions for three fixes of the 2026-11-05 gameplay audit that had none: the call for help on first sight
// (GPA-ai-5), the miss sound of a blow whose target escaped (GPA-combat-10) and the arrow leaving the hand
// (GPA-combat-12). Production code throughout; the tests only set up the units and the committed blow.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EIAudioSubsystem.h"
#include "EIGameData.h"
#include "EIHostilitySubsystem.h"
#include "EIMissile.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGameplayCallForHelpOnSightTest, "CursedLands.Campaign.AI.CallForHelpOnSight",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
        EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIGameplayCallForHelpOnSightTest::RunTest(const FString& Parameters)
{
    // ai.gd perceive: every newly noticed enemy of an NPC is a call for help; a known one, a friend or a party
    // unit's notice is none. Before the fix the call came only from a blow or the fight's repeat.
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestNotNull(TEXT("native hostility"), Hostility)) return false;
    // Hostility is each unit's hate mask (UEIHostilitySubsystem): the NPCs' side 1 hates the party's side 0 and
    // the party hates side 1; two NPCs of side 1 are friends.
    const auto Spawn = [&](const FVector& At, bool bParty) -> TPair<AEIUnit*, AEIUnitAI*>
    {
        const FTransform Transform(At);
        AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!U) return {nullptr, nullptr};
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->bPlayerUnit = bParty;
        U->Side = bParty ? 0 : 1;
        U->FinishSpawning(Transform);
        U->HP = U->Stats.MaxHP = 100.0f;
        U->SetActorEnableCollision(false);
        AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
        if (AI) AI->Possess(U);
        Hostility->Register(U, 0.0f);
        Hostility->RestoreMask(U, {bParty ? 1 : 0});
        return {U, AI};
    };
    const auto Npc = Spawn(FVector(0, 0, 200), false);
    const auto Friend = Spawn(FVector(300, 0, 200), false);
    const auto Hero = Spawn(FVector(600, 0, 200), true);
    if (!TestTrue(TEXT("units and controllers"), Npc.Key && Npc.Value && Friend.Key && Hero.Key && Hero.Value)) return false;
    if (!TestTrue(TEXT("the hero is the NPC's enemy, the other NPC its friend"),
        Npc.Value->IsHostile(Hero.Key) && !Npc.Value->IsHostile(Friend.Key))) return false;
    const int32 Before = Hostility->HelpCalls;
    Npc.Value->Notice(Friend.Key);
    TestEqual(TEXT("a friend noticed: no call"), Hostility->HelpCalls, Before);
    Npc.Value->Notice(Hero.Key);
    TestEqual(TEXT("a new enemy noticed: one call for help"), Hostility->HelpCalls, Before + 1);
    Npc.Value->Notice(Hero.Key);
    TestEqual(TEXT("the same enemy again: no second call"), Hostility->HelpCalls, Before + 1);
    Hero.Value->Notice(Npc.Key);
    TestEqual(TEXT("a party unit's notice calls no one"), Hostility->HelpCalls, Before + 1);
    return true;
}

namespace
{
// A world with the original data, as the melee blocker test opens it; null when no game data is loaded.
UGameInstance* EIAuditGapGame()
{
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
                return Context.World()->GetGameInstance();
    return nullptr;
}

AEIUnit* EIAuditGapSpawn(UWorld* World, const FVector& At, double Yaw)
{
    const FTransform Transform(FRotator(0.0, Yaw, 0.0), At);
    AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (U)
    {
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->FinishSpawning(Transform);
    }
    return U;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGameplayEscapedBlowMissTest, "CursedLands.Campaign.Combat.EscapedBlowMiss",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGameplayEscapedBlowMissTest::RunTest(const FString& Parameters)
{
    // The blow is rolled at the strike's start (RollBlow there); a target that leaves the planned reach by the impact
    // escapes it (549d40). A rolled miss still sounds then; a rolled hit that escaped is silent.
    UGameInstance* Game = EIAuditGapGame();
    if (!TestNotNull(TEXT("game instance with original data"), Game)) return false;
    auto* Data = Game->GetSubsystem<UEIGameDataSubsystem>();
    const FEIUnitStats Human = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("human prototype"), Human.bFound)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    AEIUnit* Attacker = EIAuditGapSpawn(World, FVector(0, 0, 200), 0.0);
    AEIUnit* Target = EIAuditGapSpawn(World, FVector(1000, 0, 200), 180.0);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("attacker, target and controller"), Attacker && Target && AI)) return false;
    Attacker->ApplyStats(Human);
    Attacker->bPlayerUnit = true;
    Attacker->Side = 0;
    Target->Side = 1;
    Target->HP = Target->Stats.MaxHP = 100.0f;
    AI->Possess(Attacker);
    UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
    if (!TestNotNull(TEXT("the world's audio"), Audio)) return false;
    if (!TestTrue(TEXT("a character's miss sounds"), Attacker->Stats.bCharacter)) return false;
    const float Reach2 = FMath::Square(200.0f);  // the target stands 10 m away: it has left the planned reach
    const int32 Escaped = AI->BlowsEscaped, Misses = Audio->UnitMisses;
    // AUD-d59c337: a miss rolled at the swing's start sounds at the attack clip's sound frame (unit_sounds.gd
    // ACT_ATTACK strike_miss), target gone or not; the escape neither sounds it again nor drops it.
    AI->bRollCarried = true;
    AI->bCarriedLands = false;
    Attacker->bStrikeMiss = true;
    AI->LandBlow(Target, Reach2, false, nullptr);
    TestEqual(TEXT("the blow escaped"), AI->BlowsEscaped, Escaped + 1);
    TestEqual(TEXT("the escape makes no second miss sound"), Audio->UnitMisses, Misses);
    TestTrue(TEXT("the rolled miss is still the clip's to sound"), Attacker->bStrikeMiss);
    TestEqual(TEXT("no damage"), Target->HP, 100.0f);
    AI->bCarriedLands = true;
    Attacker->bStrikeMiss = false;
    AI->LandBlow(Target, Reach2, false, nullptr);
    TestEqual(TEXT("an escaped rolled hit escapes too"), AI->BlowsEscaped, Escaped + 2);
    TestEqual(TEXT("an escaped rolled hit makes no miss sound"), Audio->UnitMisses, Misses);
    TestFalse(TEXT("and leaves none for its clip"), Attacker->bStrikeMiss);
    AI->bRollCarried = false;
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGameplayArrowFromHandTest, "CursedLands.Campaign.Combat.ArrowFromHand",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGameplayArrowFromHandTest::RunTest(const FString& Parameters)
{
    // ParticleFx.ranged_point: the missile leaves the hand that holds it (rh3 for a thrown or held missile), the
    // chest point in front of the shooter only when the figure has no such part. Before, every missile started at
    // the chest point.
    UGameInstance* Game = EIAuditGapGame();
    if (!TestNotNull(TEXT("game instance with original figure data"), Game)) return false;
    auto* Data = Game->GetSubsystem<UEIGameDataSubsystem>();
    const FEIUnitStats Human = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("human figure prototype"), Human.bFound && !Human.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    AEIUnit* Shooter = EIAuditGapSpawn(World, FVector(0, 0, 200), 0.0);
    AEIUnit* Target = EIAuditGapSpawn(World, FVector(1500, 0, 200), 180.0);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("shooter, target and controller"), Shooter && Target && AI)) return false;
    Shooter->ApplyStats(Human);
    Shooter->bPlayerUnit = true;
    Shooter->Side = 0;
    Target->Side = 1;
    FEIUnitSpawn Look;
    Look.Prototype = TEXT("Human Hero");
    Look.Template = Human.Figure;
    Look.Complexion = Human.Complexion;
    if (!TestTrue(TEXT("authored figure"), Shooter->SetupGear(Look))) return false;
    AI->Possess(Shooter);
    FVector Hand;
    if (!TestTrue(TEXT("the figure has its right hand"), Shooter->PartPoint(TEXT("rh3"), Hand))) return false;
    const FVector Chest = EILogicAt(Shooter) + Shooter->GetActorForwardVector() * (Shooter->BodyRadius() + 10.0f)
        + FVector(0, 0, Shooter->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 0.4f);
    if (!TestTrue(TEXT("the hand and the chest point differ, so the check tells them apart"),
        FVector::Dist(Hand, Chest) > 5.0)) return false;
    AI->Shoot(Target, true, ei::direct::Shot{});
    TArray<AEIMissile*> Missiles;
    for (TActorIterator<AEIMissile> It(World); It; ++It) Missiles.Add(*It);
    if (!TestEqual(TEXT("one missile"), Missiles.Num(), 1)) return false;
    // Launch only aims it; the world does not tick here, so it stands where Shoot spawned it.
    const FVector Start = Missiles[0]->GetActorLocation();
    TestTrue(FString::Printf(TEXT("the missile left the hand (start %s, hand %s, chest %s)"),
        *Start.ToString(), *Hand.ToString(), *Chest.ToString()), FVector::Dist(Start, Hand) < 1.0);
    // AUD-e7f0860: the arrow flies the original's step, 1.3333334 m a logic tick on the plane, not 28 m/s on the 3D distance.
    const FVector Launched = Missiles[0]->GetActorLocation();
    for (int32 Step = 0; Step < 5; ++Step) Missiles[0]->Tick(ei::play::LogicTick);
    const double FlownM = FVector::Dist2D(Missiles[0]->GetActorLocation(), Launched) / 100.0;
    TestTrue(FString::Printf(TEXT("five logic ticks fly 5 x 1.3333 m over the ground (%.3f m; before: 5 x 1.54 m)"), FlownM),
        FMath::IsNearlyEqual(FlownM, 5.0 * double(ei::play::ArrowStep), 0.02));
    return true;
}
#endif
