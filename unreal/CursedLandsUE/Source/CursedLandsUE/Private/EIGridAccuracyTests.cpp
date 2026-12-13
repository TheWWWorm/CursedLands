#if WITH_DEV_AUTOMATION_TESTS
#include "EIHostilitySubsystem.h"
#include "EIFormats_arena_terrain.h"
#include <cmath>
#include "EIFormats_nav.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include <limits>

// A flat 64 x 64 m campaign map. Bands: x in [10 k, 10 k + 10) is under water of BandDepths[k] metres (k < BandDepths.Num()), the rest is dry.
struct FEIGridAccWorld
{
	UWorld* World = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	AEIPlayGameMode* Mode = nullptr;
	AEIMapActor* Map = nullptr;
	UEIGridNav* Nav = nullptr;
	FEIUnitStats Look;
	~FEIGridAccWorld()
	{
		if (World) { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); }
	}
	bool Init(FAutomationTestBase& T, const TArray<float>& BandDepths, uint16 Sample = 0)
	{
		UGameInstance* Game = nullptr;
		if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen()) { Game = Context.World()->GetGameInstance(); Data = Open; break; }
		if (!T.TestTrue(TEXT("game instance with open campaign data"), Game && Data)) return false;
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
		World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!T.TestNotNull(TEXT("isolated campaign world"), World)) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(Game);
		const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
		if (!T.TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
		World->InitializeActorsForPlay(URL);
		Mode = World->GetAuthGameMode<AEIPlayGameMode>();
		Map = World->SpawnActor<AEIMapActor>();
		Nav = UEIGridNav::Get(World);
		if (!T.TestTrue(TEXT("mode, map and grid"), Mode && Map && Nav && Nav->Applies())) return false;
		Mode->Map = Map;
		Mode->CurrentZone = TEXT("gz1g");
		Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");
		ei::Bytes Header(38, 0);
		const auto Put = [&](int32 Offset, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[Offset + I] = uint8(Value >> (I * 8)); };
		Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
		auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
		if (!T.TestTrue(TEXT("flat terrain"), Terrain != nullptr)) return false;
		std::fill(Terrain->heights.begin(), Terrain->heights.end(), float(Sample) * 8.0f / 65535.0f);
		std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), Sample);
		Terrain->maxAltitude = 8.0f;
		const int32 Width = int32(Terrain->sectorsX) * ei::Terrain::SECTOR;
		Terrain->water.assign(size_t(Width) * size_t(Terrain->sectorsY) * ei::Terrain::SECTOR, -std::numeric_limits<float>::infinity());
		for (int32 Y = 0; Y < int32(Terrain->sectorsY) * ei::Terrain::SECTOR; ++Y)
			for (int32 X = 0; X < Width && X / 10 < BandDepths.Num(); ++X) Terrain->water[size_t(Y) * Width + X] = BandDepths[X / 10];
		Map->InitializeQueryFixture(std::move(Terrain), {}, {});
		Look = Data->UnitStats(TEXT("Human Hero"), true);
		return T.TestTrue(TEXT("grid built"), Nav->EnsureReady()) && T.TestTrue(TEXT("a figure"), Look.bFound && !Look.Figure.IsEmpty());
	}
	// Metres in the engine's EI plane (x east, y south); Unreal's Y is -y.
	AEIUnit* Spawn(const TCHAR* Name, double X, double Y, int32 Side, bool bPlayer)
	{
		FEIUnitSpawn S;
		S.Name = Name; S.Prototype = TEXT("Human Hero"); S.Template = Look.Figure; S.Complexion = Look.Complexion;
		S.Location = FVector(X * 100.0, -Y * 100.0, 0.0); S.Side = Side;
		AEIUnit* U = Mode->SpawnUnit(S, bPlayer);
		if (U && bPlayer) Mode->Party.AddUnique(U); else if (U) Mode->Units.AddUnique(U);
		return U;
	}
};

