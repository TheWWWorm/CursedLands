#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EISpells.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

static std::unique_ptr<ei::Terrain> DiplomacyTestTerrain()
{
    ei::Bytes Header(38, 0);
    const auto Put = [&](int32 Offset, uint32 Value)
    {
        for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (8 * Index));
    };
    Put(0, ei::Terrain::MP_MAGIC);
    Put(8, 2);
    Put(12, 2);
    Put(16, 2);
    Put(20, 256);
    Put(28, 64);
    return ei::arena::courtyardHeader(std::move(Header), false);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEINpcBuffDiplomacyTest, "CursedLands.Campaign.Combat.NpcBuffDiplomacy",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEINpcBuffDiplomacyTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    const ei::Database* Db = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
                Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands") && Data->Game().db)
            {
                Game = Context.World()->GetGameInstance();
                Db = Data->Game().db.get();
                break;
            }
    if (!TestTrue(TEXT("open base spell database"), Game && Db)) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated cast world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };

    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Spells = UEISpellSubsystem::Get(World);
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestTrue(TEXT("native map, spells and hostility"), Map && Spells && Hostility)) return false;
    auto Terrain = DiplomacyTestTerrain();
    if (!TestTrue(TEXT("real map diplomacy storage"), Terrain != nullptr)) return false;
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});

    constexpr int32 CasterSide = 26, AllySide = 27, OutgoingSide = 28, NeutralSide = 29, EnemySide = 30;
    Map->SetRelation(AllySide, CasterSide, 0);
    Map->SetRelation(CasterSide, OutgoingSide, 0);
    Map->SetRelation(CasterSide, EnemySide, 2);
    if (!TestTrue(TEXT("fixture diplomacy distinguishes incoming friendship and outgoing-only friendship"),
        Map->Relation(AllySide, CasterSide) == 0 && Map->Relation(CasterSide, AllySide) == 1
        && Map->Relation(OutgoingSide, CasterSide) == 1 && Map->Relation(CasterSide, OutgoingSide) == 0))
        return false;

    const auto SpawnNpc = [&](const TCHAR* Name, int32 Side, double Offset)
    {
        const FTransform At(FRotator::ZeroRotator, FVector(2800 + Offset, -2800, 120));
        auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!U) return U;
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->bPlayerUnit = false;
        U->Side = Side;
        U->FinishSpawning(At);
        U->DisplayName = Name;
        U->Stats.MaxHP = U->HP = 100.0f;
        U->Body.empty = true;
        return U;
    };
    auto* Caster = SpawnNpc(TEXT("caster"), CasterSide, 0);
    auto* SameSide = SpawnNpc(TEXT("same side"), CasterSide, 60);
    auto* Ally = SpawnNpc(TEXT("incoming ally"), AllySide, 100);
    auto* OutgoingOnly = SpawnNpc(TEXT("outgoing only"), OutgoingSide, 110);
    auto* Neutral = SpawnNpc(TEXT("neutral"), NeutralSide, 150);
    auto* Enemy = SpawnNpc(TEXT("enemy"), EnemySide, 130);
    auto* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("actual caster, recipients and notice controller"),
        Caster && SameSide && Ally && OutgoingOnly && Neutral && Enemy && AI)) return false;
    AI->Possess(Caster);
    if (!TestTrue(TEXT("caster controller possessed the NPC"), Caster->GetController() == AI)) return false;
    Hostility->Register(Caster);
    Hostility->RestoreMask(Caster, {EnemySide});
    AI->RestoreNoticed(Enemy);
    if (!TestTrue(TEXT("enemy is hostile and noticed, while the four other recipients are unobserved"),
        AI->IsHostile(Enemy) && AI->HasNoticed(Enemy) && !AI->IsHostile(Ally) && !AI->IsHostile(Neutral)
        && !AI->HasNoticed(SameSide) && !AI->HasNoticed(Ally) && !AI->HasNoticed(OutgoingOnly) && !AI->HasNoticed(Neutral)))
        return false;

    const auto First = ei::spells::parse(*Db, "eagle_sight{ff;t2}");
    const auto Second = ei::spells::parse(*Db, "regeneration{ff;t2}");
    const auto Third = ei::spells::parse(*Db, "speed{fe;t2}");
    if (!TestTrue(TEXT("stock buffs supply three targets, exact filter runes, and no trace requirement"),
        First.proto && Second.proto && Third.proto && First.targets == 3 && Second.targets == 3 && Third.targets == 3
        && First.filter == 1 && Second.filter == 1 && Third.filter == 2
        && !ei::Database::number(*First.proto, "require_trace", 0.0)
        && !ei::Database::number(*Second.proto, "require_trace", 0.0)
        && !ei::Database::number(*Third.proto, "require_trace", 0.0)))
        return false;

    Spells->CastUnit(Caster, TEXT("eagle_sight{ff;t2}"), Neutral, Neutral->LogicLocation());
    TestTrue(TEXT("same-side NPC receives the actual buff without notice"), SameSide->Buffs.count("eagle_sight") == 1);
    TestTrue(TEXT("cross-side incoming friend receives the actual buff without notice"), Ally->Buffs.count("eagle_sight") == 1);
    TestTrue(TEXT("caster remains among eligible recipients"), Caster->Buffs.count("eagle_sight") == 1);
    TestTrue(TEXT("outgoing-only friend remains unknown"), OutgoingOnly->Buffs.empty());
    TestTrue(TEXT("explicit neutral recipient still needs knowledge"), Neutral->Buffs.empty());
    TestTrue(TEXT("noticed enemy remains excluded by the friend filter"), Enemy->Buffs.empty());

    AI->RestoreNoticed(Neutral);
    Spells->MultiTargets.Reset();
    Spells->CastUnit(Caster, TEXT("regeneration{ff;t2}"), Neutral, Neutral->LogicLocation());
    TestTrue(TEXT("explicit target can now receive the buff by notice"),
        AI->HasNoticed(Neutral) && Neutral->Buffs.count("regeneration") == 1);
    TestTrue(TEXT("known explicit target retains first recipient priority"),
        !Spells->MultiTargets.IsEmpty() && Spells->MultiTargets[0] == Neutral->DisplayName);
    TestTrue(TEXT("unseen outgoing-only friend still receives no effects"), OutgoingOnly->Buffs.empty());

    Spells->MultiTargets.Reset();
    Spells->CastUnit(Caster, TEXT("speed{fe;t2}"), Ally, Ally->LogicLocation());
    TestTrue(TEXT("hostile filter rejects the explicit known ally"), Ally->Buffs.count("speed") == 0);
    TestTrue(TEXT("noticed hostile recipient remains eligible for the hostile filter"), Enemy->Buffs.count("speed") == 1);
    TestTrue(TEXT("hostile filter dispatches to only the noticed enemy"),
        Spells->MultiTargets.Num() == 1 && Spells->MultiTargets[0] == Enemy->DisplayName);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWorldDiplomacyTest, "CursedLands.Campaign.AI.WorldDiplomacy",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWorldDiplomacyTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto NewWorld = [&]()
    {
        return UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    };
    auto* First = NewWorld();
    if (!TestNotNull(TEXT("first authority world"), First)) return false;
    ON_SCOPE_EXIT { First->DestroyWorld(false); };
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto Populate = [&](UWorld* World, int32 Relation, AEIUnitAI*& AI, AEIUnit*& Target) -> AEIMapActor*
    {
        auto* Map = World->SpawnActor<AEIMapActor>();
        auto* Observer = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
        Target = World->SpawnActor<AEIUnit>(FVector(300, 0, 0), FRotator::ZeroRotator, Spawn);
        AI = World->SpawnActor<AEIUnitAI>();
        auto Terrain = DiplomacyTestTerrain();
        if (!Map || !Observer || !Target || !AI || !Terrain) return nullptr;
        ei::Mob Mob;
        Mob.scriptText = "WorldScript()";
        Map->InitializeQueryFixture(std::move(Terrain), Mob, {});
        Map->SetRelation(26, 27, Relation);
        AI->Possess(Observer);
        Observer->SetSide(26);
        Target->SetSide(27);
        Observer->ScriptId = 101;
        auto* Script = UEIScriptSubsystem::Get(World);
        if (!Script || !Script->Start(Map, {Observer, Target}, {})) return nullptr;
        return Map->Relation(26, 27) == Relation ? Map : nullptr;
    };
    auto Query = [&](UWorld* World, const TCHAR* Expression, double Expected)
    {
        double Number = 0;
        FString Error;
        auto* Script = UEIScriptSubsystem::Get(World);
        if (TestTrue(Expression, Script && Script->RecordedEval(Expression, true, Number, Error)))
            TestEqual(Expression, Number, Expected);
        else if (!Error.IsEmpty()) AddError(Error);
    };
    AEIUnitAI* FirstAI = nullptr;
    AEIUnit* FirstTarget = nullptr;
    if (!TestNotNull(TEXT("first local relation table"), Populate(First, 2, FirstAI, FirstTarget))) return false;
    TestTrue(TEXT("first AI sees its faction enemy"), FirstAI->IsHostile(FirstTarget));
    {
        auto* Second = NewWorld();
        if (!TestNotNull(TEXT("second simultaneous authority world"), Second)) return false;
        ON_SCOPE_EXIT { Second->DestroyWorld(false); };
        AEIUnitAI* SecondAI = nullptr;
        AEIUnit* SecondTarget = nullptr;
        auto* SecondMap = Populate(Second, 1, SecondAI, SecondTarget);
        if (!TestNotNull(TEXT("second local relation table"), SecondMap)) return false;
        TestFalse(TEXT("same sides are neutral in the second world"), SecondAI->IsHostile(SecondTarget));
        TestTrue(TEXT("first world retains its enemy while second is live"), FirstAI->IsHostile(FirstTarget));
        TestEqual(TEXT("unit sees its own map's faction enemy"), CastChecked<AEIUnit>(FirstAI->GetPawn())->GetTeamAttitudeTowards(*FirstTarget), ETeamAttitude::Hostile);
        TestEqual(TEXT("an actor from another world is neutral"), FirstAI->GetTeamAttitudeTowards(*SecondTarget), ETeamAttitude::Neutral);
        Query(First, TEXT("GetDiplomacy(26,27)"), -1);
        Query(Second, TEXT("GetDiplomacy(26,27)"), 0);
        Query(First, TEXT("IsEnemy(GetObject(101),27)"), 1);
        Query(Second, TEXT("IsEnemy(GetObject(101),27)"), 0);
        auto* Observer = CastChecked<AEIUnit>(SecondAI->GetPawn());
        auto* Net = UEIHostilitySubsystem::Get(Second);
        if (!TestNotNull(TEXT("second world's hostility state"), Net)) return false;
        Net->Register(Observer, 0);
        SecondAI->HateAttacker(SecondTarget);
        TestTrue(TEXT("provoked observer targets a neutral faction"), SecondAI->IsHostile(SecondTarget));
        Query(Second, TEXT("IsEnemy(GetObject(101),27)"), 1);
        Query(Second, TEXT("IsEnemy(GetObject(101),59)"), 1);
        SecondMap->SetRelation(26, 27, 2);
        Observer->PeaceSides.AddUnique(27);
        TestFalse(TEXT("peace overrides the local faction and personal hate"), SecondAI->IsHostile(SecondTarget));
        Query(Second, TEXT("IsEnemy(GetObject(101),27)"), 0);
        Observer->PeaceSides.Remove(27);
        Net->ForgetSide(26, 27);
        SecondMap->SetRelation(26, 27, 0);
        Query(Second, TEXT("GetDiplomacy(26,27)"), 1);
        TestEqual(TEXT("second AI sees a new friend"), SecondAI->GetTeamAttitudeTowards(*SecondTarget), ETeamAttitude::Friendly);
        TestTrue(TEXT("second world's alliance leaves first AI hostile"), FirstAI->IsHostile(FirstTarget));
    }
    TestTrue(TEXT("destroying the second world leaves the first relation intact"), FirstAI->IsHostile(FirstTarget));
    return !HasAnyErrors();
}
#endif
