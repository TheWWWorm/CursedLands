#if WITH_DEV_AUTOMATION_TESTS
// AUD-4315231: the Mirror water kept its 0.125 s rescan countdown when the option left Mirror, so going back to
// Mirror left the reflection hidden until the old countdown ran out; and a script's water-level change (SetWaterOffset)
// left the mirror on the old level until the next poll. Godot invalidates its selection on a level change. Now
// leaving Mirror and a level change (AEIMapActor::FlushWaterRebuild) both make the next frame scan. Real zone8 water.
#include "EIFormats.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIWaterMirror.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWaterMirrorRescanTest, "CursedLands.Rendering.Water.MirrorRescansOnReturnAndLevel",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWaterMirrorRescanTest::RunTest(const FString& Parameters)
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
	const int32 OldWater = EIOptions::Get("gfx_water"), OldReflections = EIOptions::Get("gfx_water_reflections");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("gfx_water", OldWater);
		EIOptions::Set("gfx_water_reflections", OldReflections);
	};
	EIOptions::Set("gfx_water", 1);
	EIOptions::Set("gfx_water_reflections", 2);  // Mirror

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	APlayerController* PC = World->SpawnActor<APlayerController>();
	// An isolated world starts no camera for its controller (no game mode): give it one.
	if (PC && !PC->PlayerCameraManager)
	{
		PC->PlayerCameraManager = World->SpawnActor<APlayerCameraManager>();
		if (PC->PlayerCameraManager) PC->PlayerCameraManager->InitializeFor(PC);
	}
	// The world's player list (UWorld::GetFirstPlayerController, which the drawing reads) gets it too.
	if (PC && World->GetFirstPlayerController() != PC) World->AddController(PC);
	if (!TestTrue(TEXT("a player and its camera"), PC && PC->PlayerCameraManager)) return false;
	if (!TestTrue(TEXT("it is the world's first player"), World->GetFirstPlayerController() == PC)) return false;
	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	Map->SceneryFactory = [] { return ei::Mob(); };  // the canyon's land and water, no objects
	FString Failure;
	if (!Map->LoadMap(Root, TEXT("zone8"), TEXT("zone8"), false, false, Failure))
	{
		AddError(Failure);
		return false;
	}
	AEIWaterMirror* Mirror = Map->WaterMirror.Get();
	if (!TestNotNull(TEXT("the map's water mirror"), Mirror)) return false;

	// The camera 25 m over the canyon's channel at EI (87.5, 2.5), looking down at it.
	const ei::Terrain* T = Map->TerrainData();
	const int32 W = T->sectorsX * 32;
	const size_t Cell = size_t(2) * size_t(W) + size_t(87);
	const int32 Material = T->waterMat[Cell];
	if (!TestTrue(TEXT("water in the channel"), Material != 255 && FMath::IsFinite(T->water[Cell]))) return false;
	FMinimalViewInfo POV;
	POV.FOV = 60.0f;
	POV.Location = FVector(87.5 * 100.0, -(2.5 + 15.0) * 100.0, (T->water[Cell] + 25.0) * 100.0);
	POV.Rotation = (FVector(87.5 * 100.0, -2.5 * 100.0, T->water[Cell] * 100.0) - POV.Location).Rotation();
	PC->PlayerCameraManager->SetCameraCachePOV(POV);
	const float Frame = 0.01f;  // far shorter than the 0.125 s poll
	Mirror->Tick(Frame);
	const int32 First = Mirror->Scans;
	const float Seen = Mirror->Plane;
	AddInfo(FString::Printf(TEXT("first frame: %d scans, plane %.2f m, shown %d"), First, Seen, Mirror->bMirrorShown));
	if (!TestTrue(TEXT("the mirror finds the channel"), First == 1 && FMath::IsFinite(Seen) && Mirror->bMirrorShown)) return false;

	// Natural for a frame, then Mirror again: it scans at once.
	EIOptions::Set("gfx_water_reflections", 1);
	Mirror->Tick(Frame);
	TestFalse(TEXT("Natural hides the mirror"), Mirror->bMirrorShown);
	EIOptions::Set("gfx_water_reflections", 2);
	Mirror->Tick(Frame);
	AddInfo(FString::Printf(TEXT("back on Mirror: %d scans, plane %.2f m, shown %d"), Mirror->Scans, Mirror->Plane, Mirror->bMirrorShown));
	TestEqual(TEXT("back on Mirror it scans on its first frame (before: after the old countdown)"), Mirror->Scans, First + 1);
	TestTrue(TEXT("and shows the channel again"), Mirror->bMirrorShown && FMath::IsNearlyEqual(Mirror->Plane, Seen, 0.01f));

	// A script raises the channel 1.5 m: the next frame reflects the new level.
	const int32 Before = Mirror->Scans;
	Map->SetWaterOffset(Material, 1.5f, false);
	Map->FlushWaterRebuild();
	Mirror->Tick(Frame);
	AddInfo(FString::Printf(TEXT("raised 1.5 m: %d scans, plane %.2f m"), Mirror->Scans, Mirror->Plane));
	TestEqual(TEXT("the level change is scanned on the next frame (before: at the next poll)"), Mirror->Scans, Before + 1);
	TestTrue(TEXT("the mirror is on the raised level"), FMath::IsNearlyEqual(Mirror->Plane, Seen + 1.5f, 0.05f));
	return !HasAnyErrors();
}
// AUD-28b5fa1: terrain.gd frees the reflection with its terrain. The mirror is an actor of its own (owner = the map) that
// the engine does not destroy with its owner; a map discarded in a living world left it registered.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWaterMirrorLifetimeTest, "CursedLands.Rendering.Water.MirrorLeavesWithItsMap",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWaterMirrorLifetimeTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (Context.World() && Context.World()->GetGameInstance()) { GI = Context.World()->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	World->BeginPlay();

	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[Offset + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("a map"), Map)) return false;
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(Header, false), ei::Mob(), {});
	// The mirror as the map's build spawns it (EIMapActor.cpp:4210): owned by the map, listed on it.
	FActorSpawnParameters Params;
	Params.Owner = Map;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIWaterMirror* Mirror = World->SpawnActor<AEIWaterMirror>(AEIWaterMirror::StaticClass(), FTransform::Identity, Params);
	if (!TestNotNull(TEXT("the map's mirror"), Mirror)) return false;
	Mirror->Map = Map;
	Map->WaterMirror = Mirror;
	// A mirror some other actor owns is not the map's to remove.
	AEIWaterMirror* Foreign = World->SpawnActor<AEIWaterMirror>(AEIWaterMirror::StaticClass(), FTransform::Identity, FActorSpawnParameters());
	if (!TestNotNull(TEXT("an unowned mirror"), Foreign)) return false;
	const TWeakObjectPtr<AEIWaterMirror> Watch(Mirror);
	TestTrue(TEXT("the mirror is alive before the map goes"), Watch.IsValid() && IsValid(Mirror));

	Map->Destroy();
	TestFalse(TEXT("the discarded map's mirror is gone with it (before: still registered)"), Watch.IsValid());
	TestTrue(TEXT("the unowned mirror stays"), IsValid(Foreign));
	Foreign->Destroy();
	return !HasAnyErrors();
}

#endif
