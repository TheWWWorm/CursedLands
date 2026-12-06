// Port audit AUD-579531f: a natural tornado's birth asks the ground type, water and height steps of the movement
// grid, and without that grid (the Recast fallback: -EINoGridNav, the opt-in co-op test mode, a failed grid build)
// the probe was empty and ei::weather::tornado::tick never started one. The original's weather update asks the
// world's own ground map whatever moves the units. AEITornadoes::SpawnProbe now builds a grid of the map's terrain
// alone when no navigation grid will come, and the birth rules still refuse unsuitable ground and steps.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIFormats_nav.h"
#include "EIMapActor.h"
#include "EITornadoes.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITornadoTerrainProbeTest, "CursedLands.Campaign.Weather.TornadoWithoutGrid",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

namespace
{
// A flat 64 x 64 m map of one ground type; from x = 40 m up, a cliff of `Cliff` metres.
std::unique_ptr<ei::Terrain> TornadoFixture(uint8 Ground, float Cliff)
{
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!Terrain) return nullptr;
	const int W = Terrain->gridWidth();
	for (size_t I = 0; I < Terrain->heights.size(); ++I)
	{
		const bool bHigh = int(I % size_t(W)) >= 40;
		Terrain->heights[I] = bHigh ? Cliff : 0.0f;
		if (I < Terrain->heightSamples.size())
			Terrain->heightSamples[I] = bHigh ? uint16(FMath::RoundToInt(Cliff / Terrain->maxAltitude * 65535.0f)) : 0;
	}
	std::fill(Terrain->ground.begin(), Terrain->ground.end(), Ground);
	Terrain->water.clear();
	return Terrain;
}

// Three world ticks of a tornado zone with draws that put a birth at (20, 20) m stepping 35 m east: the third tick
// ((tick & 0x3f) == 3) attempts it. How many started.
int32 TornadoBirths(const ei::weather::tornado::Probe& Probe)
{
	ei::weather::tornado::State State;
	State.on = true;
	const uint32 Draws[] = {20u * 8388608u, 20u * 8388608u, 3221225472u, 2147483648u, 0u};
	int32 Next = 0, Births = 0;
	for (int32 Tick = 0; Tick < 3; ++Tick)
		Births += int32(ei::weather::tornado::tick(State, true, Probe, [&]() { return Draws[FMath::Min(Next++, 4)]; }).added.size());
	return Births;
}
}  // namespace

bool FEITornadoTerrainProbeTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	struct FCase { const TCHAR* Name; uint8 Ground; float Cliff; int32 Births; };
	const FCase Cases[] = {
		{TEXT("flat dry ground of type 1 (before: no probe, no birth)"), 1, 0.0f, 1},
		{TEXT("ground of type 3"), 3, 0.0f, 1},
		{TEXT("unsuitable ground type 0 is refused"), 0, 0.0f, 0},
		{TEXT("a 2 m height step on the line is refused"), 1, 2.0f, 0},
	};
	for (const FCase& Case : Cases)
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!TestNotNull(TEXT("isolated world"), World)) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		ON_SCOPE_EXIT
		{
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		};
		auto Terrain = TornadoFixture(Case.Ground, Case.Cliff);
		if (!TestTrue(TEXT("fixture terrain"), bool(Terrain))) return false;
		AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
		AEITornadoes* Tornadoes = World->SpawnActor<AEITornadoes>();
		if (!TestTrue(TEXT("map and tornadoes"), Map && Tornadoes)) return false;
		Map->InitializeQueryFixture(std::move(Terrain), ei::Mob{}, {});
		// No game mode: this world's units move on Recast, so no navigation grid is built.
		Tornadoes->Setup(true, true);
		ei::weather::tornado::Probe Probe = Tornadoes->SpawnProbe();
		for (int32 Wait = 0; !Probe.ground && Wait < 3000 && !Tornadoes->bTerrainFailed; ++Wait)
		{
			FPlatformProcess::Sleep(0.01f);
			Probe = Tornadoes->SpawnProbe();
		}
		if (!TestTrue(FString::Printf(TEXT("%s: the terrain's own grid answers"), Case.Name), bool(Probe.ground) && bool(Probe.wet) && bool(Probe.maxStep)))
			continue;
		TestEqual(FString::Printf(TEXT("%s: the ground type at the birth point"), Case.Name), Probe.ground({20.0f, 20.0f}), int32(Case.Ground));
		TestFalse(TEXT("no water"), Probe.wet({20.0f, 20.0f}));
		TestEqual(TEXT("off the map"), Probe.ground({-5.0f, 20.0f}), -1);
		TestEqual(Case.Name, TornadoBirths(Probe), Case.Births);
	}
	// A zone without tornadoes never builds it.
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!TestNotNull(TEXT("isolated world"), World)) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		ON_SCOPE_EXIT
		{
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		};
		AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
		AEITornadoes* Tornadoes = World->SpawnActor<AEITornadoes>();
		if (!TestTrue(TEXT("map and tornadoes"), Map && Tornadoes)) return false;
		Map->InitializeQueryFixture(TornadoFixture(1, 0.0f), ei::Mob{}, {});
		Tornadoes->Setup(false, true);
		TestFalse(TEXT("tornadoes off: no probe"), bool(Tornadoes->SpawnProbe().ground));
		TestFalse(TEXT("tornadoes off: no terrain grid"), Tornadoes->TerrainGrid.IsValid());
	}
	return !HasAnyErrors();
}
#endif
