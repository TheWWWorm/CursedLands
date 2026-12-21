#if WITH_DEV_AUTOMATION_TESTS
// GH-303: an enemy mage on the far side of a wall with a closed gate struck the hero with lightning. The AI's cast
// path tested only the range, and a single-target lightning goes straight to its effect, so a known target was hit
// through any wall. The original's CanActFrom (rebuild combat/combat_sight.cpp 124-189) refuses a traced spell
// without the AI map's line of sight; an NPC now walks at its target until it sees it.
#include "EIFormats_fog.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIHostilitySubsystem.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Navigation/PathFollowingComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICastSightTest, "CursedLands.Campaign.Combat.NpcCastNeedsSight",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICastSightTest::RunTest(const FString& Parameters)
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
	if (!TestTrue(TEXT("open native base campaign database"), Game && Db)) return false;
	const auto Lightning = ei::spells::parse(*Db, "lightning");
	if (!TestTrue(TEXT("stock lightning is a traced, direct spell reaching 8 m"),
		Lightning.proto && ei::spells::directCast(Lightning) && ei::Database::number(*Lightning.proto, "require_trace", 0.0) != 0.0
		&& Lightning.range > 8.5)) return false;

	// A lever 4 x 4 m around (16, 16): 0.25 m high open, 6 m closed (a gate).
	auto Shape = std::make_shared<ei::FigModel>();
	auto& Part = Shape->parts.emplace_back();
	Part.name = "body";
	Part.hasFig = true;
	Part.fig.n = 8;
	Part.fig.data.resize(40 + 8 * 40);
	Part.bone.resize(24, 0);
	float Bounds[80]{};
	for (int32 I = 0; I < 8; ++I)
	{
		Bounds[24 + I * 3] = Bounds[25 + I * 3] = -2.0f;
		Bounds[48 + I * 3] = Bounds[49 + I * 3] = 2.0f;
		Bounds[50 + I * 3] = (I & 2) ? 6.0f : 0.25f;
	}
	FMemory::Memcpy(Part.fig.data.data() + 40, Bounds, sizeof(Bounds));
	ei::MobObject Gate;
	Gate.kind = "LEVER";
	Gate.templ = "nav_test";
	Gate.nid = 10;
	Gate.position = {16, 16, 0};
	ei::nav::CellSource Ground;
	Ground.quadsX = Ground.quadsY = 32;
	Ground.vertexWidth = 33;
	Ground.maxAltitude = 51.1;
	Ground.heights.assign(33 * 33, 0.0f);
	Ground.costOf.fill(2);
	Ground.ground.assign(32 * 32, 0);

	const auto Run = [&](bool bClosed, bool bPlayerCaster, bool bSupport = false)
	{
		const FString Label = FString::Printf(TEXT("%s, %s gate"), bPlayerCaster ? TEXT("party caster") : TEXT("NPC caster"),
			bClosed ? TEXT("closed") : TEXT("open"));
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
		auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!TestNotNull(TEXT("isolated world"), World)) return;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(Game);
		World->InitializeActorsForPlay(FURL());
		ON_SCOPE_EXIT
		{
			World->EndPlay(EEndPlayReason::Quit);
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		};
		auto* Nav = UEIGridNav::Get(World);
		auto* Spells = UEISpellSubsystem::Get(World);
		if (!TestTrue(TEXT("native grid and spell service"), Nav && Spells)) return;
		Nav->AppliesCache = 1;
		Nav->Grid = MakeUnique<ei::nav::Grid>();
		Nav->bPrepared = true;
		if (!TestTrue(TEXT("the gate in the production grid"), Nav->Grid->build(Ground, {{Gate, Shape}}, 1))) return;
		const auto Spawn = [&](double X, bool bPlayer, bool bController) -> AEIUnit*
		{
			const FTransform At(FVector(X, -1625, 90));
			auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr,
				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!Unit) return nullptr;
			Unit->AutoPossessAI = EAutoPossessAI::Disabled;
			Unit->FinishSpawning(At);
			Unit->SetActorEnableCollision(false);
			Unit->SetActorTickEnabled(false);
			Unit->bPlayerUnit = bPlayer;
			Unit->bAggressive = false;
			Unit->Side = 0;
			Unit->Body.empty = true;
			Unit->Stats.MaxHP = Unit->HP = 100.0f;
			Unit->Stats.MaxMana = Unit->Mana = 200.0f;
			Unit->Stats.Intel = 25.0f;
			Unit->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
			if (bController)
			{
				auto* AI = World->SpawnActor<AEIUnitAI>();
				if (!AI) return nullptr;
				AI->SetActorTickEnabled(false);
				AI->Possess(Unit);
			}
			Nav->AddUnit(Unit);
			return Unit;
		};
		// Caster at x 12.25, its foe at x 20.25: 8 m apart, the gate (x 14..18) between them.
		auto* Caster = Spawn(1225.0, bPlayerCaster, true);
		auto* Foe = Spawn(2025.0, !bPlayerCaster, false);
		auto* AI = Caster ? Cast<AEIUnitAI>(Caster->GetController()) : nullptr;
		if (!TestTrue(Label + TEXT(": caster, foe and controller"), AI && Foe)) return;
		Foe->SetSide(3);
		if (bSupport)
		{
			// GH-368. The zone7 shaman's Strength reaches 10 m. Its recipient 12 m away
			// is a friend. Spotting a hostile must change gait on this very same path.
			auto* Friend = Spawn(2425.0, false, false);
			auto* Hostility = UEIHostilitySubsystem::Get(World);
			if (!TestTrue(TEXT("friendly recipient and hostility net"), Friend && Hostility &&
				Caster->RelationToSide(Friend->Side) == 0)) return;
			if (Caster->HostilityId < 0) Hostility->Register(Caster);
			Hostility->RestoreMask(Caster, {Foe->Side});
			if (!TestTrue(TEXT("candidate really is hostile"), AI->IsHostile(Foe))) return;
			Caster->bRunning = true; // do not inherit a previous run
			AI->OrderCast(TEXT("strength{d2}"), Friend, Friend->GetActorLocation());
			AI->bAiCast = true;
			AI->AiCastFrom = AEIUnitAI::EAiFrom::Calm;
			TestFalse(TEXT("no enemy noticed yet"), AI->HasNoticedHostile());
			AI->CastTick(ei::play::LogicTick);
			TestFalse(TEXT("walk to the ally while calm"), Caster->bRunning);
			TestTrue(TEXT("approaching the ally"), AI->IsCasting() && AI->ActTarget() == Friend &&
				AI->GetMoveStatus() == EPathFollowingStatus::Moving);
			AI->NoticeThreat(Foe);
			TestTrue(TEXT("a real hostile was noticed"), AI->HasNoticedHostile());
			AI->CastTick(ei::play::LogicTick);
			TestTrue(TEXT("run after noticing the hostile"), Caster->bRunning);
			TestTrue(TEXT("keep the order and path"), AI->IsCasting() && AI->ActTarget() == Friend &&
				AI->GetMoveStatus() == EPathFollowingStatus::Moving && AI->CastOrders == 1 && AI->CastsStarted == 0);
			return;
		}
		if (bClosed) Nav->ObjectMorph(Gate.nid, 1.0f);
		TestEqual(Label + TEXT(": nobody stands in the gate"), Nav->Displaced, 0);
		const bool bClear = AI->CastSightClear(TEXT("lightning"), Foe, Foe->GetActorLocation());
		TestEqual(Label + TEXT(": the line of sight"), bClear, !bClosed);
		AI->OrderCast(TEXT("lightning"), Foe, Foe->GetActorLocation());
		if (!TestTrue(Label + TEXT(": cast order admitted"), AI->IsCasting() && AI->ActTarget() == Foe)) return;
		if (!bPlayerCaster)
		{
			AI->bAiCast = true;  // AiChoose's accepted cast
			AI->AiCastFrom = AEIUnitAI::EAiFrom::Calm;
		}
		AI->CastTick(ei::play::LogicTick);
		const bool bHeld = bClosed && !bPlayerCaster;
		// Before: the NPC fired through the closed gate (CastsStarted 1).
		TestEqual(Label + TEXT(": casts started"), AI->CastsStarted, bHeld ? 0 : 1);
		TestEqual(Label + TEXT(": held for sight"), AI->SightBlockedCasts, bHeld ? 1 : 0);
		if (bHeld)
		{
			TestTrue(Label + TEXT(": walks at the foe (or gives the order up with no way)"),
				AI->GetMoveStatus() == EPathFollowingStatus::Moving || AI->CastNoPath == 1);
			for (int32 I = 0; I < 40; ++I) Spells->Tick(ei::play::LogicTick);
			TestEqual(Label + TEXT(": nothing reaches the foe"), Foe->HP, 100.0f);
		}
		if (bHeld && AI->bAiCast && AI->CastTarget.Get() == Foe)
		{
			// PAR-dcb1ae8: the same walk finding no way. _fail_order leaves the foe out for 15 ticks (before: the
			// target was reset first, so AiCastDone had nothing to ignore and the next choice took the same foe).
			const int32 NoPathBefore = AI->CastNoPath;
			AI->CastFoundNoWay();
			TestEqual(Label + TEXT(": no way there"), AI->CastNoPath, NoPathBefore + 1);
			TestFalse(Label + TEXT(": the AI cast is over"), AI->bAiCast);
			TestTrue(Label + TEXT(": the foe is left out for 15 ticks"), AI->IsAiIgnored(Foe));
			TestFalse(Label + TEXT(": the cast's target is cleared"), AI->CastTarget.IsValid());
		}
		else if (bHeld)
		{
			AddError(Label + TEXT(": the held AI cast keeps its foe while it walks"));
		}
	};
	Run(false, false, true);
	Run(false, false);
	Run(true, false);
	Run(true, true);  // the party's own cast is not under the AI's CanActFrom here (GH-303 is the NPC's)

	// GPA-ai-6 (54d140 / _fail_order NO_WAY_TO_ATTACK): an attack on a foe no path reaches ends, and that foe is left
	// out for 20 ticks. Before, the order stood and the unit asked for the same path for ever.
	const auto Attack = [&](bool bCliff)
	{
		const FString Label = bCliff ? TEXT("a foe behind a cliff") : TEXT("a foe on open ground");
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
		auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!TestNotNull(TEXT("isolated world"), World)) return;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(Game);
		World->InitializeActorsForPlay(FURL());
		ON_SCOPE_EXIT
		{
			World->EndPlay(EEndPlayReason::Quit);
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		};
		auto* Nav = UEIGridNav::Get(World);
		if (!TestNotNull(TEXT("native grid"), Nav)) return;
		// The land from x 16 on lies 40 m higher along the whole map.
		ei::nav::CellSource Land = Ground;
		if (bCliff)
			for (int32 Y = 0; Y <= 32; ++Y)
				for (int32 X = 16; X <= 32; ++X) Land.heights[size_t(Y) * 33 + X] = 40.0f;
		Nav->AppliesCache = 1;
		Nav->Grid = MakeUnique<ei::nav::Grid>();
		Nav->bPrepared = true;
		if (!TestTrue(TEXT("the land in the production grid"), Nav->Grid->build(Land, {}, 1))) return;
		const auto Spawn = [&](double X, int32 Side) -> AEIUnit*
		{
			const FTransform At(FVector(X, -1625, 90));
			auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr,
				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!Unit) return nullptr;
			Unit->AutoPossessAI = EAutoPossessAI::Disabled;
			Unit->FinishSpawning(At);
			Unit->SetActorEnableCollision(false);
			Unit->SetActorTickEnabled(false);
			Unit->Body.empty = true;
			Unit->Stats.MaxHP = Unit->HP = 100.0f;
			Unit->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
			auto* AI = World->SpawnActor<AEIUnitAI>();
			if (!AI) return nullptr;
			AI->SetActorTickEnabled(false);
			AI->Possess(Unit);
			Unit->SetSide(Side);
			Nav->AddUnit(Unit);
			return Unit;
		};
		auto* Fighter = Spawn(1225.0, 0);
		auto* Foe = Spawn(2025.0, 3);
		auto* AI = Fighter ? Cast<AEIUnitAI>(Fighter->GetController()) : nullptr;
		if (!TestTrue(Label + TEXT(": fighter, foe and controller"), AI && Foe)) return;
		AI->OrderAttack(Foe);
		if (!TestTrue(Label + TEXT(": the attack is ordered"), AI->State == AEIUnitAI::EState::Fighting && AI->Target.Get() == Foe)) return;
		const float Reach = AI->Reach(Foe);
		if (!TestTrue(Label + TEXT(": it is out of the weapon's reach"), Reach < 700.0f)) return;
		AI->Approach(Foe, 800.0f, Reach, false);
		TestEqual(Label + TEXT(": the order ends for want of a way"), AI->AttackWaysFailed, bCliff ? 1 : 0);
		TestEqual(Label + TEXT(": the failure is kept for the order's readers"), AI->OrderFailed(), bCliff);
		TestEqual(Label + TEXT(": the attack goes on"), AI->State == AEIUnitAI::EState::Fighting && AI->Target.Get() == Foe, !bCliff);
		TestEqual(Label + TEXT(": the foe is left out of the next choices"), AI->IsAiIgnored(Foe), bCliff);
		if (bCliff)
		{
			const int32* Until = AI->AiIgnored.Find(Foe);
			TestEqual(Label + TEXT(": for 20 ticks"), Until ? *Until - AI->LogicTick() : 0, 21);
		}
		else TestTrue(Label + TEXT(": the fighter is on its way"), AI->LastMoveResult == int32(EPathFollowingRequestResult::RequestSuccessful));
	};
	Attack(false);
	Attack(true);

	// GPA-movement-6: each size class has its own closures, so a big creature finds no way through a gap a person walks
	// through. Before, every unit used one agent's mesh and a troll went through a 0.9 m corridor.
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
		auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!TestNotNull(TEXT("isolated world"), World)) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(Game);
		World->InitializeActorsForPlay(FURL());
		ON_SCOPE_EXIT
		{
			World->EndPlay(EEndPlayReason::Quit);
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		};
		auto* Nav = UEIGridNav::Get(World);
		auto* Data = UEIGameDataSubsystem::Get(World);
		if (!TestTrue(TEXT("native grid and data"), Nav && Data)) return false;
		// Impassable ground along x 16, but for a 2 m gap round y 16.
		ei::nav::CellSource Land = Ground;
		Land.costOf[5] = 100;
		for (int32 Y = 0; Y < 32; ++Y)
			if (Y != 15 && Y != 16) Land.ground[size_t(Y) * 32 + 16] = 5;
		Nav->AppliesCache = 1;
		Nav->Grid = MakeUnique<ei::nav::Grid>();
		Nav->bPrepared = true;
		if (!TestTrue(TEXT("the gap in the production grid"), Nav->Grid->build(Land, {}, 1))) return false;
		const auto Body = [&](const FString& Prototype) -> AEIUnit*
		{
			const FEIUnitStats Stats = Data->UnitStats(Prototype);
			const FTransform At(FVector(1225, -1625, 90));
			auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr,
				ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!Unit) return nullptr;
			Unit->AutoPossessAI = EAutoPossessAI::Disabled;
			Unit->FinishSpawning(At);
			Unit->SetActorTickEnabled(false);
			Unit->Prototype = Prototype;
			Unit->ApplyStats(Stats);
			FEIUnitSpawn Look;
			Look.Prototype = Prototype;
			Look.Template = Stats.Figure;
			Look.Complexion = Stats.Complexion;
			if (Stats.bFound && !Stats.Figure.IsEmpty() && Unit->SetupGear(Look)) return Unit;
			Unit->Destroy();
			return nullptr;
		};
		AEIUnit* Person = Body(TEXT("Human Hero"));
		AEIUnit* Big = nullptr;
		for (const bool bNamed : {true, false})  // the likely ones first
		for (const ei::DbRow& Row : Db->table("monster_prototypes"))
		{
			if (Big) break;
			const FString Name = UTF8_TO_TCHAR(ei::Database::text(Row, "name").c_str());
			if (bNamed && !Name.Contains(TEXT("troll")) && !Name.Contains(TEXT("ogre"))) continue;
			Big = Body(Name);
			if (Big && Big->MoveClass() >= 5) break;
			if (Big) Big->Destroy();
			Big = nullptr;
		}
		if (!TestTrue(TEXT("a person and a big creature"), Person && Big && Person->MoveClass() >= 1 && Person->MoveClass() < 5)) return false;
		AddInfo(FString::Printf(TEXT("%s: class %d; the person: class %d"), *Big->Prototype, Big->MoveClass(), Person->MoveClass()));
		const auto Beyond = [&](const AEIUnit* Unit)
		{
			EINavQuery::FPath Path;
			return Nav->QueryPath(Unit, Unit->GetActorLocation(), FVector(2025, -1625, 90), EINavQuery::FPathOptions(), Path) && Path.End.X > 1700.0;
		};
		TestTrue(TEXT("the person's way leads through the gap"), Beyond(Person));
		TestFalse(TEXT("the big creature has none (before: it walked through)"), Beyond(Big));
	}
	return !HasAnyErrors();
}

