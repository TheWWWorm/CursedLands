#if WITH_DEV_AUTOMATION_TESTS
#include "EIUnit.h"
#include "EICameraPawn.h"
#include "EICampaignSubsystem.h"
#include "Components/CapsuleComponent.h"
#include "Components/SceneComponent.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_camera.h"
#include "EIMapActor.h"
#include "EIOrderMarks.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/SpringArmComponent.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// PAR-8b51549: the Original style's eye rides over a hill behind it and looks back down at the focus (game.exe ApplyView
// 0x40f8b0 -> ClampAboveObjects 0x40e4c0). A 64 m courtyard whose west half is a 15 m hill; the focus on the flat
// ground at (32, 32), the camera looking east from 20 m at 30 degrees, so the eye (10 m up) falls inside the hill.
// Before, the eye stayed there and the view showed the hill's inside.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraOriginalEyeTest, "CursedLands.Campaign.Camera.OriginalEyeOverHill",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICameraOriginalEyeTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const int32 OldStyle = EIOptions::Get("camera_style");
	const double RealDelta = FApp::GetDeltaTime();
	ON_SCOPE_EXIT
	{
		FApp::SetDeltaTime(RealDelta);
		EIOptions::Set("camera_style", OldStyle);
	};
	EIOptions::Set("camera_style", 0);
	FApp::SetDeltaTime(0.05);
	for (const bool bHill : {true, false})
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
		auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		ON_SCOPE_EXIT
		{
			World->EndPlay(EEndPlayReason::Quit);
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		};
		auto* Map = World->SpawnActor<AEIMapActor>();
		ei::Bytes Header(38, 0);
		const auto Put = [&Header](int At, uint32 Value)
		{
			for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
		};
		Put(0, ei::Terrain::MP_MAGIC);
		Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
		auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
		if (!TestTrue(TEXT("map and terrain"), Map && bool(Terrain))) return false;
		const int32 W = 2 * 32 + 1;
		if (!TestEqual(TEXT("the height grid"), int32(Terrain->heights.size()), W * W)) return false;
		for (int32 Y = 0; Y < W; ++Y)
			for (int32 X = 0; X < W; ++X) Terrain->heights[size_t(Y * W + X)] = bHill && X <= 22 ? 15.0f : 0.0f;
		Map->InitializeQueryFixture(std::move(Terrain), ei::Mob(), {});
		auto* Camera = World->SpawnActor<AEICameraPawn>();
		if (!TestNotNull(TEXT("Original camera"), Camera)) return false;
		Camera->SetMap(Map);
		Camera->SetPose(FVector(3200, -3200, 0), 0.0f, 2000.0f, 30.0f);
		Camera->MarkPoseRestored(30.0f);
		for (int32 I = 0; I < 3; ++I) Camera->Tick(0.05f);
		const FVector Focus = Camera->GetActorLocation();
		const FRotator Look = Camera->Arm->GetComponentRotation();
		const FVector Eye = Focus - Look.Vector() * Camera->Arm->TargetArmLength;
		const float Ground = Map->HeightAtEI(float(Eye.X) / 100.0f, -float(Eye.Y) / 100.0f) * 100.0f;
		const FString Where = bHill ? TEXT(" (hill)") : TEXT(" (flat control)");
		if (bHill)
		{
			TestEqual(TEXT("the eye was lifted") + Where, Camera->EyeLifts, 1);
			TestTrue(FString::Printf(TEXT("the eye over the hill (%.1f m, ground %.1f m)"), Eye.Z / 100.0, Ground / 100.0f), Eye.Z >= Ground);
			// It stays where it was across (17.3 m behind the focus) and looks at the focus, steeper than 30 degrees.
			TestTrue(FString::Printf(TEXT("the same place across (%.2f m)"), FVector::Dist2D(Eye, Focus) / 100.0),
				FMath::IsNearlyEqual(FVector::Dist2D(Eye, Focus), 2000.0 * FMath::Cos(FMath::DegreesToRadians(30.0)), 5.0));
			TestTrue(FString::Printf(TEXT("tilted down to the focus (%.1f degrees)"), -Look.Pitch), -Look.Pitch > 30.5f);
		}
		else
		{
			TestEqual(TEXT("nothing lifted") + Where, Camera->EyeLifts, 0);
			TestTrue(FString::Printf(TEXT("the plain pitch (%.1f)"), -Look.Pitch), FMath::IsNearlyEqual(-Look.Pitch, 30.0f, 0.1f));
		}
	}
	return true;
}

