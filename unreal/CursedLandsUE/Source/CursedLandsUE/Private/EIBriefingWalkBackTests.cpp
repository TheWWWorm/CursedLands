#if WITH_DEV_AUTOMATION_TESTS
// CL-654: a briefing's walk back (the third actor or a #cage partner, game.exe 608410 / LiA53bd80) goes through the
// ordinary AI move setter (608990, LiA539810; briefings.gd _stage sets ai_state 1), so a script's SleepUntilIdle waits
// for it. The port ordered a bare move, which SleepUntilIdle did not see: in Lost in Astral's cz1h, brief_5's handler
// ran in the base zone's five-tick flush (ACC-2823a03) while merc2 still walked back, sent it to the door from the
// wrong spot, and its walk missed the 0.3 m check that leads to gz1d2. Here a trigger shaped like cz1h's VCheck#0#1
// waits for the walking unit: it must not pass in the flush, and the unit counts as busy for SleepUntilIdle.
#include "EIBriefings.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBriefingWalkBackTest, "CursedLands.Campaign.Talk.WalkBackKeepsUnitBusy",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIBriefingWalkBackTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (Context.World() && Context.World()->GetGameInstance())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("a game instance"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	World->InitializeActorsForPlay(FURL());
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	UEIGridNav* Nav = UEIGridNav::Get(World);
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	UEIScriptSubsystem* Script = World->GetSubsystem<UEIScriptSubsystem>();
	UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(World);
	UEIDaylightSubsystem* Daylight = UEIDaylightSubsystem::Get(World);
	if (!TestTrue(TEXT("grid, map, script, briefings and daylight"), Nav && Map && Script && Briefings && Daylight)) return false;
	Daylight->Zone.type = "brief";  // a base zone: Complete runs five script ticks at once

	ei::nav::CellSource Ground;
	Ground.quadsX = 96;
	Ground.quadsY = 32;
	Ground.vertexWidth = 97;
	Ground.maxAltitude = 51.1;
	Ground.heights.assign(97 * 33, 0.0f);
	Ground.costOf.fill(2);
	Ground.ground.assign(96 * 32, 0);
	Nav->AppliesCache = 1;
	Nav->Grid = MakeUnique<ei::nav::Grid>();
	Nav->bPrepared = true;
	if (!TestTrue(TEXT("an open grid"), Nav->Grid->build(Ground, {}, 1))) return false;

	ei::Bytes Header(38, 0);
	auto Put = [&Header](int At, uint32 Value)
	{
		for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestNotNull(TEXT("terrain"), Terrain.get())) return false;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	ei::Mob Mob;
	Mob.scriptText = "GlobalVars ( NULL : object ) "
		"DeclareScript Done ( this : object ) "
		"Script Done ( if ( IsEqual( GSGetVar( 0, \"b.elder.brief\" ), 2 ) ) then ( KillScript() "
		"SleepUntilIdle( GetObject( 101 ) ) GSSetVar( 0, \"handled\", 1 ) ) ) "
		"WorldScript ( Done( NULL ) )";
	Map->InitializeQueryFixture(std::move(Terrain), Mob, {});

	const FTransform At(FVector(1025.0, -1625.0, 90.0));
	AEIUnit* Walker = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("the walking actor"), Walker)) return false;
	Walker->AutoPossessAI = EAutoPossessAI::Disabled;
	Walker->FinishSpawning(At);
	Walker->SetActorEnableCollision(false);
	Walker->SetActorTickEnabled(false);
	Walker->bAggressive = false;
	Walker->Side = 0;
	Walker->Body.empty = true;
	Walker->Stats.MaxHP = Walker->HP = 100.0f;
	Walker->Stats.RaceWalk = 1.2f;
	Walker->Stats.TuningMove = 1.0f;
	Walker->ScriptId = 101;
	Walker->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestNotNull(TEXT("its AI"), AI)) return false;
	AI->SetActorTickEnabled(false);
	AI->Possess(Walker);
	Nav->AddUnit(Walker);

	if (!TestTrue(TEXT("the script runs"), Script->Start(Map, {Walker}, {}))) return false;
	Script->TickAuthority(0.06f);  // started
	TestFalse(TEXT("before the briefing the actor is idle for SleepUntilIdle"), Script->IsScriptBusy(Walker));

	// The conversation's third actor walks back 10 m when it closes.
	Briefings->Returns.Add({Walker, FVector(2025.0, -1625.0, 0.0), 0.0f});
	Briefings->Complete(TEXT("b.elder.brief"));
	TestEqual(TEXT("the briefing's variable"), Script->Var("b.elder.brief"), 2.0f);
	TestEqual(TEXT("five ticks at once"), Script->FlushedTicks, 5);
	TestTrue(TEXT("the walk back is an ordinary AI move order"), AI->IsOrdered());
	TestTrue(TEXT("the walking actor is busy for SleepUntilIdle (before: idle at once)"), Script->IsScriptBusy(Walker));
	TestEqual(TEXT("the trigger's SleepUntilIdle holds through the flush (before: passed at once)"), Script->Var("handled"), 0.0f);
	return !HasAnyErrors();
}
#endif
