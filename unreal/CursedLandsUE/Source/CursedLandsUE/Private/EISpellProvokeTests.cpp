#if WITH_DEV_AUTOMATION_TESTS
// GPA-spells-4: a debuff cast at an NPC makes it hate the caster's side and answer (spells.gd PROVOKING_EFFECTS,
// UEISpellSubsystem::Provoke). GPA-spells-9: a lasting spell's later strike (owner only) names no attacker: the victim
// neither hates nor answers (take_damage owner_only).
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIHostilitySubsystem.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
struct FEIProvokeWorld
{
    UWorld* World = nullptr;
    UEIHostilitySubsystem* Hostility = nullptr;
    UEISpellSubsystem* Spells = nullptr;
    const ei::Database* Db = nullptr;
    bool Open(FAutomationTestBase& Test)
    {
        UGameInstance* Game = nullptr;
        if (GEngine)
            for (const FWorldContext& Context : GEngine->GetWorldContexts())
                if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
                    Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands") && Data->Game().db)
                {
                    Game = Context.World()->GetGameInstance();
                    Db = Data->Game().db.get();
                    break;
                }
        if (!Test.TestTrue(TEXT("open base spell database"), Game && Db)) return false;
        const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
            .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
        if (!Test.TestNotNull(TEXT("isolated world"), World)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->SetGameInstance(Game);
        Hostility = UEIHostilitySubsystem::Get(World);
        Spells = UEISpellSubsystem::Get(World);
        return Test.TestTrue(TEXT("hostility and spells"), Hostility && Spells);
    }
    ~FEIProvokeWorld()
    {
        if (!World) return;
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    }
    // A unit with no mask: a party hero (bParty) or a standard NPC with its AI.
    TPair<AEIUnit*, AEIUnitAI*> Spawn(const FVector& At, int32 Side, bool bParty) const
    {
        const FTransform Transform(At);
        AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!U) return {nullptr, nullptr};
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->bPlayerUnit = bParty;
        U->Side = Side;
        U->FinishSpawning(Transform);
        U->HP = U->Stats.MaxHP = 100.0f;
        U->Body.empty = true;
        U->SetActorEnableCollision(false);
        AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
        if (AI) AI->Possess(U);
        if (AI && !bParty) AI->SetMotivations(1, 0, false);
        Hostility->Register(U, 0.0f);
        return {U, AI};
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDebuffsProvokeTest, "CursedLands.Campaign.Spells.DebuffsProvoke",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDebuffsProvokeTest::RunTest(const FString& Parameters)
{
    FEIProvokeWorld W;
    if (!W.Open(*this)) return false;
    const auto Hero = W.Spawn(FVector(0, 0, 200), 0, true);
    const auto Npc = W.Spawn(FVector(500, 0, 200), 1, false);      // another side, no mask
    const auto Kin = W.Spawn(FVector(600, 0, 200), 0, false);      // the hero's own side
    if (!TestTrue(TEXT("a hero and two NPCs"), Hero.Key && Npc.Key && Npc.Value && Kin.Key && Kin.Value)) return false;
    const ei::spells::Spell Weak = ei::spells::parse(*W.Db, "weak");
    if (!TestTrue(TEXT("Weaken is a stock single-target debuff that provokes"),
        Weak.proto && ei::spells::directCast(Weak))) return false;
    if (!TestTrue(TEXT("the NPC is calm and hates nobody"), Npc.Value->IsIdle() && !W.Hostility->Hates(Npc.Key, 0))) return false;

    const int32 Provoked = W.Spells->Provoked;
    W.Spells->CastUnit(Hero.Key, TEXT("weak"), Npc.Key, Npc.Key->LogicLocation());
    TestEqual(TEXT("the cast provoked its target once"), W.Spells->Provoked, Provoked + 1);
    TestTrue(TEXT("the NPC hates the hero's side"), W.Hostility->Hates(Npc.Key, 0));
    TestTrue(TEXT("and turns on the caster (before: the debuff left it calm)"), Npc.Value->CurrentTarget() == Hero.Key);

    // A friend of the caster has nothing to answer: no mark, no fight.
    W.Spells->CastUnit(Hero.Key, TEXT("weak"), Kin.Key, Kin.Key->LogicLocation());
    TestFalse(TEXT("an own-side target hates nobody"), W.Hostility->Hates(Kin.Key, 0));
    TestTrue(TEXT("and stays calm"), Kin.Value->IsIdle());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOwnerOnlyStrikeIsQuietTest, "CursedLands.Campaign.Spells.OwnerOnlyStrikeDoesNotProvoke",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOwnerOnlyStrikeIsQuietTest::RunTest(const FString& Parameters)
{
    FEIProvokeWorld W;
    if (!W.Open(*this)) return false;
    const auto Hero = W.Spawn(FVector(0, 0, 200), 0, true);
    const auto Npc = W.Spawn(FVector(500, 0, 200), 1, false);
    if (!TestTrue(TEXT("a hero and an NPC"), Hero.Key && Npc.Key && Npc.Value)) return false;
    FEISpellDamageEvent Strike;
    Strike.Type = 3;            // fire
    Strike.bOwnerOnly = true;   // a wall's or fog's later strike
    Npc.Key->TakeDamage(5.0f, Strike, nullptr, Hero.Key);
    TestTrue(TEXT("the strike hurt"), Npc.Key->HP < 100.0f);
    TestFalse(TEXT("no hate (before: the campaign treated it as the caster's blow)"), W.Hostility->Hates(Npc.Key, 0));
    TestTrue(TEXT("no answer"), Npc.Value->IsIdle() && Npc.Value->CurrentTarget() == nullptr);
    // The same strike with a named attacker is the control: it marks and answers.
    Strike.bOwnerOnly = false;
    Npc.Key->TakeDamage(5.0f, Strike, Hero.Key->GetController(), Hero.Key);
    TestTrue(TEXT("a named strike marks the caster's side"), W.Hostility->Hates(Npc.Key, 0));
    TestTrue(TEXT("and is answered"), Npc.Value->CurrentTarget() == Hero.Key);
    return !HasAnyErrors();
}
#endif