// ACC-89377d0: a party move order plans past the units standing at its goal (LiftNearby).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMoveLiftsGoalUnitsTest, "CursedLands.Campaign.Navigation.MoveOrderLiftsUnitsAtTheGoal",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIMoveLiftsGoalUnitsTest::RunTest(const FString& Parameters)
{
	FEIGridAccWorld W;
	if (!W.Init(*this, {})) return false;                     // all dry
	AEIUnit* Hero = W.Spawn(TEXT("hero"), 10.0, 20.0, 0, true);
	AEIUnit* Guard = W.Spawn(TEXT("guard"), 30.0, 20.0, 5, false);   // stands on the goal, 20 m away
	AEIUnitAI* AI = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr;
	if (!TestTrue(TEXT("a hero with a brain and a standing NPC"), AI && Guard)) return false;
	W.Nav->AddUnit(Hero);
	W.Nav->AddUnit(Guard);
	const int32 Lifted = W.Nav->LiftedForMoves;
	TArray<FVector> Path;
	const FVector Goal = Guard->GetActorLocation();
	TestTrue(TEXT("the order plans"), W.Nav->StartMove(AI, Goal, nullptr, 0.0f, 1.0e6, Path));
	TestEqual(TEXT("the NPC at the goal was lifted for the first plan (before: nothing)"), W.Nav->LiftedForMoves, Lifted + 1);
	if (Path.Num() > 0) AddInfo(FString::Printf(TEXT("the route ends %.2f m from the goal"), FVector::Dist2D(Path.Last(), Goal) / 100.0));
	// A goal with nobody near it lifts nothing.
	const int32 Before = W.Nav->LiftedForMoves;
	TArray<FVector> Free;
	TestTrue(TEXT("a free goal plans"), W.Nav->StartMove(AI, FVector(1000.0, -4500.0, 0.0), nullptr, 0.0f, 1.0e6, Free));
	TestEqual(TEXT("and lifts nobody"), W.Nav->LiftedForMoves, Before);
	return !HasAnyErrors();
}

// ACC-7fcc3b4: a unit that wants to run walks while it stands on costly ground (5 ticks of grace), and runs again on cheap ground.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITerrainGaitTest, "CursedLands.Campaign.Movement.RunStopsOnCostlyGround",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEITerrainGaitTest::RunTest(const FString& Parameters)
{
	FEIGridAccWorld W;
	if (!W.Init(*this, {0.84f, 0.88f, 0.92f, 0.95f, 0.98f})) return false;   // bands at x 0-10, 10-20 ... 40-50 m; x >= 50 dry
	AEIUnit* Hero = W.Spawn(TEXT("runner"), 55.0, 20.0, 0, true);
	if (!TestNotNull(TEXT("a hero"), Hero)) return false;
	const ei::nav::Grid* View = W.Nav->View();
	const int32 Class = Hero->MoveClass();
	double Costly = -1.0, Cheap = -1.0;
	for (const double X : {5.0, 15.0, 25.0, 35.0, 45.0, 55.0})
	{
		const ei::nav::CellPos Cell = ei::nav::cellOf({float(X), 20.0f});
		const int32 Value = View->cellValue(View->indexOf(Cell), Class);
		const bool bRuns = ei::nav::runsOnCell(Value);
		AddInfo(FString::Printf(TEXT("x %.0f m: cell value %d, %s"), X, Value, bRuns ? TEXT("cheap") : TEXT("costly")));
		if (!bRuns && Value > 0 && Costly < 0.0) Costly = X;
		if (bRuns && Cheap < 0.0) Cheap = X;
	}
	if (!TestTrue(TEXT("the banded map has a costly and a cheap cell for this class"), Costly >= 0.0 && Cheap >= 0.0)) return false;
	Hero->Stats.MaxMana = Hero->Mana = 100.0f;
	Hero->bRunning = true;
	if (!TestTrue(TEXT("the hero may run by stamina and legs"), Hero->CanRunIgnoringTerrain())) return false;
	const auto Place = [&](double X) { Hero->SetActorLocation(FVector(X * 100.0, -2000.0, 0.0)); };
	const auto Tick = [&](int32 N) { for (int32 I = 0; I < N; ++I) Hero->TerrainGaitTick(); };
	Hero->TerrainGait = ei::nav::TerrainGait();
	Place(Cheap);
	Tick(1);
	TestTrue(TEXT("cheap ground: the run starts"), Hero->CanRun());
	Place(Costly);
	Tick(5);
	TestTrue(TEXT("costly ground: the run holds for the 5-tick grace"), Hero->CanRun());
	Tick(1);
	TestFalse(TEXT("then it walks (before: the hero kept running, and spent stamina, in the water)"), Hero->CanRun());
	Place(Cheap);
	Tick(1);
	TestTrue(TEXT("back on cheap ground it runs again"), Hero->CanRun());
	Hero->TerrainGait = ei::nav::TerrainGait();
	Place(Costly);
	Tick(1);
	TestFalse(TEXT("a walking unit does not start a run on costly ground"), Hero->CanRun());
	return !HasAnyErrors();
}