// AUD-c315013: an Original-style load keeps the saved distance and pitch; the first tick used to put the style's
// start (30 m at 45 degrees) over them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraRestoredPoseTest, "CursedLands.Campaign.Camera.RestoredOriginalPose",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICameraRestoredPoseTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	const int32 OldStyle = EIOptions::Get("camera_style");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("camera_style", OldStyle);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	EIOptions::Set("camera_style", 0);  // Original
	auto* Map = World->SpawnActor<AEIMapActor>();
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("map and terrain"), Map && bool(Terrain))) return false;
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob(), {});
	const auto Loaded = [&](bool bRestored, float& OutDistance, float& OutPitch)
	{
		auto* Camera = World->SpawnActor<AEICameraPawn>();
		if (!Camera) return false;
		Camera->SetMap(Map);
		Camera->SetPose(FVector(1000, -1000, 0), 30.0f, 1500.0f, 60.0f);  // a saved Original pose: 15 m at 60 degrees
		if (bRestored) Camera->MarkPoseRestored(60.0f);
		Camera->Tick(0.016f);
		FVector At;
		float Yaw;
		Camera->GetPose(At, Yaw, OutDistance, OutPitch);
		Camera->Destroy();
		return true;
	};
	float Distance = 0, Pitch = 0;
	if (!TestTrue(TEXT("unmarked control"), Loaded(false, Distance, Pitch))) return false;
	TestEqual(TEXT("without the mark the first tick puts the style's start distance"), Distance, ei::camera::DefaultDistance * 100.0f, 1.0f);
	if (!TestTrue(TEXT("restored camera"), Loaded(true, Distance, Pitch))) return false;
	TestEqual(TEXT("the saved distance stays"), Distance, 1500.0f, 1.0f);
	TestEqual(TEXT("the saved pitch stays"), Pitch, 60.0f, 0.5f);
	return !HasAnyErrors();
}

// CL-256: the original camera tilts between the CD 1.06 release's 30 and 60 degrees (game.exe's own 20 / 80 were
// the GOG release's): the camera tick clamps a pose outside them on its first frame.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraCdPitchTest, "CursedLands.Campaign.Camera.CdPitchRange",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICameraCdPitchTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	const int32 OldStyle = EIOptions::Get("camera_style");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("camera_style", OldStyle);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	EIOptions::Set("camera_style", 0);  // Original
	auto* Map = World->SpawnActor<AEIMapActor>();
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("map and terrain"), Map && bool(Terrain))) return false;
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob(), {});
	const auto Pitched = [&](float Saved)
	{
		auto* Camera = World->SpawnActor<AEICameraPawn>();
		if (!Camera) return -1.0f;
		Camera->SetMap(Map);
		Camera->SetPose(FVector(1000, -1000, 0), 30.0f, 1500.0f, Saved);
		Camera->MarkPoseRestored(Saved);
		Camera->Tick(0.016f);
		FVector At;
		float Yaw, Distance, Pitch;
		Camera->GetPose(At, Yaw, Distance, Pitch);
		Camera->Destroy();
		return Pitch;
	};
	TestEqual(TEXT("a pose inside the range keeps its pitch"), Pitched(45.0f), 45.0f, 0.5f);
	TestEqual(TEXT("the camera tilts no steeper than 60 degrees"), Pitched(75.0f), 60.0f, 0.5f);
	TestEqual(TEXT("nor flatter than 30 degrees"), Pitched(25.0f), 30.0f, 0.5f);
	return !HasAnyErrors();
}

