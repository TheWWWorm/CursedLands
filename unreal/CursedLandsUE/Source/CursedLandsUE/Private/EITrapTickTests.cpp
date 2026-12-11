#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIFormats_traps.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EITraps.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Port audits AUD-8cbb717 and AUD-4c1936a: the trap tick did not check that its object still existed, so a trap a
// script removed kept casting; and it read the units' life once per logic tick, so a trap due after another that had
// just killed the only target cast at the corpse and spent its cooldown. traps.gd checks world.objects and reads
// u.dead for each trap.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITrapTickLiveTargetsTest, "CursedLands.Campaign.Traps.LiveTargetsAndPresence",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITrapTickLiveTargetsTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	UEITrapSubsystem* Traps = UEITrapSubsystem::Get(World);
	if (!TestTrue(TEXT("map and traps"), Map && Traps)) return false;
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), {}, {});

	const FTransform At(FVector(1000.0, -1000.0, 100.0));
	AEIUnit* Target = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("target"), Target)) return false;
	Target->AutoPossessAI = EAutoPossessAI::Disabled;
	Target->FinishSpawning(At);
	Target->Side = 1;
	Target->Body.empty = true;
	Target->Stats.MaxHP = Target->HP = 10.0f;

	const auto MakeTrap = [](uint32 Nid)
	{
		UEITrapSubsystem::FTrap F;
		F.T.nid = Nid;
		F.T.spell = "ei_test_trap_spell";
		F.T.mask = 1u << 1;
		F.T.areas = {{10.0f, 10.0f, 5.0f}};
		F.T.interval = 15;
		F.T.timer = 0;
		F.bAwake = true;
		return F;
	};
	Traps->Traps = {MakeTrap(900), MakeTrap(901)};
	// The first trap's cast kills the target outright (an instant spell); every cast is counted.
	bool bKills = false;
	Traps->TestFire = [&](UEITrapSubsystem::FTrap& F, const std::vector<int64_t>& Ids)
	{
		Traps->Casts += int32(Ids.size());
		if (bKills) Target->bDead = true;
		ei::traps::fired(F.T);
	};

	// Both due: both cast at the living target.
	Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("two due traps cast at a living target"), Traps->Casts, 2);

	// Both due again; the first trap's cast kills the only target: the second sees the corpse and keeps its timer.
	Traps->Traps[0].T.timer = 0;
	Traps->Traps[1].T.timer = 0;
	bKills = true;
	const int32 Before = Traps->Casts;
	Traps->TickAuthority(ei::play::LogicTick);
	bKills = false;
	TestEqual(TEXT("only the first trap casts"), Traps->Casts, Before + 1);
	TestEqual(TEXT("the second trap keeps its timer for the next entrant"), Traps->Traps[1].T.timer, 0);

	// A removed trap object: silent; its neighbour still fires.
	Target->bDead = false;
	ei::navheight::ObjectChange Gone;
	Gone.nid = 900;
	Gone.removed = true;
	if (!TestTrue(TEXT("the removal is recorded"), Map->RestoreQuerySceneChanges({Gone}))) return false;
	Traps->Traps[0].T.timer = 0;
	Traps->Traps[1].T.timer = 0;
	const int32 Mid = Traps->Casts;
	Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("only the remaining trap casts"), Traps->Casts, Mid + 1);
	TestEqual(TEXT("the removed trap's timer did not run"), Traps->Traps[0].T.timer, 0);

	// Port audit AUD-9d8bb51: the trap reads the unit's logic position (unit.gd pos), not the actor drawn a tick
	// behind it. A target whose grid spot is inside the area but whose drawn actor is still outside is hit; the reverse
	// is not.
	const auto Place = [&](const FVector& Drawn, const FVector& Logic)
	{
		Target->SetActorLocation(Drawn, false, nullptr, ETeleportType::TeleportPhysics);
		Target->SetLogicSpot(Logic);
		Target->NoteLogicDrawn(Target->GetActorLocation());
		Traps->Traps[1].T.timer = 0;
	};
	const FVector InArea(1000.0, -1000.0, 100.0), OutOfArea(2000.0, -1000.0, 100.0);
	Place(OutOfArea, InArea);
	const int32 Entering = Traps->Casts;
	Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("a target whose logic spot entered the area is hit before its actor is drawn there"), Traps->Casts, Entering + 1);
	Place(InArea, OutOfArea);
	const int32 Leaving = Traps->Casts;
	Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("a target whose logic spot left the area is not hit where it is still drawn"), Traps->Casts, Leaving);

	// AUD-af178f2: with the campaign's spells at hand, a trap whose spell is none of them casts nothing and is not spent.
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("open campaign data"), Game)) return false;
	World->SetGameInstance(Game);
	Place(InArea, InArea);
	Traps->TestFire = nullptr;
	Traps->Traps = {MakeTrap(950)};
	Traps->Traps[0].T.spell = "no_such_spell";
	const int32 Unknown = Traps->Casts;
	Traps->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("an unknown spell is no cast (before: counted)"), Traps->Casts, Unknown);
	TestEqual(TEXT("and its trap is ready still (before: 15 ticks spent)"), Traps->Traps[0].T.timer, 0);
	return !HasAnyErrors();
}
#endif