// ACC-92a542a: while a lasting area lasts its cells cost double to the planner (the original's kind-3 occluder); they go back when it ends.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISpellAreaCostsTest, "CursedLands.Campaign.Navigation.LastingSpellAreaDoublesTheCellCost",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEISpellAreaCostsTest::RunTest(const FString& Parameters)
{
	FEIGridAccWorld W;
	if (!W.Init(*this, {})) return false;
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(W.World);
	const ei::nav::Grid* View = W.Nav->View();
	if (!TestTrue(TEXT("spells and a grid view"), Spells && View)) return false;
	const int32 Class = 3;
	const ei::nav::CellPos Centre = ei::nav::cellOf({40.0f, 40.0f});
	const ei::nav::CellPos Far = ei::nav::cellOf({10.0f, 10.0f});
	const int32 CentreAt = View->indexOf(Centre), FarAt = View->indexOf(Far);
	const int32 Before = View->cellValue(CentreAt, Class), FarBefore = View->cellValue(FarAt, Class);
	W.World->TimeSeconds = 0.0;
	Spells->AddDanger({40.0f, 40.0f}, 2.0f, 5.0f, {0.0f, 0.0f, 0.0f}, false);
	Spells->SyncDangerMarks();
	TestNotEqual(TEXT("a cell under the area costs more to the planner (before: unchanged)"), View->cellValue(CentreAt, Class), Before);
	TestEqual(TEXT("a cell far from it does not change"), View->cellValue(FarAt, Class), FarBefore);
	W.World->TimeSeconds = 6.0;
	Spells->SyncDangerMarks();
	TestEqual(TEXT("when the area has run out the cell is as it was"), View->cellValue(CentreAt, Class), Before);
	return !HasAnyErrors();
}

// PAR-e75bf61: a flier takes no shelter priority in a lasting spell area; a walker does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFlierIgnoresSpellAreaTest, "CursedLands.Campaign.AI.FlierIgnoresLastingSpellArea",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIFlierIgnoresSpellAreaTest::RunTest(const FString& Parameters)
{
	FEIGridAccWorld W;
	if (!W.Init(*this, {})) return false;
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(W.World);
	if (!TestNotNull(TEXT("spells"), Spells)) return false;
	const ei::Database& Db = *W.Data->Game().db;
	const auto Watcher = [&](const FString& Prototype, double X, double Y, int32 Nid) -> AEIUnitAI*
	{
		const FEIUnitStats Look = W.Data->UnitStats(Prototype, false);
		if (!Look.bFound || Look.Figure.IsEmpty()) return nullptr;
		FEIUnitSpawn S;
		S.Name = TEXT("fearful watcher"); S.Prototype = Prototype; S.Template = Look.Figure; S.Complexion = Look.Complexion;
		S.Location = FVector(X * 100.0, -Y * 100.0, 0.0); S.Side = 5; S.Nid = Nid; S.LogicModel = 1; S.Aggression = 3;
		W.Map->UnitSpawns.Add(S);
		AEIUnit* U = W.Mode->SpawnUnit(S, false);
		if (!U) return nullptr;
		W.Mode->Units.AddUnique(U);
		U->HoldActionAtMost(0.0f);
		return Cast<AEIUnitAI>(U->GetController());
	};
	AEIUnitAI* Walker = Watcher(TEXT("Human Hero"), 20.0, 20.0, 7041);
	AEIUnitAI* Flier = nullptr;
	int32 Tried = 0;
	for (const ei::DbRow& Row : Db.table("monster_prototypes"))
	{
		const FString Name = UTF8_TO_TCHAR(ei::Database::text(Row, "name").c_str());
		if (Tried >= 12 || W.Data->UnitStats(Name).Altitude < 0.5f) continue;
		++Tried;
		AEIUnitAI* Candidate = Watcher(Name, 40.0, 40.0, 7042 + Tried);
		if (Candidate && Candidate->GetPawn() && Cast<AEIUnit>(Candidate->GetPawn())->MoveClass() == 0) { Flier = Candidate; break; }
	}
	if (!TestTrue(TEXT("a walker and a flier"), Walker && Flier)) return false;
	for (AEIUnitAI* AI : {Walker, Flier})
	{
		const FVector At = AI->GetPawn()->GetActorLocation();
		Spells->AddDanger({float(At.X / 100.0), float(-At.Y / 100.0)}, 3.0f, 60.0f, {0.0f, 0.0f, 0.0f}, false);
	}
	Spells->SyncDangerMarks();
	Walker->FearLogic();
	Flier->FearLogic();
	TestTrue(TEXT("the walker takes the fear priority in the area"), Walker->FearDangers >= 1);
	TestEqual(TEXT("the flier ignores it (before: it walked out of the area)"), Flier->FearDangers, 0);
	return !HasAnyErrors();
}
// PAR-e2b513d: the live grid's ground level is game.exe's float rule (vertex = sample x maxZ x 32769 / 2^31, level = RoundEven(h x 511 / maxZ)).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGroundLevelsTest, "CursedLands.Campaign.Navigation.GroundLevelsAreTheOriginalsFloatRule",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIGroundLevelsTest::RunTest(const FString& Parameters)
{
	// With maxZ 8, the sample's level by the original's float rule, and (second) what the old double / 65535 rule gave.
	struct FCase { uint16 Sample; int32 Original, Old; };
	for (const FCase& C : {FCase{5194, 41, 40}, FCase{5707, 45, 44}, FCase{64957, 507, 506}})
	{
		FEIGridAccWorld W;
		if (!W.Init(*this, {}, C.Sample)) return false;
		const ei::nav::Grid* View = W.Nav->View();
		if (!TestNotNull(TEXT("the live grid"), View)) return false;
		for (const ei::Vec2 P : {ei::Vec2{10.25f, 10.25f}, ei::Vec2{20.75f, 30.25f}, ei::Vec2{40.25f, 50.75f}})
		{
			const int32 Level = int32(std::llround(View->quantizedCellHeight(P) * 511.0 / 8.0));
			TestEqual(*FString::Printf(TEXT("sample %u: the cell's level is the original's (before: %d)"), C.Sample, C.Old), Level, C.Original);
		}
	}
	return !HasAnyErrors();
}

