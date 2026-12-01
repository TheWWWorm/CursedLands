#if WITH_DEV_AUTOMATION_TESTS
// AUD-08f8a3d: a touch pan moved the focus directly, and the Original tick keeps a village's circle only while its keys
// or mouse pan, so a finger could take the view outside it; a pinch used the Modern range in both styles (a 45 m
// ceiling with Far view off for the Original's 70 m). camera_rig.gd touch_gesture clamps the pan to the circle and
// takes the style's range.
#include "EICameraPawn.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_camera.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraTouchRangeTest, "CursedLands.Campaign.Camera.TouchKeepsStyleLimits",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICameraTouchRangeTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	const int32 Style = EIOptions::Get("camera_style");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("camera_style", Style);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Camera = World->SpawnActor<AEICameraPawn>();
	if (!TestTrue(TEXT("map and camera"), Map && Camera)) return false;
	Camera->SetMap(Map);
	// Flat ground, 64 x 64 cells.
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("flat fixture terrain"), bool(Terrain))) return false;
	Terrain->maxAltitude = 64.0f;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob{}, {});

	const auto FromCentre = [&]()
	{
		const FVector P = Camera->GetActorLocation();
		return float(FVector2D(P.X / 100.0 - 20.0, -P.Y / 100.0 - 20.0).Size());
	};
	for (const int32 Modern : {0, 1})
	{
		EIOptions::Set("camera_style", Modern);
		const TCHAR* Name = Modern ? TEXT("Modern") : TEXT("Original");
		// A village circle of 10 m round EI (20, 20); the focus 9.95 m out, a finger dragging it 1 m further.
		Camera->SetLookLimit(ei::controls::Circle{20.0f, 20.0f, 10.0f});
		Camera->SetActorLocation(FVector(2995.0, -2000.0, 0.0));
		Camera->TouchApply(FVector2D(100.0, 0.0), 0.0f, 0.0f);
		// Before (Original): 10.95 m, outside the circle.
		TestTrue(FString::Printf(TEXT("%s: the pan stays in the village circle (%.2f m)"), Name, FromCentre()), FromCentre() <= 10.01f);
		// A village pinch out stops at the village's 30 m (Original) or the Modern ceiling.
		Camera->SetDistance(2000.0f);
		Camera->TouchApply(FVector2D::ZeroVector, 4.0f, 0.0f);
		const float VillageMax = Modern ? Camera->MaxDistance : ei::camera::VillageDistance.maxLimit * 100.0f;
		TestEqual(FString::Printf(TEXT("%s: a village pinch stops at its limit"), Name), Camera->GetCameraDistance(), VillageMax, 1.0f);

		// The field: no circle.
		Camera->SetLookLimit(ei::controls::Circle{});
		Camera->SetDistance(3000.0f);
		Camera->TouchApply(FVector2D::ZeroVector, 2.0f, 0.0f);
		const float FieldMax = Modern ? Camera->MaxDistance : ei::camera::FieldDistance.maxLimit * 100.0f;
		TestEqual(FString::Printf(TEXT("%s: 30 m pinched out by 2"), Name), Camera->GetCameraDistance(), FMath::Min(6000.0f, FieldMax), 1.0f);
		Camera->TouchApply(FVector2D::ZeroVector, 3.0f, 0.0f);
		// Before (Original): the Modern 45 m with Far view off.
		TestEqual(FString::Printf(TEXT("%s: the field pinch stops at the style's maximum"), Name), Camera->GetCameraDistance(), FieldMax, 1.0f);
		Camera->TouchApply(FVector2D::ZeroVector, 0.01f, 0.0f);
		const float FieldMin = Modern ? Camera->MinDistance : ei::camera::FieldDistance.min * 100.0f;
		TestEqual(FString::Printf(TEXT("%s: a pinch in stops at the style's minimum"), Name), Camera->GetCameraDistance(), FieldMin, 1.0f);
	}
	return !HasAnyErrors();
}
#endif