// CL-255: the original camera turns and tilts at the CD 1.06 release's speeds (rotate 0.15, pitch 0.0015): a tilt
// key held a tenth of a second turns the view by a few degrees. With game.exe's own 1.0 the tilt jumped to its
// limit at once and a turn swept 52 degrees.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraCdSpeedTest, "CursedLands.Campaign.Camera.CdSpeeds",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICameraCdSpeedTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	const int32 OldStyle = EIOptions::Get("camera_style"), OldPower = EIOptions::Get("power_kbd"), OldTurn = EIOptions::Get("cam_rotate_speed");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("camera_style", OldStyle);
		EIOptions::Set("power_kbd", OldPower);
		EIOptions::Set("cam_rotate_speed", OldTurn);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	EIOptions::Set("camera_style", 0);  // Original
	EIOptions::Set("power_kbd", 25);  // the keyboard power 0.5
	EIOptions::Set("cam_rotate_speed", 50);  // the GH-235 row at its midpoint: the original's rates
	auto* Map = World->SpawnActor<AEIMapActor>();
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("map and terrain"), Map && bool(Terrain))) return false;
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob(), {});
	// Ctrl with a key held for 0.1 s: X turns, Y tilts. Returns the yaw and pitch it moved, in degrees.
	const auto Held = [&](const FVector2D& Keys, float& OutYaw, float& OutPitch)
	{
		auto* Camera = World->SpawnActor<AEICameraPawn>();
		if (!Camera) return false;
		Camera->SetMap(Map);
		Camera->SetPose(FVector(1000, -1000, 0), 30.0f, 1500.0f, 45.0f);
		Camera->MarkPoseRestored(45.0f);
		Camera->Tick(0.001f);
		const float Yaw0 = Camera->ViewYaw(), Pitch0 = Camera->OriginalPitch();
		FEIOriginalCameraInput In;
		In.Keys = Keys;
		In.bModifier = true;
		Camera->SetOriginalInput(In);
		// The original camera steps by real time (FApp's delta, as the paused and accelerated game).
		const double RealDelta = FApp::GetDeltaTime();
		FApp::SetDeltaTime(0.1);
		Camera->Tick(0.1f);
		FApp::SetDeltaTime(RealDelta);
		OutYaw = FMath::Abs(FMath::FindDeltaAngleDegrees(Yaw0, Camera->ViewYaw()));
		OutPitch = FMath::Abs(Camera->OriginalPitch() - Pitch0);
		Camera->Destroy();
		return true;
	};
	float Yaw = 0, Pitch = 0;
	if (!TestTrue(TEXT("turn key"), Held(FVector2D(1, 0), Yaw, Pitch))) return false;
	// 0.5 x 0.15 rad a 55 ms tick: 7.8 degrees in 0.1 s.
	TestTrue(FString::Printf(TEXT("a turn key turns 7.8 degrees in 0.1 s (%.2f)"), Yaw), FMath::IsNearlyEqual(Yaw, 7.81f, 0.5f));
	if (!TestTrue(TEXT("tilt key"), Held(FVector2D(0, 1), Yaw, Pitch))) return false;
	// 0.5 x 50 x 0.0015 rad a tick: 3.9 degrees in 0.1 s, far inside the 30 .. 60 range.
	TestTrue(FString::Printf(TEXT("a tilt key tilts 3.9 degrees in 0.1 s (%.2f)"), Pitch), FMath::IsNearlyEqual(Pitch, 3.91f, 0.5f));
	EIOptions::Set("power_kbd", ei::options::platformDefaults(false).at("power_kbd"));
	if (!TestTrue(TEXT("fresh profile turn key"), Held(FVector2D(1, 0), Yaw, Pitch))) return false;
	// Fresh CD profile: 0.46 x 0.15 radians per 55 ms tick, for a 100 ms key hold.
	TestTrue(FString::Printf(TEXT("fresh keyboard power turns 7.19 degrees (%.2f)"), Yaw), FMath::IsNearlyEqual(Yaw, 7.19f, 0.2f));
	return !HasAnyErrors();
}

