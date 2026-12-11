// CL-574 (owner; the 2.1.0 repeat is hosted CL-545 until the Q-83 merge): an online Autochess match builds nine courtyards under the loading cover. A later courtyard
// takes the first one's prepared atlas, but with gfx_terrain_surface it still derived the land relief from that atlas
// again (about 155-185 ms each on the workstation, more on a slower CPU). The relief now travels with the shared atlas:
// a courtyard after the first one takes the relief texture already built. Each courtyard also writes its load phases
// into the log without -EIArenaMapTimings, so a player's report shows which step a slow courtyard spent its time in.
// The landing's courtyard also stays kept for the match, which opens in another world: before, the match prepared the
// atlas, relief and slot means a second time (about 1 s with the HD Lands pack).
#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_scenery.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/OutputDevice.h"
#include "Misc/ScopeExit.h"
#include <atomic>

void EIMapClearKeptMaps();  // EIMapActor.cpp

namespace
{
// The log lines a courtyard writes, at any verbosity a player's report keeps. With a dedicated log thread (a -game run)
// the redirector hands lines to this device from that thread, later than the load wrote them: the count is atomic and
// is read only after GLog->FlushThreadedLogs (CL-574 flake: 2 of 3 lines counted in a registered run).
struct FEIPhaseLines : FOutputDevice
{
	std::atomic<int32> Lines{0};
	void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override
	{
		if (Category == FName(TEXT("LogEIMap")) && FCString::Strstr(Text, TEXT("Arena map phases:")) && FCString::Strstr(Text, TEXT("load_total_ms=")))
			++Lines;
	}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaCourtyardReliefTest, "CursedLands.Arena.Load.CourtyardsShareTheRelief",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaCourtyardReliefTest::RunTest(const FString& Parameters)
{
	FString Root;
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
			{
				Root = Data->CampaignRoot();
				GI = Context.World()->GetGameInstance();
				break;
			}
	if (!TestTrue(TEXT("the base campaign's data"), !Root.IsEmpty() && GI)) return false;

	const char* Rows[] = {"gfx_terrain", "gfx_materials", "gfx_terrain_surface", "gfx_terrain_cliffs"};
	int32 Old[UE_ARRAY_COUNT(Rows)];
	for (int32 I = 0; I < UE_ARRAY_COUNT(Rows); ++I)
	{
		Old[I] = EIOptions::Get(Rows[I]);
		EIOptions::Set(Rows[I], 1);
	}
	ON_SCOPE_EXIT { for (int32 I = 0; I < UE_ARRAY_COUNT(Rows); ++I) EIOptions::Set(Rows[I], Old[I]); };

	EIMapClearKeptMaps();  // nothing kept by an earlier test or the game's own Arena
	ON_SCOPE_EXIT { EIMapClearKeptMaps(); };
	UWorld* World = nullptr;
	const auto OpenWorld = [&]
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
		World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!World) return;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(GI);
	};
	const auto CloseWorld = [&]
	{
		if (!World) return;
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
		World = nullptr;
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	};
	OpenWorld();
	ON_SCOPE_EXIT { CloseWorld(); };
	if (!TestNotNull(TEXT("a world"), World)) return false;

	// Without -EIArenaMapTimings each courtyard still writes its phases (a report's log shows a slow step).
	FEIPhaseLines Phases;
	GLog->AddOutputDevice(&Phases);
	ON_SCOPE_EXIT { GLog->RemoveOutputDevice(&Phases); };