// PAR-93ec8fc: CanActFrom's OutOfSightRange. A non-player unit attacks no target beyond 1.05 x its current sight range
// (max(sight x night/weather factor, life sense)); it closes in instead (AttackSightClear false: FightTick approaches).
// Before, the port tested only the grid's sight ray, so an AI archer whose bow outranged its sight shot from beyond it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAttackSightRangeTest, "CursedLands.Campaign.Combat.NpcAttackSightRange",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAttackSightRangeTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (Context.World() && Context.World()->GetGameInstance()) {Game = Context.World()->GetGameInstance();break;}
	if (!TestNotNull(TEXT("native game instance"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIUnit* Archer = World->SpawnActor<AEIUnit>(FVector(0, 0, 0), FRotator::ZeroRotator, Spawn);
	AEIUnit* Target = World->SpawnActor<AEIUnit>(FVector(0, 0, 0), FRotator::ZeroRotator, Spawn);
	if (Archer && !Archer->GetController()) Archer->SpawnDefaultController();
	const AEIUnitAI* AI = Archer ? Cast<AEIUnitAI>(Archer->GetController()) : nullptr;
	if (!TestTrue(TEXT("an archer with its AI and a target"), AI && Target)) return false;
	Archer->Stats.Sight = 1000.0f;  // 10 m
	Archer->Stats.LifeSense = 0.0f;
	const float RangeM = ei::fog::range(Archer->SightCm() / 100.0f, Archer->SightFactor(), Archer->LifeSense());
	if (!TestTrue(TEXT("a current sight range"), RangeM > 1.0f)) return false;
	const auto At = [&](float Meters) { Target->SetActorLocation(FVector(Meters * 100.0f, 0, 0)); };
	At(RangeM * 1.04f);
	TestTrue(TEXT("an NPC attacks within 1.05 x its sight range"), AI->AttackSightClear(Target));
	At(RangeM * 1.1f);
	TestFalse(TEXT("an NPC does not attack beyond it (before: it did)"), AI->AttackSightClear(Target));
	Archer->bPlayerUnit = true;
	TestTrue(TEXT("a party unit is not held by it"), AI->AttackSightClear(Target));
	return !HasAnyErrors();
}
#endif