// CL-257: the original camera keeps the CD 1.06 release's distances: the wheel stops at the soft 50 m, and a view
// past it (a saved pose, a key zoom up to the hard 70 m) springs back to 50. game.exe's own 100 m soft maximum lay
// beyond its 80 m hard limit, so the port had no spring from above.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraCdDistanceTest, "CursedLands.Campaign.Camera.CdDistances",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICameraCdDistanceTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	const int32 OldStyle = EIOptions::Get("camera_style"), OldFar = EIOptions::Get("gfx_far_view"), OldMouse = EIOptions::Get("power_mouse");
	const double RealDelta = FApp::GetDeltaTime();
	ON_SCOPE_EXIT
	{
		FApp::SetDeltaTime(RealDelta);
		EIOptions::Set("camera_style", OldStyle);
		EIOptions::Set("gfx_far_view", OldFar);
		EIOptions::Set("power_mouse", OldMouse);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	EIOptions::Set("camera_style", 0);  // Original
	EIOptions::Set("gfx_far_view", 1);  // the pose setters' 72 m
	EIOptions::Set("power_mouse", 50);  // the mouse power 1
	auto* Map = World->SpawnActor<AEIMapActor>();
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("map and terrain"), Map && bool(Terrain))) return false;
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob(), {});
	auto* Camera = World->SpawnActor<AEICameraPawn>();
	if (!TestNotNull(TEXT("camera"), Camera)) return false;
	Camera->SetMap(Map);
	FApp::SetDeltaTime(0.1);
	Camera->Tick(0.1f);
	const auto DistanceM = [Camera]
	{
		FVector At;
		float Yaw, Distance, Pitch;
		Camera->GetPose(At, Yaw, Distance, Pitch);
		return Distance / 100.0f;
	};
	// A pose 65 m out: one 0.1 s step pulls it 15 x 1.1 / 20 x 1.82 = 1.5 m in, and it settles at 50 m.
	Camera->SetPose(FVector(1000, -1000, 0), 30.0f, 6500.0f, 45.0f);
	Camera->Tick(0.1f);
	const float After = DistanceM();
	TestTrue(FString::Printf(TEXT("a view past the soft maximum springs back (65 -> %.2f m)"), After), After < 64.0f && After > 63.0f);
	for (int32 Step = 0; Step < 60; ++Step) Camera->Tick(0.1f);
	TestEqual(TEXT("and settles at 50 m"), DistanceM(), 50.0f, 0.05f);
	// The wheel stops at the soft range: five notches out from 45 m reach 50 m, not 57.
	Camera->SetPose(FVector(1000, -1000, 0), 30.0f, 4500.0f, 45.0f);
	Camera->Zoom(-5.0f);
	TestEqual(TEXT("the wheel stops at 50 m"), DistanceM(), 50.0f, 0.05f);
	return !HasAnyErrors();
}