	// As AEIArenaGameMode builds a board: the courtyard terrain and scenery, side by side, the first as the atlas source.
	const auto Courtyard = [&](const FVector& At, const AEIMapActor* Source) -> AEIMapActor*
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		auto* Map = World->SpawnActor<AEIMapActor>(At, FRotator::ZeroRotator, Params);
		if (!Map) return nullptr;
		Map->bWind = false;
		Map->bArenaCoordinates = true;
		Map->bCollision = true;
		Map->TerrainFactory = [](const ei::ResArchive& Archive, const std::string&) { return ei::arena::courtyard(Archive); };
		Map->SceneryFactory = []() { return ei::arena::sceneryMob(); };
		Map->SceneryPartsFactory = ei::arena::prepareScenery;
		FString Failure;
		if (!Map->LoadMap(Root, TEXT("zone11"), TEXT(""), false, false, Failure, Source))
		{
			AddError(Failure);
			return nullptr;
		}
		AddInfo(FString::Printf(TEXT("courtyard: atlas builds %.0f, relief shared %.0f, surface %.1f ms, load %.1f ms"),
			Map->Stats.FindRef(TEXT("terrain_atlas_builds")), Map->Stats.FindRef(TEXT("terrain_surface_shared")),
			Map->Stats.FindRef(TEXT("terrain_surface_ms")), Map->Stats.FindRef(TEXT("load_total_ms"))));
		return Map;
	};
	AEIMapActor* First = Courtyard(FVector::ZeroVector, nullptr);
	if (!TestNotNull(TEXT("the first courtyard"), First)) return false;
	AEIMapActor* Second = Courtyard(FVector(25600, 0, 0), First);
	AEIMapActor* Third = Courtyard(FVector(51200, 0, 0), First);
	if (!TestTrue(TEXT("the later courtyards"), Second && Third)) return false;

	TestEqual(TEXT("the first courtyard builds the atlas"), First->Stats.FindRef(TEXT("terrain_atlas_builds")), 1.0);
	TestTrue(TEXT("the surface relief is on (gfx_terrain_surface)"), First->Stats.Contains(TEXT("terrain_surface_ms")));
	TestEqual(TEXT("the first courtyard builds the relief"), First->Stats.FindRef(TEXT("terrain_surface_shared")), 0.0);
	for (AEIMapActor* Later : {Second, Third})
	{
		TestEqual(TEXT("a later courtyard takes the first's atlas"), Later->Stats.FindRef(TEXT("terrain_atlas_builds")), 0.0);
		// Before: 0, the relief derived again for every courtyard.
		TestEqual(TEXT("a later courtyard takes the first's relief"), Later->Stats.FindRef(TEXT("terrain_surface_shared")), 1.0);
		// CL-620: and its slot means (before: every courtyard averaged the whole atlas again).
		TestEqual(TEXT("a later courtyard takes the first's slot means"), Later->Stats.FindRef(TEXT("terrain_means_shared")), 1.0);
		// CL-574: and the atlases' cliff rules (before: read from the archives again, about 30 ms a courtyard).
		TestEqual(TEXT("a later courtyard takes the first's cliff rules"), Later->Stats.FindRef(TEXT("cliff_rules_shared")), 1.0);
		UTexture* Mine = nullptr;
		UTexture* Theirs = nullptr;
		if (UMaterialInstanceDynamic* M = Later->GetTerrainMaterial()) M->GetTextureParameterValue(FName(TEXT("Relief")), Mine);
		if (UMaterialInstanceDynamic* M = First->GetTerrainMaterial()) M->GetTextureParameterValue(FName(TEXT("Relief")), Theirs);
		TestTrue(TEXT("the land material draws that relief"), Mine && Mine == Theirs);
	}
	// Before: none without the switch.
	GLog->FlushThreadedLogs();
	TestEqual(TEXT("each courtyard writes its phase line into the log"), Phases.Lines.load(), 3);

	// The match's world: the landing's courtyard is gone, what it prepared is not.
	const double KeptBefore = First->Stats.FindRef(TEXT("kept_map_builds"));
	CloseWorld();
	OpenWorld();
	if (!TestNotNull(TEXT("the match's world"), World)) return false;
	AEIMapActor* Match = Courtyard(FVector::ZeroVector, nullptr);
	if (!TestNotNull(TEXT("the match's first courtyard"), Match)) return false;
	TestEqual(TEXT("the match's first courtyard takes the kept atlas"), Match->Stats.FindRef(TEXT("terrain_atlas_builds")), 0.0);
	TestEqual(TEXT("and the kept relief"), Match->Stats.FindRef(TEXT("terrain_surface_shared")), 1.0);
	TestEqual(TEXT("and the kept slot means"), Match->Stats.FindRef(TEXT("terrain_means_shared")), 1.0);
	TestEqual(TEXT("and the kept cliff rules"), Match->Stats.FindRef(TEXT("cliff_rules_shared")), 1.0);
	TestEqual(TEXT("as one kept map"), Match->Stats.FindRef(TEXT("kept_map_builds")) - KeptBefore, 1.0);
	// The real zone11 is another land under the same map name.
	CloseWorld();
	OpenWorld();
	if (!TestNotNull(TEXT("the campaign's world"), World)) return false;
	auto* Zone = World->SpawnActor<AEIMapActor>();
	FString ZoneFailure;
	if (!TestTrue(TEXT("the campaign's zone11 loads"), Zone && Zone->LoadMap(Root, TEXT("zone11"), TEXT("zone11"), false, false, ZoneFailure)))
		return false;
	TestEqual(TEXT("the campaign's zone11 never takes the courtyard's atlas"), Zone->Stats.FindRef(TEXT("terrain_atlas_builds")), 1.0);
	return !HasAnyErrors();
}
#endif
