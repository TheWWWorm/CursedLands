// A same-tick kill through the real Apply, Tick and experience paths.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIGameData.h"
#include "EISaveGame.h"
#include "EIFormats_spells.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
constexpr float StepSeconds = ei::play::LogicTick;
constexpr float StepCm = ei::spells::MissileStep * 100.0f;

struct FSpellImpactWorld
{
    UWorld* World = nullptr;
    UEISpellSubsystem* Spells = nullptr;
    const ei::Database* Db = nullptr;

    ~FSpellImpactWorld()
    {
        if (!World) return;
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    }

    bool Setup()
    {
        if (!GEngine) return false;
        UGameInstance* Game = nullptr;
        for (const auto& Context : GEngine->GetWorldContexts())
        {
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
                Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands") && Data->Game().db)
            {
                Game = Context.World()->GetGameInstance();
                Db = Data->Game().db.get();
                break;
            }
        }
        if (!Game || !Db) return false;
        const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
            .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
        if (!World) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->SetGameInstance(Game);
        Spells = UEISpellSubsystem::Get(World);
        return Spells != nullptr;
    }

    AEIUnit* Spawn(const FVector& At, bool bParty, float HP = 100.0f) const
    {
        const FTransform Transform(At);
        auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!Unit) return nullptr;
        Unit->AutoPossessAI = EAutoPossessAI::Disabled;
        Unit->bPlayerUnit = bParty;
        Unit->Side = bParty ? 0 : 1;
        Unit->FinishSpawning(Transform);
        Unit->Body.empty = true;
        Unit->HP = Unit->Stats.MaxHP = HP;
        Unit->Stats.Armour.Init(0.0f, 7);
        Unit->Stats.Intel = 25.0f;
        return Unit;
    }

    void Tick(int32 Ticks = 1) const
    {
        for (int32 I = 0; I < Ticks; ++I) Spells->Tick(StepSeconds);
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSpellImpactOrderTest, "CursedLands.Campaign.Combat.SpellImpactOrder",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignSpellImpactOrderTest::RunTest(const FString& Parameters)
{
    FSpellImpactWorld F;
    if (!TestTrue(TEXT("isolated world with stock spell database"), F.Setup())) return false;
    const auto Arrow = ei::spells::parse(*F.Db, "arrow");
    const auto Acid = ei::spells::parse(*F.Db, "acid_column");
    if (!TestTrue(TEXT("stock damaging arrow and acid column"),
        Arrow.proto && Arrow.effect > 1.0 && Acid.proto && Acid.effect > 1.0
        && Acid.radius > 0.0 && Acid.radius < 20.0 && !Arrow.filter && !Acid.filter)) return false;

    double LaneY = 0;
    const auto Check = [&](const FString& Label, bool bMissile, bool bPlayerFirst, bool bStaggered = false)
    {
        const FVector Centre(0.0, LaneY, 200.0);
        LaneY += 10000.0;
        // Staggered control: the second shot starts closer and must land
        // sooner even though the first is still alive in the queue.
        const double FirstDist = bMissile ? StepCm * (bStaggered ? 3.5 : 2.5) : 2500.0;
        const double SecondDist = bMissile ? StepCm * (bStaggered ? 0.5 : 2.5) : 2500.0;
        auto* First = F.Spawn(Centre + FVector(-FirstDist, 0.0, 0.0), bPlayerFirst);
        auto* Second = F.Spawn(Centre + FVector(SecondDist, 0.0, 0.0), !bPlayerFirst);
        auto* Target = F.Spawn(Centre, false, 1.0f);
        if (!TestTrue(Label + TEXT(" actors spawned"), First && Second && Target)) return;
        Target->Stats.KillExperience = 100.0f;
        auto* PlayerCaster = bPlayerFirst ? First : Second;
        const int32 XPBefore = PlayerCaster->ExperienceGains;
        const int32 DamageBefore = F.Spells->Hits;
        const int32 LaunchBefore = F.Spells->MissilesLaunched;
        const int32 MissileBefore = F.Spells->MissileHits;
        const int32 AreaBefore = F.Spells->AreasLanded;
        const int32 AreaStruckBefore = F.Spells->AreaStruck;

        const FString Spell = bMissile ? TEXT("arrow") : TEXT("acid_column");
        F.Spells->Apply(First, Spell, bMissile ? Target : nullptr, Centre);
        F.Spells->Apply(Second, Spell, bMissile ? Target : nullptr, Centre);
        TestEqual(Label + TEXT(" two delayed effects queued"), F.Spells->RunningCount(), 2);
        const int32 LandingTick = bMissile ? (bStaggered ? 1 : 3) : ei::spells::AcidColumnTicks;
        F.Tick(LandingTick - 1);
        TestTrue(Label + TEXT(" target lives until the due tick"), Target->IsAlive() && Target->HP == 1.0f);
        F.Tick();
        TestTrue(Label + TEXT(" lethal impact resolves on the expected tick"), !Target->IsAlive() && Target->HP == 0.0f);
        // Only AEIUnit::AwardKill from a party caster awards XP here. These
        // cases have precisely two casters and one victim in the impact area.
        const bool bExpectPlayerCredit = bStaggered ? !bPlayerFirst : bPlayerFirst;
        TestEqual(Label + TEXT(" real kill credit"), PlayerCaster->ExperienceGains - XPBefore, bExpectPlayerCredit ? 1 : 0);
        TestEqual(Label + TEXT(" remaining queued missile"), F.Spells->RunningCount(), bStaggered ? 1 : 0);
        if (bStaggered) F.Tick(3);
        TestEqual(Label + TEXT(" exactly one damage event"), F.Spells->Hits - DamageBefore, 1);
        TestEqual(Label + TEXT(" missile launches"), F.Spells->MissilesLaunched - LaunchBefore, bMissile ? 2 : 0);
        TestEqual(Label + TEXT(" only a living eligible missile target counts as struck"),
            F.Spells->MissileHits - MissileBefore, bMissile ? 1 : 0);
        TestEqual(Label + TEXT(" delayed area landings"), F.Spells->AreasLanded - AreaBefore, bMissile ? 0 : 2);
        TestEqual(Label + TEXT(" delayed area strikes"), F.Spells->AreaStruck - AreaStruckBefore, bMissile ? 0 : 1);
        TestEqual(Label + TEXT(" finished queues empty"), F.Spells->RunningCount(), 0);
    };
    Check(TEXT("simultaneous missiles, player first"), true, true);
    Check(TEXT("simultaneous missiles, NPC first"), true, false);
    Check(TEXT("simultaneous acid columns, player first"), false, true);
    Check(TEXT("simultaneous acid columns, NPC first"), false, false);
    Check(TEXT("later-created missile lands sooner"), true, true, true);

    // An enemies-only arrow still launches but cannot hit a neutral actor.
    const auto Filtered = ei::spells::parse(*F.Db, "arrow{fe}");
    if (!TestTrue(TEXT("stock enemies-only rune is available"), (Filtered.filter & 2u) != 0)) return false;
    auto* Source = F.Spawn(FVector(0, LaneY, 200), true);
    auto* Neutral = F.Spawn(FVector(0.5 * StepCm, LaneY, 200), false);
    if (!TestTrue(TEXT("filtered missile actors"), Source && Neutral)) return false;
    const int32 Launches = F.Spells->MissilesLaunched;
    const int32 Contacts = F.Spells->MissileHits;
    F.Spells->Apply(Source, TEXT("arrow{fe}"), Neutral, Neutral->GetActorLocation());
    F.Tick();
    TestEqual(TEXT("filtered missile launches"), F.Spells->MissilesLaunched, Launches + 1);
    TestEqual(TEXT("filtered missile is not counted as a hit"), F.Spells->MissileHits, Contacts);
    TestEqual(TEXT("filtered missile leaves the neutral unit untouched"), Neutral->HP, 100.0f);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignMixedSpellImpactOrderTest, "CursedLands.Campaign.Combat.MixedSpellImpactOrder",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignMixedSpellImpactOrderTest::RunTest(const FString& Parameters)
{
    const auto Check = [this](bool bAreaFirst, bool bSave)
    {
        FSpellImpactWorld Original, Restored;
        if (!TestTrue(TEXT("mixed impact worlds initialized"), Original.Setup() && (!bSave || Restored.Setup()))) return;
        constexpr int32 Landing = ei::spells::AcidColumnTicks;
        constexpr int32 SaveAfter = 5;
        const double ArrowDistance = StepCm * (Landing - 0.5);
        const FVector Centre(0.0, 0.0, 200.0);
        const auto Spawn = [&](FSpellImpactWorld& World, TArray<AEIUnit*>& Units)
        {
            Units.Add(World.Spawn(Centre + FVector(-2500.0, 0.0, 0.0), true));
            Units.Add(World.Spawn(Centre + FVector(ArrowDistance, 0.0, 0.0), false));
            Units.Add(World.Spawn(Centre, false, 1.0f));
            if (!Units[0] || !Units[1] || !Units[2]) return false;
            Units[2]->Stats.KillExperience = 100.0f;
            return true;
        };
        TArray<AEIUnit*> Source;
        if (!TestTrue(TEXT("stock mixed impact casters and victim"), Spawn(Original, Source))) return;
        const auto Acid = [&] { Original.Spells->Apply(Source[0], TEXT("acid_column"), nullptr, Centre); };
        const auto Arrow = [&] { Original.Spells->Apply(Source[1], TEXT("arrow"), Source[2], Centre); };
        if (bAreaFirst)
        {
            Acid();
            Arrow();
        }
        else
        {
            Arrow();
            Acid();
        }

        FSpellImpactWorld* World = &Original;
        TArray<AEIUnit*> Active = Source;
        int32 Remaining = Landing;
        if (bSave)
        {
            Original.Tick(SaveAfter);
            TestTrue(TEXT("neither mixed effect lands before save"), Source[2]->IsAlive() && Original.Spells->Hits == 0);
            TArray<FEISavedSpell> Records;
            Original.Spells->SaveRunning(Records, [&Source](const AEIUnit* Actor) -> int32
            {
                for (int32 I = 0; I < Source.Num(); ++I)
                {
                    if (Source[I] == Actor) return I;
                }
                return INDEX_NONE;
            });
            if (!TestEqual(TEXT("two active impact rows saved"), Records.Num(), 2)) return;
            TestEqual(TEXT("existing rows retain cross-kind creation order"), Records[0].Kind, bAreaFirst ? 1 : 2);
            Active.Reset();
            if (!TestTrue(TEXT("replacement casters and victim"), Spawn(Restored, Active))) return;
            Restored.Spells->RestoreRunning(Records, [&Active](int32 Index) -> AEIUnit*
            {
                return Active.IsValidIndex(Index) ? Active[Index] : nullptr;
            }, [](const FGuid&) -> AEIUnit* { return nullptr; });
            if (!TestEqual(TEXT("both mixed impacts restored"), Restored.Spells->RunningCount(), 2)) return;
            World = &Restored;
            Remaining -= SaveAfter;
        }

        World->Tick(Remaining - 1);
        TestTrue(TEXT("both mixed effects retain their own due tick"), Active[2]->IsAlive()
            && World->Spells->Hits == 0 && World->Spells->RunningCount() == 2);
        World->Tick();
        TestFalse(TEXT("mixed due tick kills victim"), Active[2]->IsAlive());
        TestEqual(TEXT("older kind gets real party credit only when its caster is the player"),
            Active[0]->ExperienceGains, bAreaFirst ? 1 : 0);
        TestEqual(TEXT("exactly one mixed damage call"), World->Spells->Hits, 1);
        TestEqual(TEXT("missile count reflects whether its victim was still alive"), World->Spells->MissileHits, bAreaFirst ? 0 : 1);
        TestEqual(TEXT("area count reflects whether its victim was still alive"), World->Spells->AreaStruck, bAreaFirst ? 1 : 0);
        TestEqual(TEXT("mixed due queues empty"), World->Spells->RunningCount(), 0);
    };
    Check(true, false);
    Check(false, false);
    Check(true, true);
    Check(false, true);
    return true;
}

#endif
