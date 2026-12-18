#if WITH_DEV_AUTOMATION_TESTS
// GPA-ai-7: a blow from an enemy replaces a walk order and a blow from a friend is not answered. GPA-ai-2: a revenge
// unit waits for a blow where a standard one engages on notice. GPA-ai-11: the player's fog is not the AI's.
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIHostilitySubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
struct FEIParityAiWorld
{
    UWorld* World = nullptr;
    UEIHostilitySubsystem* Hostility = nullptr;
    FEIParityAiWorld()
    {
        const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
            .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
        Hostility = World ? UEIHostilitySubsystem::Get(World) : nullptr;
    }
    ~FEIParityAiWorld() { if (World) World->DestroyWorld(false); }
    // As EIGameplayAuditGapTests.cpp: a unit with its AI, registered, hating the listed sides.
    TPair<AEIUnit*, AEIUnitAI*> Spawn(const FVector& At, int32 Side, bool bParty, const TArray<int32>& Hates, int32 Aggression = 0) const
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
        if (AI && !bParty) AI->SetMotivations(1, Aggression, false);   // 0 Standard, 1 Revenge
        Hostility->Register(U, 0.0f);
        Hostility->RestoreMask(U, Hates);
        return {U, AI};
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRetaliationRulesTest, "CursedLands.Campaign.AI.RetaliationAndRevenge",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRetaliationRulesTest::RunTest(const FString& Parameters)
{
    FEIParityAiWorld W;
    if (!TestTrue(TEXT("isolated world with hostility"), W.World && W.Hostility)) return false;
    const auto Hero = W.Spawn(FVector(600, 0, 200), 0, true, {1});
    const auto Walker = W.Spawn(FVector(0, 0, 200), 1, false, {0});          // a standard NPC hating the party
    const auto Idler = W.Spawn(FVector(0, 600, 200), 1, false, {0});
    const auto Kin = W.Spawn(FVector(300, 0, 200), 1, false, {0});            // its own side
    const auto Standard = W.Spawn(FVector(0, 1200, 200), 1, false, {0}, 0);
    const auto Revenge = W.Spawn(FVector(0, 1800, 200), 1, false, {0}, 1);
    if (!TestTrue(TEXT("every unit and mind"), Hero.Key && Walker.Value && Idler.Value && Kin.Key && Standard.Value && Revenge.Value))
        return false;
    if (!TestTrue(TEXT("the hero is the NPCs' enemy, the other NPC their friend"),
        Walker.Value->IsHostile(Hero.Key) && !Walker.Value->IsHostile(Kin.Key))) return false;

    // GPA-ai-7: on a walk, hit by an enemy: the walk is replaced by the answer.
    Walker.Value->State = AEIUnitAI::EState::Ordered;
    Walker.Value->OnAttacked(Hero.Key);
    TestTrue(TEXT("an NPC on a walk answers an enemy's blow (before: Ordered was excluded)"),
        Walker.Value->CurrentTarget() == Hero.Key);
    // Hit by a friend: no answer (before: no hostility check, the friend was fought).
    Idler.Value->OnAttacked(Kin.Key);
    TestTrue(TEXT("a friend's blow is not answered"), Idler.Value->IsIdle() && Idler.Value->CurrentTarget() == nullptr);

    // GPA-ai-2: the revenge unit knows the hero (noticed) and still waits; the standard one engages.
    Standard.Value->Notice(Hero.Key);
    Revenge.Value->Notice(Hero.Key);
    TestTrue(TEXT("a standard NPC engages what it noticed"), Standard.Value->EngageTarget() == Hero.Key);
    TestNull(TEXT("a revenge NPC does not (before: fight = true for both, it engaged on notice)"), Revenge.Value->EngageTarget());
    Revenge.Value->OnAttacked(Hero.Key);
    TestTrue(TEXT("a blow is what wakes it"), Revenge.Value->CurrentTarget() == Hero.Key);

    // AUD-26df1bc: the fight's rechoice. A second, nearer enemy scores better; a standard unit takes it, a revenge unit
    // keeps the attacker while it lives (0x5d2390). The choice reads the database, so this world has the game's data.
    UGameInstance* Game = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db)
        {
            Game = Context.World()->GetGameInstance();
            break;
        }
    if (!TestNotNull(TEXT("a game instance with the game's data"), Game)) return false;
    for (const int32 Aggression : {0, 1})
    {
        FEIParityAiWorld F;
        if (!TestTrue(TEXT("isolated world for the rechoice"), F.World && F.Hostility)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(F.World);
        F.World->SetGameInstance(Game);
        ON_SCOPE_EXIT { GEngine->DestroyWorldContext(F.World); };
        const auto Npc = F.Spawn(FVector(0, 0, 200), 1, false, {0}, Aggression);
        const auto Attacker = F.Spawn(FVector(900, 0, 200), 0, true, {1});
        const auto Nearer = F.Spawn(FVector(0, 200, 200), 0, true, {1});
        if (!TestTrue(TEXT("the NPC, its attacker and a bystander"), Npc.Key && Npc.Value && Attacker.Key && Nearer.Key)) return false;
        Npc.Key->Stats.Range = 2000.0f;  // both are in reach from where it stands: no path is asked for
        Npc.Value->RestoreNoticed(Attacker.Key);
        Npc.Value->OnAttacked(Attacker.Key);
        if (!TestTrue(TEXT("the blow is answered"), Npc.Value->State == AEIUnitAI::EState::Fighting
            && Npc.Value->CurrentTarget() == Attacker.Key)) return false;
        Npc.Value->RestoreNoticed(Nearer.Key);
        if (!TestTrue(TEXT("the nearer enemy is a hostile it has noticed"),
            Npc.Value->HasNoticed(Nearer.Key) && Npc.Value->IsHostile(Nearer.Key))) return false;
        const bool bChanged = Npc.Value->AiChoose(AEIUnitAI::EAiFrom::Fight);
        if (Aggression == 0)
        {
            TestTrue(TEXT("a standard unit changes to the nearer enemy"), bChanged && Npc.Value->CurrentTarget() == Nearer.Key);
        }
        else
        {
            TestFalse(TEXT("a revenge unit's rechoice changes nothing"), bChanged);
            TestTrue(TEXT("it keeps its attacker (before: it changed to the nearer enemy)"), Npc.Value->CurrentTarget() == Attacker.Key);
        }
    }

    // GPA-spells-8: a chosen cast uses the option's range. For a unit whose weapon is of type 16 (its spells are its
    // attack) that is its own attack range; before, the order kept the spell's, and it cast from farther or nearer.
    {
        const ei::Database* Db = Game->GetSubsystem<UEIGameDataSubsystem>()->Game().db.get();
        const double Spell = double(ei::spells::parse(*Db, "arrow").range);  // m
        FEIParityAiWorld F;
        if (!TestTrue(TEXT("a stock arrow spell and a world for the cast"), Spell >= 3.0 && F.World && F.Hostility)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(F.World);
        F.World->SetGameInstance(Game);
        ON_SCOPE_EXIT { GEngine->DestroyWorldContext(F.World); };
        const float Own = float(Spell * 50.0);  // cm: half the spell's reach
        const auto Caster = F.Spawn(FVector(0, 0, 200), 1, false, {0});
        const auto Foe = F.Spawn(FVector(Own * 0.5f, 0, 200), 0, true, {1});
        if (!TestTrue(TEXT("the caster and its foe"), Caster.Key && Caster.Value && Foe.Key)) return false;
        Caster.Key->Stats.ProtoSpells = {TEXT("arrow")};
        Caster.Key->Stats.WeaponTypeId = 16;
        Caster.Key->Stats.Range = Own;
        Caster.Key->Stats.MaxMana = Caster.Key->Mana = 200.0f;
        Caster.Key->Stats.Intel = 25.0f;
        Caster.Value->ResetAiOptions();
        Caster.Value->RestoreNoticed(Foe.Key);
        Caster.Value->OnAttacked(Foe.Key);
        if (Caster.Value->State != AEIUnitAI::EState::Casting) Caster.Value->AiChoose(AEIUnitAI::EAiFrom::Fight);
        if (!TestTrue(TEXT("it chooses its spell on the foe"), Caster.Value->State == AEIUnitAI::EState::Casting
            && Caster.Value->bAiCast && Caster.Value->CastSpell == TEXT("arrow") && Caster.Value->ActTarget() == Foe.Key)) return false;
        TestEqual(TEXT("the cast's range is the unit's attack range (before: the spell's, twice as far)"), Caster.Value->CastRange, Own, 0.5f);
        // The foe steps back between the two ranges: the unit has to come closer first (no way in this empty world).
        Foe.Key->SetActorLocation(FVector(Own * 1.5f, 0, 200));
        Caster.Value->CastTick(ei::play::LogicTick);
        TestTrue(TEXT("no cast from beyond it (before: it cast at once)"),
            Caster.Value->CastPhase == 0 && Caster.Value->CastsStarted == 0);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFogDoesNotBlindTheAITest, "CursedLands.Campaign.AI.FogDoesNotBlindTheAI",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFogDoesNotBlindTheAITest::RunTest(const FString& Parameters)
{
    FEIParityAiWorld W;
    if (!TestTrue(TEXT("isolated world with hostility"), W.World && W.Hostility)) return false;
    // Two NPC factions fighting each other, out of the party's sight (fogged for the player).
    const auto A = W.Spawn(FVector(0, 0, 200), 1, false, {2});
    const auto B = W.Spawn(FVector(800, 0, 200), 2, false, {1});
    if (!TestTrue(TEXT("two NPCs"), A.Value && B.Key)) return false;
    A.Value->RestoreNoticed(B.Key);
    TestTrue(TEXT("A has noticed its enemy"), A.Value->HasNoticed(B.Key) && A.Value->IsHostile(B.Key));
    TestTrue(TEXT("shown: a choice"), A.Value->HasEnemyChoice());
    B.Key->SetFogged(true);
    TestTrue(TEXT("fogged for the player: still the AI's choice (before: IsHidden() dropped it)"), A.Value->HasEnemyChoice());
    B.Key->SetFogged(false);
    B.Key->SetScriptHidden(true);
    TestFalse(TEXT("a script-hidden unit is not a choice (the one hidden flag the original reads)"), A.Value->HasEnemyChoice());
    return !HasAnyErrors();
}
#endif