// GH-234: the modern camera follows a walkable deck (a bridge) like the terrain, but a camera already
// under the deck stays on the ground below it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraBridgeDeckTest, "CursedLands.Campaign.Camera.BridgeDeck",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICameraBridgeDeckTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};

	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Camera = World->SpawnActor<AEICameraPawn>();
	if (!TestTrue(TEXT("map and camera"), Map && Camera)) return false;
	Camera->SetMap(Map);

	// A 4 x 4 m floor model (the floor rider fixture's), placed 3 m up: a deck over flat ground.
	auto Model = std::make_shared<ei::FigModel>();
	ei::FigModel::Part Deck;
	Deck.name = "base_deck";
	Deck.hasFig = true;
	Deck.fig.n = 8;
	Deck.fig.data.resize(40 + 8 * 40, 0);
	float Bounds[80] = {};
	for (int Index = 0; Index < 8; ++Index)
	{
		Bounds[24 + 3 * Index] = Bounds[25 + 3 * Index] = -2.f;
		Bounds[48 + 3 * Index] = Bounds[49 + 3 * Index] = 2.f;
		Bounds[50 + 3 * Index] = (Index & 2) ? 30.f : 1.f;
		Bounds[72 + Index] = 3.f;
	}
	FMemory::Memcpy(Deck.fig.data.data() + 40, Bounds, sizeof(Bounds));
	Model->parts.push_back(std::move(Deck));
	ei::MobObject Bridge;
	Bridge.kind = "OBJECT";
	Bridge.templ = "test_bridge";
	Bridge.nid = 42;
	Bridge.position = {8, 6, 3};
	ei::Mob Mob;
	Mob.objects = {Bridge};
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("flat decoded fixture terrain"), bool(Terrain))) return false;
	Terrain->maxAltitude = 64.0f;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	Map->InitializeQueryFixture(std::move(Terrain), Mob, {{"test_bridge", Model}});

	const float Top = Map->StandableHeightAtEI(8, 6) * 100.0f;
	if (!TestTrue(FString::Printf(TEXT("the deck stands over the ground (%.1f cm)"), Top), Top > 250.0f)) return false;
	const float X = 800.0f, Y = -600.0f;  // EI (8, 6)
	TestEqual(TEXT("a camera on the deck follows the deck"), Camera->WalkGround(X, Y, Top), Top, 1.0f);
	TestEqual(TEXT("a camera coming up a bank just below the deck takes it"), Camera->WalkGround(X, Y, Top - 120.0f), Top, 1.0f);
	TestEqual(TEXT("a camera under the deck stays on the ground"), Camera->WalkGround(X, Y, 0.0f), 0.0f, 1.0f);
	TestEqual(TEXT("off the deck the ground is the terrain"), Camera->WalkGround(X + 1000.0f, Y, Top), 0.0f, 1.0f);
	TestEqual(TEXT("dry ground: no water lifts the focus"), Camera->WalkGround(X + 1000.0f, Y, 0.0f), 0.0f, 1.0f);

	// GH-269: the selection triangle under a unit on the deck sits on the deck, and under one below it on the ground.
	auto* Marks = World->SpawnActor<AEIOrderMarks>();
	if (!TestNotNull(TEXT("order marks"), Marks)) return false;
	const float DeckM = Top / 100.0f;
	TestEqual(TEXT("a unit on the deck marks the deck"), Marks->StandGroundAt(8, 6, DeckM), DeckM, 0.01f);
	TestEqual(TEXT("a unit under the deck marks the ground"), Marks->StandGroundAt(8, 6, 0.0f), 0.0f, 0.01f);
	TestEqual(TEXT("a unit off the deck marks the terrain"), Marks->StandGroundAt(18, 6, DeckM), 0.0f, 0.01f);
	return true;
}

// AUD-d8be977: the save keeps one angle, the modern tilt or the original pitch. An original record's 60 degrees opened
// in the modern style became the +20 tilt limit (camera_rig.gd gives a record without a tilt the neutral one), and a
// modern view saved at its +20 limit was read as an original pitch.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraCrossStylePoseTest, "CursedLands.Campaign.Camera.CrossStylePose",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICameraCrossStylePoseTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	const int32 OldStyle = EIOptions::Get("camera_style");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("camera_style", OldStyle);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("map and terrain"), Map && bool(Terrain))) return false;
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob(), {});
	const auto Load = [&](int32 Style, float Saved)
	{
		EIOptions::Set("camera_style", Style);
		auto* Camera = World->SpawnActor<AEICameraPawn>();
		if (!Camera) return -999.0f;
		Camera->SetMap(Map);
		Camera->SetPose(FVector(1000, -1000, 0), 30.0f, 1500.0f, Saved);
		Camera->MarkPoseRestored(Saved);
		Camera->Tick(0.016f);
		FVector At;
		float Yaw, Distance, Angle;
		Camera->GetPose(At, Yaw, Distance, Angle);
		Camera->Destroy();
		return Angle;
	};
	TestEqual(TEXT("an original 60 degree save opens in the modern style at the neutral tilt (before: +20)"), Load(1, 60.0f), 0.0f, 0.01f);
	TestEqual(TEXT("a modern save at its +20 limit stays a +20 tilt"), Load(1, 20.0f), 20.0f, 0.01f);
	TestEqual(TEXT("a modern save in the modern style keeps its tilt"), Load(1, -12.0f), -12.0f, 0.01f);
	// Opened in the original style, a modern +20 record is converted from the modern view (before: read as pitch 20
	// and clamped to 30).
	const float Pitch = Load(0, 20.0f);
	TestTrue(TEXT("a modern +20 record opened in the original style is converted from that view, steeper than the 30 degree floor"), Pitch > ei::camera::MinPitch + 0.5f && Pitch <= ei::camera::MaxPitch);
	AddInfo(FString::Printf(TEXT("converted pitch %.2f"), Pitch));
	TestEqual(TEXT("an original 45 degree save keeps its pitch"), Load(0, 45.0f), 45.0f, 0.5f);
	return !HasAnyErrors();
}
// AUD-5f9f6be: a jump (the minimap's Follow(nullptr) + Focus, the guest's GuestLookAt) stops the pan it interrupts;
// the eased pan velocity used to carry the view on past the chosen point after the keys were released.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraFocusStopsPanTest, "CursedLands.Campaign.Camera.FocusStopsPan",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

