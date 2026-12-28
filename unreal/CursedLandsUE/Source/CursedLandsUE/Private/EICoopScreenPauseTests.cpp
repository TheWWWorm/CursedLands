#if WITH_DEV_AUTOMATION_TESTS
// CL-1106: a screen of the host's asks for a pause when it opens. A session's mode refuses it, and a guest may stop the
// shared clock while the screen is up. The objectives page, the exit box and the end-of-game notice remembered "the
// game was running" and ran it again on their close, ending the guest's pause. The Esc menu and the wiki had been given
// FEIPauseClaim for this (AUD-97148e7, AUD-0153238); every screen of the host's now asks and releases through it.
#include "EICampaignSubsystem.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayGameMode.h"
#include "EIGameData.h"
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "EISaveScreens.h"
#include "EITravelMap.h"
#include "EIZoneObjectives.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerState.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopScreenPauseTest, "CursedLands.Coop.Session.ScreensLeaveAGuestsPause",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopScreenPauseTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestTrue(TEXT("open campaign data and Slate"), Game && FSlateApplication::IsInitialized())) return false;
	const bool bMenuWas = EICoopSessionIdentity::MenuSession();
	const int32 ClockWas = EIOptions::Preference("coop_clock");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("coop_clock", ClockWas);
		EICoopSessionIdentity::SetMenuSession(bMenuWas);
	};
	for (const bool bCoop : {false, true})
	{
		const auto Say = [bCoop](const FString& What) { return (bCoop ? TEXT("co-op: ") : TEXT("single player: ")) + What; };
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!TestNotNull(Say(TEXT("isolated world")), World)) return false;
		FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
		Context.SetCurrentWorld(World);
		Context.GameViewport = GEngine->GameViewport;  // the objectives page puts its widget there
		World->SetGameInstance(Game);
		AEIPlayGameMode* Mode = nullptr;
		ON_SCOPE_EXIT
		{
			if (Mode && Mode->Objectives && GEngine->GameViewport)
				GEngine->GameViewport->RemoveViewportWidgetContent(Mode->Objectives.ToSharedRef());
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		};
		EICoopSessionIdentity::SetMenuSession(bCoop);
		EIOptions::Set("coop_clock", 1);
		const FURL URL(nullptr, bCoop ? TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EICoopSessionPlayGameMode")
			: TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
		if (!TestTrue(Say(TEXT("the game's mode")), World->SetGameMode(URL))) return false;
		Mode = World->GetAuthGameMode<AEIPlayGameMode>();
		auto* Host = World->SpawnActor<AEIPlayerController>();
		auto* Pauser = World->SpawnActor<APlayerState>();
		if (!TestTrue(Say(TEXT("the mode and the host")), Mode && Host && Pauser)) return false;
		Host->PlayerState = Pauser;
		if (World->GetFirstPlayerController() != Host) World->AddController(Host);
		if (!TestTrue(Say(TEXT("the host is the world's player")), World->GetFirstPlayerController() == Host)) return false;
		Mode->CurrentZone = TEXT("gz1g");

		struct FScreen
		{
			const TCHAR* Name;
			TFunction<void()> Open;
			TFunction<bool()> IsUp;
			TFunction<void()> Close;
			bool bHolds = false;  // it stops a session's world too (the route map)
		};
		bool bBox = false;
		const FScreen Screens[] = {
			{TEXT("the exit box, answered no"), [&] { Host->SeatLeaveBoxOpened(); bBox = true; }, [&] { return bBox; },
				[&] { Host->SeatLeaveAnswered(-1, false, true); }},
			{TEXT("the exit box, answered yes at an exit that is gone"), [&] { Host->SeatLeaveBoxOpened(); bBox = true; }, [&] { return bBox; },
				[&] { Host->SeatLeaveAnswered(-1, true, true); }},
			{TEXT("the end notice"), [&] { Mode->ShowEndOfGame(); }, [&] { return Mode->IsEndOfGameUp(); },
				[&] { Mode->EndOfGameBox->Answer(true); }},
			{TEXT("the objectives page"), [&]
				{
					SEIZoneObjectives::OpenForSeat(Host, Mode->CurrentZone, false, Mode->Objectives, Mode->ObjectivesFrame, Mode->bObjectivesPending);
				}, [&] { return Mode->IsObjectivesOpen(); }, [&]
				{
					Mode->Objectives->Close();
					Mode->Objectives->OnBack();
				}},
			{TEXT("the route map"), [&] { Mode->OpenTravelMap(TEXT("gz1g_bz1g")); },
				[&] { return Mode->TravelMap && Mode->TravelMap->IsOpen(); }, [&] { Mode->ChooseRoute(INDEX_NONE); }, true},
		};
		for (const FScreen& S : Screens)
		{
			const auto Tell = [&](const TCHAR* What) { return Say(FString::Printf(TEXT("%s: %s"), S.Name, What)); };
			if (!TestFalse(Tell(TEXT("the world runs before it")), World->IsPaused())) return false;
			// Nobody else pauses: it holds the world where it may, and lets it run again.
			S.Open();
			if (!TestTrue(Tell(TEXT("it is up")), S.IsUp())) continue;
			const bool bStops = !bCoop || S.bHolds;
			TestEqual(Tell(TEXT("it stops the world only where it may")), World->IsPaused(), bStops);
			TestFalse(Tell(TEXT("a save under it does not take its pause for the clock's")), Mode->ClockPausedForSave());
			S.Close();
			TestFalse(Tell(TEXT("the world runs again")), World->IsPaused());

			// The clock was stopped before it opened: that pause is not the screen's.
			Host->ApplyClockSector(0);
			if (!TestTrue(Tell(TEXT("the clock stops the world")), World->IsPaused())) return false;
			S.Open();
			if (TestTrue(Tell(TEXT("it opens under the pause")), S.IsUp()))
			{
				TestTrue(Tell(TEXT("a save under it keeps the clock's pause")), Mode->ClockPausedForSave());
				S.Close();
			}
			TestTrue(Tell(TEXT("an earlier pause outlives it")), World->IsPaused());
			if (World->IsPaused()) Host->ApplyClockSector(0);

			// A guest works the clock while it is up (GuestClock: the host's own ApplyClockSector) and leaves it stopped.
			S.Open();
			if (!TestTrue(Tell(TEXT("it is up again")), S.IsUp())) continue;
			for (int32 Presses = bStops ? 2 : 1; Presses > 0; --Presses) Host->ApplyClockSector(0);
			TestTrue(Tell(TEXT("the clock's pause holds under it")), World->IsPaused());
			TestTrue(Tell(TEXT("and is saved")), Mode->ClockPausedForSave());
			S.Close();
			TestTrue(Tell(TEXT("its close leaves the clock's pause (before: the world ran on)")), World->IsPaused());
			if (World->IsPaused()) Host->ApplyClockSector(0);
		}
	}
	return !HasAnyErrors();
}
#endif