// ACC-2c6eb93: Suspicion's -5 per tick near the noticed point needs LengthSquared(unit - point) < 25 with the point at
// z = 0 (SuspectionMode::Execute). A unit standing 7 m up never gets it; on low ground it still does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISuspicionHeightTest, "CursedLands.Campaign.AI.SuspicionIsMeasuredFromTheUnitsHeight",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEISuspicionHeightTest::RunTest(const FString& Parameters)
{
	FEIGridAccWorld W;
	if (!W.Init(*this, {})) return false;
	UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(W.World);
	AEIUnit* U = W.Spawn(TEXT("watcher"), 20.0, 20.0, 5, false);
	AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
	if (!TestTrue(TEXT("a watcher with its mind and the hostility clock"), Net && AI)) return false;
	// One step of the Suspicion motivation, 1 m from the noticed point (EI 21, 20), the unit's feet FeetM metres up.
	// Returns the motivation's level M afterwards (200 before the step).
	const auto Step = [&](double FeetM) -> float
	{
		U->SetActorLocation(FVector(2000.0, -2000.0, FeetM * 100.0 + U->GetSimpleCollisionHalfHeight()));
		AI->Mots.suspicion = true;
		AI->State = AEIUnitAI::EState::Suspicious;
		AI->SuspHold = -1.0f;
		AI->SuspicionNearest = -1.0f;
		const int32 Base = Net->LogicTicks;
		ei::play::Suspicion S;
		S.has = S.active = S.busy = true;     // walking back to / standing at the point (the -5 applies while busy)
		S.pos = S.dest = {21.0f, 20.0f};
		S.l0 = S.m = 200.0f;
		S.delta = 0.0f;
		S.t0 = S.last = Base;
		AI->Susp = S;
		Net->LogicTicks = Base + 2;           // two ticks since the last step: -10 when it applies
		AI->SuspicionLogic();
		return AI->Susp.m;
	};
	const float Low = Step(0.0);
	TestEqual(TEXT("control: on low ground 1 m from the point the -5 per tick applies (2 ticks)"), Low, 190.0f);
	TestTrue(TEXT("and the nearest distance is the planar 1 m"), AI->SuspicionNearest > 0.0f && AI->SuspicionNearest < 150.0f);
	const float High = Step(7.0);
	TestEqual(TEXT("7 m up it is 7 m from the point, so no -5 (before: 2D, the -5 applied)"), High, 200.0f);
	TestTrue(TEXT("and the nearest distance includes the height (before: 100 cm)"), AI->SuspicionNearest > 650.0f);
	return !HasAnyErrors();
}

