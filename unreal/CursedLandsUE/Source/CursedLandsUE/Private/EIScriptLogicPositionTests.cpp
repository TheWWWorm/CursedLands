#if WITH_DEV_AUTOMATION_TESTS
// CL-540: the scripts read a unit's place from its drawn actor, which trails the grid's logical spot by up to a tick
// (UEIGridNav draws between the last two logic positions), so a VCheck ring (DistanceUnitUnit) saw the hero cross it a
// tick or more after game.exe and the zone1 villagers set off 2-3 ticks late. The script host now reads
// AEIUnit::LogicLocation, as Godot's unit.gd pos and game.exe's unit position.
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
std::unique_ptr<ei::Terrain> ScriptLogicTerrain()
{
	ei::Bytes Header(38, 0);
	auto Put = [&](int At, uint32_t Value) { for (int I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	return ei::arena::courtyardHeader(std::move(Header), false);
}

AEIUnit* ScriptLogicUnit(UWorld* World, const FVector& At, int64 Id)
{
	const FTransform Place(At);
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Place, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Unit) return nullptr;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->ScriptId = Id;
	Unit->FinishSpawning(Place);
	return Unit;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptLogicPositionTest, "CursedLands.Campaign.Scripts.PositionsReadTheLogicSpot",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptLogicPositionTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Script = World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestTrue(TEXT("map and script"), Map && Script)) return false;
	// A hero and a statue 20 m apart (drawn); the hero's logical spot is already 6 m closer, its actor a tick behind.
	AEIUnit* Hero = ScriptLogicUnit(World, FVector(1000.0, -1000.0, 100.0), 101);
	AEIUnit* Statue = ScriptLogicUnit(World, FVector(3000.0, -1000.0, 100.0), 102);
	if (!TestTrue(TEXT("units"), Hero && Statue)) return false;
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Map->InitializeQueryFixture(ScriptLogicTerrain(), Mob, {});
	if (!TestTrue(TEXT("a level script runs"), Script->Start(Map, {Hero, Statue}, {}))) return false;
	const FVector Drawn = Hero->GetActorLocation();
	Hero->SetLogicSpot(Drawn + FVector(600.0, 0.0, 0.0));
	Hero->NoteLogicDrawn(Drawn);
	if (!TestEqual(TEXT("the grid has the hero ahead of its drawn actor"), Hero->LogicLocation().X, Drawn.X + 600.0)) return false;
	TestTrue(TEXT("queries accepted"), Script->RunSnippet(TEXT("GSSetVar(0,\"cl540.d\",DistanceUnitUnit(GetObject(101),GetObject(102))) "
		"GSSetVar(0,\"cl540.x\",GetX(GetObject(101))) GSSetVar(0,\"cl540.p\",DistanceUnitPoint(GetObject(101),30,10))"), nullptr, true));
	// Before: 20 m and x 10 (the drawn actor), so a 15 m ring was crossed a tick later than the grid had it.
	TestEqual(TEXT("DistanceUnitUnit reads the logical spot (14 m, not the drawn 20 m)"), Script->Var("cl540.d"), 14.0f, 0.01f);
	TestEqual(TEXT("GetX reads the logical spot (16, not 10)"), Script->Var("cl540.x"), 16.0f, 0.01f);
	TestEqual(TEXT("DistanceUnitPoint reads it too"), Script->Var("cl540.p"), 14.0f, 0.01f);
	// PAR-7c5cfc8: a patrol area holding the logical spot (x 16) but not the drawn actor (x 10); the statue guards it.
	TestTrue(TEXT("patrol query accepted"), Script->RunSnippet(TEXT("AddRectToArea(1,13,0,20,20) "
		"GSSetVar(0,\"par.in\",IsInArea(1,GetX(GetObject(101)),GetY(GetObject(101)))) "
		"GSSetVar(0,\"par.c\",RemakeGuardContact(GetObject(102),GetObject(101)))"), nullptr, true));
	TestEqual(TEXT("IsInArea has the hero inside"), Script->Var("par.in"), 1.0f);
	TestEqual(TEXT("and so does the patrol check (before: the drawn actor, outside)"), Script->Var("par.c"), 1.0f);
	// Control: once drawn there, both agree.
	Hero->SetActorLocation(Drawn + FVector(600.0, 0.0, 0.0), false, nullptr, ETeleportType::TeleportPhysics);
	Hero->NoteLogicDrawn(Hero->GetActorLocation());
	Script->RunSnippet(TEXT("GSSetVar(0,\"cl540.d\",DistanceUnitUnit(GetObject(101),GetObject(102)))"), nullptr, true);
	TestEqual(TEXT("drawn and logical agree after the draw"), Script->Var("cl540.d"), 14.0f, 0.01f);
	return !HasAnyErrors();
}
#endif