// AUD-473ff41: the Original style follows a unit's own height, as the original's update (FUN_0040fb30: the tracked
// object's stored z, a tenth of the way each tick); it had put the focus on the terrain under a unit on a bridge.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraFollowHeightTest, "CursedLands.Campaign.Camera.OriginalFollowHeight",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICameraFollowHeightTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	const int32 OldStyle = EIOptions::Get("camera_style");
	const double RealDelta = FApp::GetDeltaTime();
	ON_SCOPE_EXIT
	{
		FApp::SetDeltaTime(RealDelta);
		EIOptions::Set("camera_style", OldStyle);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("map and terrain"), Map && bool(Terrain))) return false;
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob(), {});
	EIOptions::Set("camera_style", 0);
	auto* Camera = World->SpawnActor<AEICameraPawn>();
	if (!TestNotNull(TEXT("Original camera"), Camera)) return false;
	Camera->SetMap(Map);
	Camera->SetPose(FVector(3000, -3000, 0), 30.0f, 1500.0f, 45.0f);
	Camera->MarkPoseRestored(45.0f);
	FApp::SetDeltaTime(0.05);
	const auto Step = [&](int32 Frames) { for (int32 I = 0; I < Frames; ++I) Camera->Tick(0.05f); };
	Step(2);
	const float Ground = float(Camera->GetActorLocation().Z);
	// A unit standing 4 m above the terrain (a bridge deck); a plain actor stands in for it.
	AActor* Unit = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("the followed unit"), Unit)) return false;
	Unit->SetRootComponent(NewObject<USceneComponent>(Unit));
	const float Deck = Ground + 400.0f;
	Unit->SetActorLocation(FVector(3000, -3000, Deck));
	Camera->Follow(Unit);
	Step(1);
	const float First = float(Camera->GetActorLocation().Z);
	TestTrue(FString::Printf(TEXT("one frame: part of the way up (%.1f between %.1f and %.1f)"), First, Ground, Deck),
		First > Ground + 1.0f && First < Deck - 1.0f);
	Step(80);
	const float Settled = float(Camera->GetActorLocation().Z);
	TestTrue(FString::Printf(TEXT("followed: the focus at the unit's height (%.1f, unit %.1f; before: the terrain %.1f)"), Settled, Deck, Ground),
		FMath::Abs(Settled - Deck) < 5.0f);
	// Control: following ends, the view returns to the terrain under it.
	Camera->Follow(nullptr);
	Step(80);
	TestTrue(FString::Printf(TEXT("not following: the terrain again (%.1f, terrain %.1f)"), Camera->GetActorLocation().Z, Ground),
		FMath::Abs(float(Camera->GetActorLocation().Z) - Ground) < 5.0f);
	// PAR-b6e8306: a unit's actor location is its capsule centre (AEIUnit's 45 x 90 capsule). Followed on flat ground,
	// the focus settles on its feet, where the free camera's terrain is (before: 0.9 m higher, so following bobbed the view).
	AActor* Standing = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("a unit with a capsule"), Standing)) return false;
	auto* Capsule = NewObject<UCapsuleComponent>(Standing);
	Capsule->InitCapsuleSize(45.0f, 90.0f);
	Standing->SetRootComponent(Capsule);
	Capsule->RegisterComponent();
	Standing->SetActorLocation(FVector(3000, -3000, Ground + 90.0f));
	Camera->Follow(Standing);
	Step(80);
	const float OnFeet = float(Camera->GetActorLocation().Z);
	TestTrue(FString::Printf(TEXT("PAR-b6e8306: following a standing unit keeps the free camera's height (%.1f, terrain %.1f; before: %.1f)"),
		OnFeet, Ground, Ground + 90.0f), FMath::Abs(OnFeet - Ground) < 5.0f);
	Camera->Follow(nullptr);
	Step(80);
	TestTrue(TEXT("and letting it go does not move the focus"), FMath::Abs(float(Camera->GetActorLocation().Z) - OnFeet) < 5.0f);
	Standing->Destroy();
	Camera->Destroy();
	Unit->Destroy();
	return !HasAnyErrors();
}

bool FEICameraFocusStopsPanTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	const int32 OldStyle = EIOptions::Get("camera_style");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("camera_style", OldStyle);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("map and terrain"), Map && bool(Terrain))) return false;
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob(), {});
	for (const int32 Style : {0, 1})
	{
		const FString Label = Style == 0 ? TEXT("Original") : TEXT("Modern");
		EIOptions::Set("camera_style", Style);
		auto* Camera = World->SpawnActor<AEICameraPawn>();
		if (!TestNotNull(Label + TEXT(" camera"), Camera)) return false;
		Camera->SetMap(Map);
		Camera->SetPose(FVector(3000, -3000, 0), 30.0f, 1500.0f, 45.0f);
		Camera->MarkPoseRestored(45.0f);
		const double RealDelta = FApp::GetDeltaTime();
		FApp::SetDeltaTime(0.05);
		const auto Step = [&](int32 Frames) { for (int32 I = 0; I < Frames; ++I) Camera->Tick(0.05f); };
		Step(1);
		// Pan right for half a second, as a held key.
		FEIOriginalCameraInput Held;
		Held.Keys = FVector2D(1, 0);
		if (Style == 0) Camera->SetOriginalInput(Held); else Camera->SetPanInput(FVector2D(1, 0));
		Step(10);
		const FVector Before = Camera->GetActorLocation();
		Camera->SetOriginalInput(FEIOriginalCameraInput());
		Camera->SetPanInput(FVector2D::ZeroVector);
		const FVector Goal(1500, -4500, 0);
		Camera->Follow(nullptr);
		Camera->Focus(Goal);
		Step(10);
		FApp::SetDeltaTime(RealDelta);
		const FVector After = Camera->GetActorLocation();
		TestTrue(Label + FString::Printf(TEXT(" panned before the jump (%.0f, %.0f)"), Before.X, Before.Y),
			FVector::Dist2D(Before, FVector(3000, -3000, 0)) > 50.0);
		TestTrue(Label + FString::Printf(TEXT(" stays on the chosen point after the jump (off by %.1f cm)"), FVector::Dist2D(After, Goal)),
			FVector::Dist2D(After, Goal) < 1.0);
		Camera->Destroy();
	}
	return !HasAnyErrors();
}
// PAR-1c36fa8: CameraRig.set_pose on a load sets _zone_view_initialized (camera_rig.gd:231-237), so the next village
// entry keeps the player's view unless village_start_view is on (:337-338). The port's load put the pose back without
// it, so the first village after a load reset the distance and angle.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraLoadedPoseSetsRunViewTest, "CursedLands.Campaign.Camera.LoadedPoseSetsRunView",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICameraLoadedPoseSetsRunViewTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
		if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	UEICampaignSubsystem* Campaign = GI->GetSubsystem<UEICampaignSubsystem>();
	const bool bWas = Campaign && Campaign->bZoneViewInitialized;
	ON_SCOPE_EXIT {if (Campaign) Campaign->bZoneViewInitialized = bWas; World->DestroyWorld(false); if (GEngine->GetWorldContextFromWorld(World)) GEngine->DestroyWorldContext(World);};
	auto* Camera = World->SpawnActor<AEICameraPawn>();
	if (!TestTrue(TEXT("a camera and the run's campaign"), Camera && Campaign)) return false;
	Campaign->bZoneViewInitialized = false;  // a fresh start, then a load
	Camera->RestoreSavedPose(FVector(1000, -2000, 0), 30.0f, 1800.0f, 10.0f);
	TestTrue(TEXT("the loaded view marks the run's view as set (before: not)"), Campaign->bZoneViewInitialized);
	FVector At; float Yaw, Distance, Tilt;
	Camera->GetPose(At, Yaw, Distance, Tilt);
	TestEqual(TEXT("the saved distance is put back"), Distance, 1800.0f, 1.0f);
	TestTrue(TEXT("the first tick keeps it"), Camera->StyleStarted());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICameraFollowOffTest, "CursedLands.Campaign.Camera.ModernFollowOffDetaches",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ServerContext |
	 EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICameraFollowOffTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const int32 OldStyle = EIOptions::Get("camera_style"), OldFollow = EIOptions::Get("cam_follow");
	const double RealDelta = FApp::GetDeltaTime();
	ON_SCOPE_EXIT
	{
		FApp::SetDeltaTime(RealDelta);
		EIOptions::Set("camera_style", OldStyle);
		EIOptions::Set("cam_follow", OldFollow);
	};
	EIOptions::Set("camera_style", 1);  // Modern
	EIOptions::Set("cam_follow", 1);
	FApp::SetDeltaTime(0.05);
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated camera world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("map and terrain"), Map && bool(Terrain))) return false;
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob(), {});
	auto* Camera = World->SpawnActor<AEICameraPawn>();
	auto* Hero = World->SpawnActor<AEIUnit>(FVector(3000, -3000, 100), FRotator::ZeroRotator);
	if (!TestTrue(TEXT("a camera and a hero"), Camera && Hero)) return false;
	Camera->SetMap(Map);
	Camera->SetActorLocation(FVector(3200, -3200, 0));
	for (int32 I = 0; I < 3; ++I) Camera->Tick(0.05f);  // the style is taken up
	const auto Ticks = [&](int32 N) { for (int32 I = 0; I < N; ++I) Camera->Tick(0.05f); };
	Camera->Follow(Hero);
	TestTrue(TEXT("with the option on the hero is attached"), Camera->IsFollowing());
	Hero->SetActorLocation(FVector(4000, -4000, 100));
	Ticks(40);
	TestTrue(TEXT("and the camera goes with him"), FVector::Dist2D(Camera->GetActorLocation(), Hero->GetActorLocation()) < 100.0);
	EIOptions::Set("cam_follow", 0);
	const FVector Held = Camera->GetActorLocation();
	Hero->SetActorLocation(FVector(1500, -1500, 100));
	Ticks(40);
	TestTrue(TEXT("turning follow off stops the attached camera (before: it went on to the hero)"),
		FVector::Dist2D(Camera->GetActorLocation(), Held) < 1.0);
	// One-shot centring with follow off: the view goes to the hero once and stays unattached.
	Camera->Follow(Hero);
	TestFalse(TEXT("with the option off a new target is not attached"), Camera->IsFollowing());
	Ticks(60);
	TestTrue(TEXT("but the view centres on him"), FVector::Dist2D(Camera->GetActorLocation(), Hero->GetActorLocation()) < 100.0);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMapWaveClockTest, "CursedLands.Campaign.Ambient.ClockRunsWithWindOff",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMapWaveClockTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine context registry"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	auto* Map = World->SpawnActor<AEIMapActor>();
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value)
	{
		for (int Index = 0; Index < 4; ++Index) Header[At + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("map and terrain"), Map && bool(Terrain))) return false;
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob(), {});
	Map->bVertexWaves = false;  // the zone loaded with the wind option off
	const int32 Start = Map->Waves.ticks;
	for (int32 I = 0; I < 40; ++I) Map->Tick(0.056f);  // a little over one logic tick each
	TestTrue(FString::Printf(TEXT("the wave clock ran with the wind off (%d ticks; before: none)"), Map->Waves.ticks - Start),
		Map->Waves.ticks - Start >= 40);
	return !HasAnyErrors();
}
#endif