// AUD-34ba622: 5d2960 grows the flee radius from the 3D distance to the attacker, and its suspicion gate adds the watcher's own
// height (dx^2 + dy^2 + z^2 < r^2).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFearElevationTest, "CursedLands.Campaign.AI.FearTakesTheHeightOfAttackerAndWatcher",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIFearElevationTest::RunTest(const FString& Parameters)
{
	FEIGridAccWorld W;
	if (!W.Init(*this, {})) return false;
	AEIUnit* Watcher = W.Spawn(TEXT("watcher"), 20.0, 20.0, 5, false);
	AEIUnit* Attacker = W.Spawn(TEXT("attacker"), 30.0, 20.0, 0, true);
	AEIUnitAI* AI = Watcher ? Cast<AEIUnitAI>(Watcher->GetController()) : nullptr;
	if (!TestTrue(TEXT("a watcher with its mind and an attacker"), AI && Attacker)) return false;
	const auto Stand = [](AEIUnit* U, double X, double Y, double FeetM)
	{
		U->SetActorLocation(FVector(X * 100.0, -Y * 100.0, FeetM * 100.0 + U->GetSimpleCollisionHalfHeight()));
	};
	// Fear(1) with a Suspection motive: below the danger priority nothing takes over, so the watcher keeps its place and the
	// radius can be read after the decision.
	AI->Motivations().fear = 1;
	AI->Motivations().suspicion = true;

	// 1. The attacker is 10 m east and 7.5 m up: the radius grows to 1.5 x 12.5 m.
	Stand(Watcher, 20.0, 20.0, 0.0);
	Stand(Attacker, 30.0, 20.0, 7.5);
	AI->Fear = ei::play::FearState();
	AI->OnAttacked(Attacker);
	if (!TestTrue(TEXT("the hit is posted for the fear decision"), AI->PendingFearAttacker.Get() == Attacker)) return false;
	AI->FearLogic();
	TestEqual(TEXT("the flee radius is 1.5 x the 3D distance, 18.75 m (before: 1.5 x the planar 10 m, 15)"), AI->Fear.r, 18.75f, 0.02f);

	// 2. The gate: a suspected point 8 m away on the plane, the radius 11 m. On the ground it is inside and the radius is kept;
	// with the watcher 8 m up the point is 11.3 m away, outside, and the radius eases back (r = (30 r + 10) / 31).
	const auto Gate = [&](double FeetM) -> float
	{
		Stand(Watcher, 20.0, 20.0, FeetM);
		AI->Susp = ei::play::Suspicion();
		AI->Fear = ei::play::FearState();
		AI->Fear.r = 11.0f;
		AI->Suspect(FVector(2800.0, -2000.0, 0.0), 300.0f, 0.0f);
		AI->FearLogic();
		return AI->Fear.r;
	};
	TestEqual(TEXT("control: on the ground the point is inside and the radius stays"), Gate(0.0), 11.0f, 0.001f);
	TestTrue(TEXT("8 m up the point is outside: the radius eases back (before: the height was ignored and it stayed 11)"), Gate(8.0) < 10.99f);
	return !HasAnyErrors();
}

// AUD-e39456e: the AI tick 5d53b0 gives the current motivation its priority + 100 and lets another take over only when strictly
// greater: a danger (350) takes over from an active Suspection only when 350 > M + 100.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFearDangerHoldTest, "CursedLands.Campaign.AI.DangerWaitsForAStrongInvestigation",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIFearDangerHoldTest::RunTest(const FString& Parameters)
{
	FEIGridAccWorld W;
	if (!W.Init(*this, {})) return false;
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(W.World);
	AEIUnit* U = W.Spawn(TEXT("investigator"), 20.0, 20.0, 5, false);
	AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
	if (!TestTrue(TEXT("spells and an investigator with its mind"), Spells && AI)) return false;
	AI->Motivations().fear = 1;
	AI->Motivations().suspicion = true;
	// A lasting area under the unit: Fear's priority is the danger's 350 (the flier test's way).
	Spells->AddDanger({20.0f, 20.0f}, 3.0f, 60.0f, {0.0f, 0.0f, 0.0f}, false);
	const auto Investigate = [&](float M)
	{
		ei::play::Suspicion S;
		S.has = S.active = true;
		S.pos = S.dest = {20.0f, 24.0f};
		S.l0 = S.m = M;
		S.delta = 0.0f;
		AI->Susp = S;
		AI->State = AEIUnitAI::EState::Suspicious;
	};

	Investigate(300.0f);
	const bool bTook = AI->FearLogic();
	TestTrue(TEXT("the danger priority was the one compared"), AI->FearDangers >= 1);
	TestFalse(TEXT("350 against an active Suspection at 300 + 100 does not take over (before: it did)"), bTook || AI->IsFleeing());
	TestEqual(TEXT("the investigation goes on"), int32(AI->State), int32(AEIUnitAI::EState::Suspicious));

	// Control: below 250 the danger does take over.
	Investigate(249.0f);
	TestTrue(TEXT("350 against 249 + 100 takes over"), AI->FearLogic() && AI->IsFleeing());
	return !HasAnyErrors();
}

#endif
