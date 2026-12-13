#if WITH_DEV_AUTOMATION_TESTS
// AUD-6b2b134: an ownerless area spell (a script's Acid Column) applied its race exclusions at the impact: with the
// human rune (filter bit 4) a human in it took nothing. The original tests the filter only with a caster (683570), as
// Hit does; a living caster's filtered area still spares the excluded race.
// PAR-17c534f: a script-hidden unit in an area is struck too (the original's collector does not read HideObject's flag).
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOwnerlessAreaFilterTest, "CursedLands.Campaign.Spells.OwnerlessAreaIgnoresRaces",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOwnerlessAreaFilterTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("a human prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    const auto Spawn = [&](const FVector& At) -> AEIUnit*
    {
        auto* Unit = World->SpawnActor<AEIUnit>(At, FRotator::ZeroRotator);
        if (!Unit) return nullptr;
        Unit->Prototype = TEXT("Human Hero");
        Unit->ApplyStats(Stats);
        FEIUnitSpawn Look;
        Look.Prototype = Unit->Prototype;
        Look.Template = Stats.Figure;
        Look.Complexion = Stats.Complexion;
        return Unit->SetupGear(Look) && Unit->Figure ? Unit : nullptr;
    };
    AEIUnit* Human = Spawn(FVector(0.0, 0.0, 100.0));
    AEIUnit* Caster = Spawn(FVector(3000.0, 0.0, 100.0));
    UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
    if (!TestTrue(TEXT("a human, a caster and the spells"), Human && Caster && Spells)) return false;
    if (!TestTrue(TEXT("the human's figure is a human's"), Human->Figure->Template().Equals(TEXT("unhuma"), ESearchCase::IgnoreCase)
        || Human->Figure->Template().Equals(TEXT("unhufe"), ESearchCase::IgnoreCase))) return false;

    // A 6 m area on the human with the human exclusion (the fh rune's filter bit 4).
    ei::spells::Spell Area;
    Area.radius = 6.0f;
    Area.filter = 4u;
    TestEqual(TEXT("an ownerless area strikes the human (before: spared by the race rune)"), Spells->AreaHit(nullptr, Area, FVector(0.0, 0.0, 0.0)), 1);
    TestEqual(TEXT("a living caster's filtered area spares it"), Spells->AreaHit(Caster, Area, FVector(0.0, 0.0, 0.0)), 0);
    Area.filter = 0u;
    TestEqual(TEXT("an unfiltered one strikes it either way"), Spells->AreaHit(Caster, Area, FVector(0.0, 0.0, 0.0)), 1);

    // PAR-17c534f: a script-hidden unit (HideObject) is struck as in the original and Godot; a party member away on a
    // catch-up is not in the world the spell reaches.
    Human->SetScriptHidden(true);
    TestEqual(TEXT("PAR-17c534f: a script-hidden unit in the area is struck (before: spared)"), Spells->AreaHit(nullptr, Area, FVector(0.0, 0.0, 0.0)), 1);
    Human->SetScriptHidden(false);
    Human->bAbsent = true;
    TestEqual(TEXT("PAR-17c534f: an absent party member is not"), Spells->AreaHit(nullptr, Area, FVector(0.0, 0.0, 0.0)), 0);
    Human->bAbsent = false;

    // PAR-08f4b37: the area tests a unit where the grid has it (LogicLocation), not its drawn actor a tick behind.
    const FVector Drawn = Human->GetActorLocation();
    Human->SetLogicSpot(Drawn + FVector(700.0, 0.0, 0.0));
    Human->NoteLogicDrawn(Drawn);
    TestEqual(TEXT("PAR-08f4b37: a unit whose logical spot left the 6 m area is spared (before: struck where drawn)"),
        Spells->AreaHit(nullptr, Area, FVector(0.0, 0.0, 0.0)), 0);
    TestEqual(TEXT("PAR-08f4b37: and struck where its logical spot is"), Spells->AreaHit(nullptr, Area, FVector(700.0, 0.0, 0.0)), 1);
    // GPA-spells-2 / GPA-spells-3: a lasting spell's strike (owner only) and a dead caster's area still pay the party,
    // and the dead caster's race filter still holds.
    const ei::Database* Db = Data->Game().db.get();
    ei::spells::Spell Bolt = ei::spells::parse(*Db, "lightning{t2}");
    if (!TestNotNull(TEXT("the lightning prototype"), Bolt.proto)) return false;
    Bolt.effect = 1.0e5;  // enough to kill a hero-sized body whatever its armour
    Bolt.radius = 6.0;
    Bolt.filter = 0u;
    AEIUnit* Ally = Spawn(FVector(6000.0, 0.0, 100.0));
    AEIUnit* VictimA = Spawn(FVector(9000.0, 0.0, 100.0));
    AEIUnit* VictimB = Spawn(FVector(0.0, 4000.0, 100.0));
    if (!TestTrue(TEXT("an ally and two victims"), Ally && VictimA && VictimB)) return false;
    Caster->bPlayerUnit = Ally->bPlayerUnit = true;   // the Human prototype spawns as no player's unit
    VictimA->Stats.KillExperience = VictimB->Stats.KillExperience = 200.0f;
    const int32 Gains = Ally->ExperienceGains;
    // spells-2: SpellDamage(..., bOwnerOnly = true) is a wall's or fog's later strike; the caster stays the killer.
    Spells->SpellDamage(Caster, Bolt, VictimA, true);
    TestFalse(TEXT("the owner-only strike killed its victim"), VictimA->IsAlive());
    TestEqual(TEXT("and paid the party (before: the strike named no killer, no experience)"), Ally->ExperienceGains, Gains + 1);
    // spells-3: the caster dies; its area still honours its filter and still credits it.
    Caster->Kill();
    if (!TestFalse(TEXT("the caster lies dead"), Caster->IsAlive())) return false;
    Area.filter = 4u;   // spare humans (the fh rune)
    TestEqual(TEXT("a dead caster's filtered area spares the human (before: it counted as ownerless and struck it)"),
        Spells->AreaHit(Caster, Area, FVector(700.0, 0.0, 0.0)), 0);
    TestTrue(TEXT("the spared human lives"), Human->IsAlive());
    const int32 Before = Ally->ExperienceGains;
    TestEqual(TEXT("a dead caster's area strikes"), Spells->AreaHit(Caster, Bolt, FVector(0.0, 4000.0, 0.0)), 1);
    TestFalse(TEXT("and kills"), VictimB->IsAlive());
    TestEqual(TEXT("the kill is credited to the dead caster's party (before: no credit)"), Ally->ExperienceGains, Before + 1);
    return !HasAnyErrors();
}
#endif
