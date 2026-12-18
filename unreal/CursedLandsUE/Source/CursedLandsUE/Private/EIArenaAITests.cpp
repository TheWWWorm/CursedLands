// Requires the normal native game context with its verified external database.
// A separate transient world owns every actor; no player profile or live board changes.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIArenaState.h"
#include "EIArenaHooks.h"
#include "EIDirectAim.h"
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIMissile.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EISpells.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaAIPolicyTest, "CursedLands.Arena.AI.ApproachAndProtectedArea",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIArenaAIPolicyTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (auto W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("native game instance"), GI)) return false;
    auto Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("verified game data already open"), Data && Data->IsOpen() && Data->Game().db)) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    World->SetGameInstance(GI);
    FActorSpawnParameters Spawn; Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto SpawnUnit = [&] { return World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn); };
    auto Caster = SpawnUnit(), Durable = SpawnUnit(), Foe = SpawnUnit(), Ally = SpawnUnit(), Foreign = SpawnUnit();
    auto AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("native actors"), Caster && Durable && Foe && Ally && Foreign && AI)) return false;
    AI->Possess(Caster);
    Caster->Side = Ally->Side = 1; Durable->Side = Foe->Side = Foreign->Side = 2;
    for (auto U : {Caster, Durable, Foe, Ally, Foreign}) {
        U->HP = U->Stats.MaxHP = 100; U->Mana = 100;
        U->SetActorTickEnabled(false); U->Stats.Altitude = 0;
        U->Body.empty = true; U->Stats.Armour.Init(0.f, 7);
    }
    // A 10 m bow as EIFormats derives an archer (reach = max(1 m, range)); the attack distance reads the range (PAR-38858e1).
    Caster->Stats.bRanged = true; Caster->Stats.Range = Caster->Stats.Reach = 1000;
    Caster->SetActorLocation(FVector(0,0,200));
    Durable->SetActorLocation(FVector(300,0,200));
    Foe->SetActorLocation(FVector(1000,0,200)); Foe->HP = 5;
    Ally->SetActorLocation(FVector(1100,0,200));
    Foreign->SetActorLocation(FVector(1000,0,200));
    ei::aiopts::Option Area; Area.type = 2; Area.radius = 3; Area.range = 12; Area.v[3] = 10; Area.slot = "fireball";
    TestFalse(TEXT("campaign allied frontline remains unsafe"), AI->AiAreaSafe(Area, Foe));
    Caster->SetActorLocation(FVector(900,0,200));
    TestFalse(TEXT("campaign caster inside remains unsafe"), AI->AiAreaSafe(Area, Foe));
    Caster->SetActorLocation(FVector(0,0,200));

    FURL URL; URL.AddOption(TEXT("game=/Script/CursedLandsUE.EIArenaGameMode"));
    if (!TestTrue(TEXT("isolated arena game mode"), World->SetGameMode(URL))) return false;
    auto Mode = World->GetAuthGameMode<AEIArenaGameMode>();
    if (!TestNotNull(TEXT("arena mode"), Mode)) return false;
    Mode->Arena.Reset(new FEIArenaState());
    auto& Board = Mode->Arena->Boards[0]; Board = std::make_unique<FEIArenaBoard>(); Board->bFighting = true;
    auto& Other = Mode->Arena->Boards[1]; Other = std::make_unique<FEIArenaBoard>(); Other->Player = 1; Other->bFighting = true;
    for (auto U : {Caster, Durable, Foe, Ally}) Mode->Arena->Membership.Add(U, Board.get());
    Mode->Arena->Membership.Add(Foreign, Other.get());
    // A visually nearer unit on a different board cannot intercept this ray.
    Foreign->SetActorLocation(FVector(150,0,200));
    float RayFraction=1;
    TestEqual(TEXT("direct ray ignores nearer foreign-board body"),
        EIDirectAim::RayBody(World,Caster,Caster->GetActorLocation(),FVector(1000,0,200),RayFraction),Durable);
    Foreign->SetActorLocation(FVector(1000,0,200));
    ei::direct::Shot DirectRecord; DirectRecord.raw=1; DirectRecord.types[2]=1; DirectRecord.aim=1;
    auto DirectShot = [&](AEIUnit* Source,const FVector& Direction=FVector::UpVector)
    {
        auto Missile=World->SpawnActor<AEIMissile>(Source->GetActorLocation(),FRotator::ZeroRotator,Spawn);
        if(Missile) Missile->LaunchDirect(Source,Direction,DirectRecord,10000);
        return Missile;
    };
    auto Stopped=DirectShot(Caster);
    if(!TestNotNull(TEXT("native direct missile before board stop"),Stopped)) return false;
    Board->bFighting=false; Stopped->Tick(.01f);
    TestTrue(TEXT("stopped board retires direct missile before flight"),Stopped->IsActorBeingDestroyed()); Board->bFighting=true;
    auto Finished=DirectShot(Caster);
    if(!TestNotNull(TEXT("native direct missile before finish"),Finished)) return false;
    Board->bFinished=true; Finished->Tick(.01f);
    TestTrue(TEXT("finished board retires direct missile"),Finished->IsActorBeingDestroyed()); Board->bFinished=false;
    auto Retiring=DirectShot(Caster);
    if(!TestNotNull(TEXT("native direct missile before world retirement"),Retiring)) return false;
    Mode->Arena->bRetiring=true; Retiring->Tick(.01f);
    TestTrue(TEXT("retiring arena retires direct missile"),Retiring->IsActorBeingDestroyed()); Mode->Arena->bRetiring=false;
    auto Reset=DirectShot(Caster);
    if(!TestNotNull(TEXT("native direct missile before membership reset"),Reset)) return false;
    Mode->Arena->Membership.Remove(TWeakObjectPtr<AEIUnit>(Caster)); Reset->Tick(.01f);
    TestTrue(TEXT("board membership reset retires old direct missile"),Reset->IsActorBeingDestroyed());
    Mode->Arena->Membership.Add(Caster,Board.get());
    auto DeadSource=SpawnUnit();
    if(!TestNotNull(TEXT("native source for death policy"),DeadSource)) return false;
    DeadSource->HP=DeadSource->Stats.MaxHP=100; DeadSource->Body.empty=true; DeadSource->Side=1;
    DeadSource->SetActorLocation(FVector(0,-500,200)); Mode->Arena->Membership.Add(DeadSource,Board.get());
    auto DeadAI=World->SpawnActor<AEIUnitAI>(); auto DeathTarget=SpawnUnit();
    if(!TestTrue(TEXT("native death-policy AI and target"),DeadAI && DeathTarget)) return false;
    DeadAI->Possess(DeadSource); DeathTarget->HP=DeathTarget->Stats.MaxHP=100; DeathTarget->Body.empty=true;
    DeathTarget->Stats.Armour.Init(0,7); DeathTarget->Stats.HeldWeaponType=5; DeathTarget->Side=2;
    DeathTarget->SetActorLocation(FVector(500,-500,200)); Mode->Arena->Membership.Add(DeathTarget,Board.get());
    auto Surviving=DirectShot(DeadSource,FVector::ForwardVector);
    if(!TestNotNull(TEXT("native arrow before source death"),Surviving)) return false;
    DeadSource->Kill(); TestFalse(TEXT("source is actually dead"),DeadSource->IsAlive()); Surviving->Tick(.01f);
    TestFalse(TEXT("dead source alone does not cancel active-board arrow"),Surviving->IsActorBeingDestroyed());
    Surviving->Tick(.3f);
    TestTrue(TEXT("dead source arrow still reaches its actual body contact"),Surviving->IsActorBeingDestroyed());
    TestEqual(TEXT("dead source arrow still applies its carried damage"),DeathTarget->HP,99.f);
    TestEqual(TEXT("dead source arrow resolves contact once"),DeadAI->DirectContacts,1);
    const uint64 BeforeRng = Board->Rng.state;
    ei::aiopts::Caster Me; Me.hp = Me.maxHp = 100; Me.trialsBudget = EIArenaHooks::IsArena(Caster);
    auto A = AI->AiCandidate(Durable, 1), B = AI->AiCandidate(Foe, 2);
    ei::aiopts::Option Weapon; Weapon.v[2] = 10;
    ei::aiopts::Options Options; Options.a = {Weapon};
    auto Accept = [](const auto&, const auto&) { return true; };
    auto Ignore = [](const auto&) {};
    auto Choice = ei::aiopts::choose(Options, Me, {A,B}, {}, {"",A}, false, Accept, Accept, Ignore);
    TestTrue(TEXT("native effective-reach candidates select finishable ranged target"), Choice.valid && Choice.target == B.id);
    // game.exe's attack distance (0x54c070): both body radii plus the 10 m range (PAR-38858e1).
    TestEqual(TEXT("effective native ranged reach in metres"), B.weaponReach, (Caster->BodyRadius() + Foe->BodyRadius()) / 100.f + 10.f, 1e-3f);
    TestTrue(TEXT("arena area helps grounded allied frontline"), AI->AiAreaSafe(Area, Foe));
    Caster->SetActorLocation(FVector(900,0,200));
    TestTrue(TEXT("arena caster inside radius is protected"), AI->AiAreaSafe(Area, Foe));
    Caster->SetActorLocation(FVector(0,0,200));
    TestFalse(TEXT("foreign board is unreachable"), AI->AiReach(Area, Foreign));
    Options.a = {Area};
    Choice = ei::aiopts::choose(Options, Me, {B}, {}, {}, false,
        [&](const auto& O, const auto&) { return AI->AiAreaSafe(O, Foe); }, Accept, Ignore);
    TestTrue(TEXT("native area option selected with nearby ally"), Choice.valid && Choice.option.type == 2);
    TestEqual(TEXT("selection consumes no board randomness"), Board->Rng.state, BeforeRng);
    AI->OrderCast(TEXT("fireball"), Foe, Foe->GetActorLocation());
    TestTrue(TEXT("real native area cast order starts"), AI->IsCasting() && AI->CastOrders == 1);

    auto Spells = UEISpellSubsystem::Get(World);
    if (!TestNotNull(TEXT("native spell subsystem"), Spells)) return false;
    auto Spell = ei::spells::parse(*Data->Game().db, "fireball");
    if (!TestTrue(TEXT("original fireball prototype"), Spell.proto != nullptr)) return false;
    Spell.effect = 10; Spell.radius = 3; Spell.duration = 1; Spell.filter = 0;
    Foe->HP = 100;
    Spells->AreaHit(Caster, Spell, Foe->GetActorLocation());
    TestTrue(TEXT("real hostile area HP damage"), Foe->HP < 100);
    TestEqual(TEXT("allied frontline HP protected"), Ally->HP, 100.f);
    TestEqual(TEXT("adjacent board HP protected"), Foreign->HP, 100.f);
    Caster->SetActorLocation(FVector(900,0,200)); Foe->HP = 100;
    Spells->AreaHit(Caster, Spell, Foe->GetActorLocation(), FVector2D::ZeroVector, true);
    TestTrue(TEXT("lasting owner-only hostile area HP damage"), Foe->HP < 100);
    TestEqual(TEXT("caster HP protected inside area"), Caster->HP, 100.f);
    TestEqual(TEXT("owner-only allied HP protected"), Ally->HP, 100.f);
    TestEqual(TEXT("owner-only adjacent-board HP protected"), Foreign->HP, 100.f);

    // The fighter's own decision (AiChoose): what it does with these attack and support spells beside its weapon.
    // The board's own map, flat, with its two sides as enemies (AEIArenaGameMode::BuildBoard).
    {
        auto* FlatMap = World->SpawnActor<AEIMapActor>();
        ei::Bytes Header(38, 0);
        const auto Put = [&Header](int32 Offset, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[size_t(Offset + I)] = uint8(Value >> (I * 8)); };
        Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
        auto Flat = ei::arena::courtyardHeader(std::move(Header), false);
        if (!TestTrue(TEXT("the board's flat map"), FlatMap && Flat)) return false;
        FlatMap->InitializeQueryFixture(std::move(Flat), {}, {});
        FlatMap->SetRelation(1, 2, 2); FlatMap->SetRelation(2, 1, 2);
        Board->Map = FlatMap;
    }
    Caster->SetActorLocation(FVector(1000,-1500,200));
    Durable->SetActorLocation(FVector(1300,-1500,200));
    Foe->SetActorLocation(FVector(2000,-1500,200));
    Ally->SetActorLocation(FVector(1200,-1400,200));
    for (auto U : {Caster, Durable, Foe, Ally}) { U->HP = 100; U->Buffs.clear(); U->Stats.ProtoSpells.Reset(); U->Stats.DamageTypes.Reset(); }
    Caster->Stats.DamageMax = 10;
    AI->Noticed.Reset(); AI->Noticed.Add(Durable); AI->Noticed.Add(Foe);
    if (!TestTrue(TEXT("two enemies within the bow's range"), AI->IsHostile(Durable) && AI->IsHostile(Foe))) return false;
    auto Spelled = [&](int32 Type, const char* Slot, int32 Damage) {
        ei::aiopts::Option O; O.type = Type; O.slot = O.key = Slot; O.range = 12; O.v[3] = Damage; return O;
    };
    auto Decide = [&](const std::vector<ei::aiopts::Option>& Attacks, const std::vector<ei::aiopts::Option>& Support) -> FString {
        AI->State = AEIUnitAI::EState::Idle; AI->bAiCast = false; AI->CastTarget.Reset(); AI->Target.Reset(); AI->AiIgnored.Reset();
        AI->ResetAiOptions(); AI->HasAiSpells();  // the weapon alone, for this unit
        AI->AiOpts.a.insert(AI->AiOpts.a.end(), Attacks.begin(), Attacks.end());
        AI->AiOpts.b = Support;
        if (!AI->AiChoose(AEIUnitAI::EAiFrom::Fight)) return TEXT("nothing");
        return AI->State == AEIUnitAI::EState::Casting ? AI->CastSpell : FString(TEXT("weapon"));
    };
    for (const char* Code : {"lightning", "fireball", "infravision", "prot_fire", "healing"})
        if (!TestTrue(*FString::Printf(TEXT("stock spell %s"), UTF8_TO_TCHAR(Code)), ei::spells::parse(*Data->Game().db, Code).proto != nullptr)) return false;

    // AUD-b8d7909: a fighter that cannot cast uses its weapon. Before, the refused bolt stayed its best choice on every
    // decision and it did nothing.
    const auto Bolt = Spelled(1, "lightning", 30);
    TestEqual(TEXT("a fighter that can cast prefers its bolt"), Decide({Bolt}, {}), FString(TEXT("lightning")));
    ei::spells::Buff Feeble; Feeble.ticks = 100; Feeble.noCast = true;
    Caster->AddBuff("feeblemind", Feeble);
    if (!TestTrue(TEXT("the fighter is feebleminded"), Caster->CannotCast())) return false;
    const int32 Refused = AI->CastRefusals;
    TestEqual(TEXT("a feebleminded one takes its weapon (before: nothing)"), Decide({Bolt}, {}), FString(TEXT("weapon")));
    TestEqual(TEXT("and orders no cast to be refused"), AI->CastRefusals, Refused);
    Caster->Buffs.clear();

    // AUD-7dde3af: the Trials priorities of walls, sight, protections and light wounds. Before, the campaign's.
    auto Wall = Spelled(3, "fireball", 20); Wall.radius = 1; Wall.dur = 80;
    TestEqual(TEXT("a weak wall does not beat the bolt (before: its whole life was counted)"), Decide({Bolt, Wall}, {}), FString(TEXT("lightning")));
    const auto Infravision = Spelled(6, "infravision", 0), Protection = Spelled(5, "prot_fire", 0), Heal = Spelled(7, "healing", 0);
    TestEqual(TEXT("no night sight in an open fight (before: cast first)"), Decide({}, {Infravision}), FString(TEXT("weapon")));
    TestEqual(TEXT("no fire protection when no opponent deals fire (before: cast first)"), Decide({}, {Protection}), FString(TEXT("weapon")));
    Foe->Stats.DamageTypes.Init(0.f, 7); Foe->Stats.DamageTypes[3] = 1;
    TestEqual(TEXT("it is cast against one that does"), Decide({}, {Protection}), FString(TEXT("prot_fire")));
    Foe->Stats.DamageTypes.Reset();
    Caster->HP = 75;
    TestEqual(TEXT("a light wound of its own is left (before: healed)"), Decide({}, {Heal}), FString(TEXT("weapon")));
    Caster->HP = 40;
    TestEqual(TEXT("a deep one is healed"), Decide({}, {Heal}), FString(TEXT("healing")));
    Caster->HP = 100; Ally->HP = 75;
    TestEqual(TEXT("and an ally's light one"), Decide({}, {Heal}), FString(TEXT("healing")));

    // AUD-ef4aaeb: a spell's sound lies on the ground of the board it is cast on. Before, the first board's map gave
    // the height wherever the spell was, so on another board the sound ended above or under its point.
    const auto BoardMap = [&](int32 Player, double Z) -> AEIMapActor*
    {
        const auto Corner = ei::arena::boardOrigin(Player);
        auto Placed = World->SpawnActor<AEIMapActor>(FVector(Corner.x * 100, -Corner.y * 100, Z), FRotator::ZeroRotator, Spawn);
        if (!Placed) return nullptr;
        Placed->bArenaCoordinates = true;
        ei::Bytes Header(38, 0);
        const auto Put = [&Header](int32 At, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
        Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
        auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
        if (!Terrain) return nullptr;
        std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
        std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
        Placed->InitializeQueryFixture(std::move(Terrain), ei::Mob(), {});
        Mode->ArenaMaps.Add(Placed);
        return Placed;
    };
    AEIMapActor* Home = BoardMap(0, 0.0);
    AEIMapActor* Away = BoardMap(1, 300.0);  // a board whose ground lies 3 m higher
    if (!TestTrue(TEXT("two boards' maps"), Home && Away)) return false;
    const auto Ball = ei::spells::parse(*Data->Game().db, "fireball");
    if (!TestTrue(TEXT("stock fireball"), Ball.proto != nullptr)) return false;
    for (const int32 Player : {0, 1})
    {
        const auto Middle = ei::arena::boardWorld(Player, {32, 32});
        const FVector Spot(Middle.x * 100, -Middle.y * 100, 150.0);
        Spells->SoundsLater.Reset();
        Spells->CastSound(Caster, Ball, nullptr, Spot);
        if (!TestTrue(FString::Printf(TEXT("board %d: the fireball's end is due"), Player), Spells->SoundsLater.Num() == 1)) return false;
        TestEqual(FString::Printf(TEXT("board %d: it sounds on that board's ground%s"), Player, Player == 1 ? TEXT(" (before: at the first board's height, 0)") : TEXT("")),
            Spells->SoundsLater[0].At.Z, Player == 1 ? 300.0 : 0.0, 1.0);
    }
    Spells->SoundsLater.Reset();
    return !HasAnyErrors();
}
#endif
