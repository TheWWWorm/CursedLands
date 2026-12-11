#if WITH_DEV_AUTOMATION_TESTS
// CL-544: the In background option (background_mode, the EID3D renderer's background limit and pause). Behind another
// window the game caps its frame rate or, in a single-player campaign, pauses; in front again it has the limit it had
// and only the pause it took itself is lifted.
#include "EIBackgroundMode.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBackgroundModeTest, "CursedLands.Campaign.Window.BackgroundCapAndPause",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIBackgroundModeTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const auto& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
			{
				Game = Existing->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance"), Game)) return false;
	UEIBackgroundSubsystem* Background = Game->GetSubsystem<UEIBackgroundSubsystem>();
	if (!TestNotNull(TEXT("the background subsystem"), Background)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	const float FrontFps = GEngine->GetMaxFPS();
	const int32 Mode = EIOptions::Get("background_mode");
	ON_SCOPE_EXIT
	{
		Background->ApplyTo(World, nullptr, true);
		EIOptions::Set("background_mode", Mode);
		GEngine->SetMaxFPS(FrontFps);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	APlayerController* PC = World->SpawnActor<APlayerController>();
	if (!TestNotNull(TEXT("a player"), PC)) return false;
	PC->InitPlayerState();
	if (!TestNotNull(TEXT("its player state (the pauser)"), PC->PlayerState.Get())) return false;

	// Keep running (the default): nothing changes behind another window.
	GEngine->SetMaxFPS(0.0f);
	EIOptions::Set("background_mode", 0);
	Background->ApplyTo(World, PC, false);
	TestEqual(TEXT("keep running: no cap"), GEngine->GetMaxFPS(), 0.0f);
	TestFalse(TEXT("keep running: no pause"), World->IsPaused());
	Background->ApplyTo(World, PC, true);

	// A limit: capped behind, the window's own limit back in front.
	EIOptions::Set("background_mode", 2);
	Background->ApplyTo(World, PC, false);
	TestEqual(TEXT("limit to 30 behind another window"), GEngine->GetMaxFPS(), 30.0f);
	TestFalse(TEXT("a limit does not pause"), World->IsPaused());
	Background->ApplyTo(World, PC, false);  // Slate may report the same state twice
	Background->ApplyTo(World, PC, true);
	TestEqual(TEXT("in front: no cap again"), GEngine->GetMaxFPS(), 0.0f);
	GEngine->SetMaxFPS(20.0f);  // a lower front limit is never raised
	Background->ApplyTo(World, PC, false);
	TestEqual(TEXT("never above the front limit"), GEngine->GetMaxFPS(), 20.0f);
	Background->ApplyTo(World, PC, true);
	TestEqual(TEXT("the front limit is kept"), GEngine->GetMaxFPS(), 20.0f);
	GEngine->SetMaxFPS(0.0f);

	// A limit set while behind another window (the options' fps_limit applied during an alt-tab, the graphics test
	// giving its limit back) is the front one when the window returns. Before: the limit saved on leaving came back.
	Background->ApplyTo(World, PC, false);
	GEngine->SetMaxFPS(60.0f);
	Background->ApplyTo(World, PC, true);
	TestEqual(TEXT("a limit set behind is kept in front"), GEngine->GetMaxFPS(), 60.0f);
	GEngine->SetMaxFPS(0.0f);
	Background->ApplyTo(World, PC, false);
	GEngine->SetMaxFPS(60.0f);
	Background->ApplyTo(World, PC, false);  // Slate reports the state again: capped under the new front limit
	TestEqual(TEXT("capped again under the limit set behind"), GEngine->GetMaxFPS(), 30.0f);
	Background->ApplyTo(World, PC, true);
	TestEqual(TEXT("and that limit in front"), GEngine->GetMaxFPS(), 60.0f);
	GEngine->SetMaxFPS(0.0f);

	// Pause: the campaign stops behind another window and runs again in front.
	EIOptions::Set("background_mode", 4);
	Background->ApplyTo(World, PC, false);
	TestTrue(TEXT("pause behind another window"), World->IsPaused() && Background->HoldsPause());
	TestEqual(TEXT("and a low frame rate while paused"), GEngine->GetMaxFPS(), 15.0f);
	Background->ApplyTo(World, PC, true);
	TestFalse(TEXT("in front: running again"), World->IsPaused());
	TestEqual(TEXT("with no cap"), GEngine->GetMaxFPS(), 0.0f);

	// A pause the player took is theirs: going behind and back leaves it standing.
	PC->SetPause(true);
	Background->ApplyTo(World, PC, false);
	TestFalse(TEXT("an existing pause is not taken over"), Background->HoldsPause());
	Background->ApplyTo(World, PC, true);
	TestTrue(TEXT("and stays after coming back"), World->IsPaused());
	PC->SetPause(false);
	return !HasAnyErrors();
}
#endif
