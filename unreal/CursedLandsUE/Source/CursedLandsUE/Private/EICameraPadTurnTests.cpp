#if WITH_DEV_AUTOMATION_TESTS
// AUD-db074d3: the field's right stick writes the camera's turn input (FieldPadTacticalStep, both seats), which only
// the Modern tick read: the Original style zoomed with the stick but never turned. camera_rig.gd feeds pad_turn into
// the Original tick's yaw as well, with Reverse X. The same input turns both styles the same way.
#include "EICameraPawn.h"
#include "Misc/App.h"
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraPadTurnTest, "CursedLands.Campaign.Camera.PadTurnsEitherStyle",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICameraPadTurnTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	const int32 Style = EIOptions::Get("camera_style"), Reverse = EIOptions::Get("camera_reverse_x");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("camera_style", Style);
		EIOptions::Set("camera_reverse_x", Reverse);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Camera = World->SpawnActor<AEICameraPawn>();
	if (!TestTrue(TEXT("map and camera"), Map && Camera)) return false;
	Camera->SetMap(Map);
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
	Camera->SetActorLocation(FVector(3200.0, -3200.0, 0.0));

	// The yaw turned by a held stick over 20 frames, the stick then let go and the view settled (the
	// camera ticks on real time, FApp's last frame). CL-658: that frame is pinned to the 33 ms the loops count on. With
	// the automation frame's own time the Original style's 400 settle ticks at 1 ms or less ended before the last turn
	// eased out (the neutral stick read -0.08 deg at 1 ms, -0.75 at 0.5 ms; seen as -0.011 and -0.020), and from 90 ms
	// the Modern turn passed 180 deg and read as the other way.
	const double FrameBefore = FApp::GetDeltaTime();
	FApp::SetDeltaTime(0.033);
	ON_SCOPE_EXIT {FApp::SetDeltaTime(FrameBefore);};
	const auto Turned = [&](int32 Modern, int32 ReverseX, float Stick)
	{
		EIOptions::Set("camera_style", Modern);
		EIOptions::Set("camera_reverse_x", ReverseX);
		Camera->SetTurnInput(0.0f);
		for (int32 I = 0; I < 400; ++I) Camera->Tick(0.033f);  // the last case's turn eased out
		const float Before = Camera->ViewYaw();
		Camera->SetTurnInput(Stick);
		for (int32 I = 0; I < 20; ++I) Camera->Tick(0.033f);
		Camera->SetTurnInput(0.0f);
		for (int32 I = 0; I < 400; ++I) Camera->Tick(0.033f);
		return FMath::FindDeltaAngleDegrees(Before, Camera->ViewYaw());
	};
	for (const int32 Modern : {1, 0})
	{
		const TCHAR* Name = Modern ? TEXT("Modern") : TEXT("Original");
		const float Right = Turned(Modern, 0, 1.0f), Back = Turned(Modern, 1, 1.0f), Still = Turned(Modern, 0, 0.0f);
		// Before (Original): 0 degrees for every stick.
		TestTrue(FString::Printf(TEXT("%s: the stick turns the view (%.2f deg)"), Name, Right), Right > 1.0f);
		TestTrue(FString::Printf(TEXT("%s: Reverse X turns it the other way (%.2f deg)"), Name, Back), Back < -1.0f);
		TestTrue(FString::Printf(TEXT("%s: a neutral stick holds it (%.3f deg)"), Name, Still), FMath::Abs(Still) < 0.01f);
	}
	return !HasAnyErrors();
}
#endif
