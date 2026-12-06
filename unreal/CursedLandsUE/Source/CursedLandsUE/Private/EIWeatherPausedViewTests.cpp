#if WITH_DEV_AUTOMATION_TESTS
// AUD-a12b089: the campaign camera moves while the game is paused, but the rain and snow actor did not tick in a
// pause, and its tick is what centres the drop grid on the eye and sets the flakes' view axes: panning a paused game
// left the storm round the old eye until play resumed. It now ticks in a pause, holding the storm's clock (Godot's
// weather clock stops with the world while rain_snow.gd reads the current camera).
#include "EIRainSnow.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWeatherPausedViewTest, "CursedLands.Campaign.Weather.PausedStormFollowsTheCamera",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWeatherPausedViewTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
			{
				GI = Existing->GetGameInstance();
				break;
			}
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	if (GI) World->SetGameInstance(GI);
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
	AEIRainSnow* Weather = World->SpawnActor<AEIRainSnow>();
	if (!TestNotNull(TEXT("weather"), Weather)) return false;
	Weather->Setup(1, true);
	Weather->Force(1);

	FMinimalViewInfo POV;
	POV.FOV = 60.0f;
	POV.Location = FVector(1000.0, 2000.0, 1500.0);
	PC->PlayerCameraManager->SetCameraCachePOV(POV);
	// The engine's tick gate (FTickTaskLevel: in a pause only a tick function marked bTickEvenWhenPaused runs).
	const auto TickWorld = [&](float Seconds)
	{
		for (float T = 0.0f; T < Seconds; T += 0.05f)
			if (!World->IsPaused() || Weather->PrimaryActorTick.bTickEvenWhenPaused) Weather->Tick(0.05f);
	};
	TickWorld(0.5f);
	if (!TestTrue(TEXT("it rains round the eye"), Weather->Grid && Weather->Grid->GetComponentLocation().Equals(POV.Location, 1.0))) return false;

	// Paused, the camera pans 30 m.
	World->GetWorldSettings()->SetPauserPlayerState(World->SpawnActor<APlayerState>());
	if (!TestTrue(TEXT("the world is paused"), World->IsPaused())) return false;
	const int32 Ticks = Weather->Ticks;
	const float Now = Weather->ViewNow;
	POV.Location += FVector(3000.0, 0.0, 0.0);
	PC->PlayerCameraManager->SetCameraCachePOV(POV);
	TickWorld(0.5f);
	const FVector Grid = Weather->Grid->GetComponentLocation();
	AddInfo(FString::Printf(TEXT("paused: grid at %s, eye at %s, ticks %d -> %d"), *Grid.ToString(), *POV.Location.ToString(), Ticks, Weather->Ticks));
	TestTrue(TEXT("the drops follow the paused camera (before: round the old eye)"), Grid.Equals(POV.Location, 1.0));
	TestEqual(TEXT("the storm's clock holds"), Weather->Ticks, Ticks);
	TestEqual(TEXT("and its published time"), Weather->ViewNow, Now);
	return !HasAnyErrors();
}
#endif
