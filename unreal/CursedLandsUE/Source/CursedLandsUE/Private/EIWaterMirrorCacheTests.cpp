#if WITH_DEV_AUTOMATION_TESTS
// AUD-a510004: the Mirror water rebuilt the frustum planes and searched the water every 0.125 s poll while the camera
// and the water stood still. Godot keys its selection on the view, the plane and the water (water_reflection.gd
// _plane_key): a still view keeps the plane, and a move, a level change or a return to Mirror scans again. Real
// zone8 water.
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWaterMirrorCacheTest, "CursedLands.Rendering.Water.MirrorKeepsItsPlaneForAStillView",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWaterMirrorCacheTest::RunTest(const FString& Parameters)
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
	if (PC && World->GetFirstPlayerController() != PC) World->AddController(PC);
	if (!TestTrue(TEXT("the world's player and its camera"), PC && PC->PlayerCameraManager && World->GetFirstPlayerController() == PC)) return false;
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
	const size_t Cell = size_t(2) * size_t(T->sectorsX * 32) + size_t(87);
	const int32 Material = T->waterMat[Cell];
	if (!TestTrue(TEXT("water in the channel"), Material != 255 && FMath::IsFinite(T->water[Cell]))) return false;
	FMinimalViewInfo POV;
	POV.FOV = 60.0f;
	POV.Location = FVector(87.5 * 100.0, -(2.5 + 15.0) * 100.0, (T->water[Cell] + 25.0) * 100.0);
	POV.Rotation = (FVector(87.5 * 100.0, -2.5 * 100.0, T->water[Cell] * 100.0) - POV.Location).Rotation();
	PC->PlayerCameraManager->SetCameraCachePOV(POV);
	const float Poll = 0.2f;  // longer than the 0.125 s poll: every tick polls
	Mirror->Tick(Poll);
	const float Seen = Mirror->Plane;
	if (!TestTrue(TEXT("the mirror finds the channel"), Mirror->Scans == 1 && Mirror->bMirrorShown && FMath::IsFinite(Seen))) return false;

	// A still view: the polls keep the plane.
	for (int32 I = 0; I < 4; ++I) Mirror->Tick(Poll);
	AddInfo(FString::Printf(TEXT("still view, 4 polls: %d scans, %d kept, plane %.2f m"), Mirror->Scans, Mirror->KeptScans, Mirror->Plane));
	TestEqual(TEXT("a still view is not scanned again (before: every poll)"), Mirror->Scans, 1);
	TestEqual(TEXT("each poll kept the plane"), Mirror->KeptScans, 4);
	TestTrue(TEXT("and the mirror stays on the channel"), Mirror->bMirrorShown && Mirror->Plane == Seen);

	// The camera moves 1 m: the next poll scans.
	POV.Location += FVector(100.0, 0.0, 0.0);
	PC->PlayerCameraManager->SetCameraCachePOV(POV);
	Mirror->Tick(Poll);
	TestEqual(TEXT("a moved view scans"), Mirror->Scans, 2);
	Mirror->Tick(Poll);
	TestEqual(TEXT("and then keeps again"), Mirror->Scans, 2);

	// A script raises the channel 1.5 m with the view still: the next frame scans the new level.
	Map->SetWaterOffset(Material, 1.5f, false);
	Map->FlushWaterRebuild();
	Mirror->Tick(0.01f);
	AddInfo(FString::Printf(TEXT("raised 1.5 m: %d scans, plane %.2f m"), Mirror->Scans, Mirror->Plane));
	TestEqual(TEXT("a level change scans though the view is still"), Mirror->Scans, 3);
	TestTrue(TEXT("the mirror is on the raised level"), FMath::IsNearlyEqual(Mirror->Plane, Seen + 1.5f, 0.05f));

	// Natural and back to Mirror with the view still: it scans again.
	EIOptions::Set("gfx_water_reflections", 1);
	Mirror->Tick(0.01f);
	EIOptions::Set("gfx_water_reflections", 2);
	Mirror->Tick(0.01f);
	TestEqual(TEXT("a return to Mirror scans though the view is still"), Mirror->Scans, 4);
	return !HasAnyErrors();
}
#endif
