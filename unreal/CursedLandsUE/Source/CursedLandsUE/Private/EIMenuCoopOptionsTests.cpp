#if WITH_DEV_AUTOMATION_TESTS
// PAR-5054f9c: Options opened from the Network screen ("Settings") freed the main menu when it closed, while the
// Network screen was still up: the menu's board and keys came back under it and the screen lost its focus. Closing
// Options now keeps the menu busy while the Network screen is up (it frees the menu when it closes itself).
#include "EICoopFrontend.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionSubsystem.h"
#include "EIText.h"
#include "EIMenuGameMode.h"
#include "EINetworkPanel.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOptionsReturnTest, "CursedLands.Menu.Network.CoopOptionsKeepTheScreen",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopOptionsReturnTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	UEICoopFrontend* Fe = GI->GetSubsystem<UEICoopFrontend>();
	if (!TestNotNull(TEXT("the co-op frontend"), Fe)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	const TSharedPtr<SEINetworkPanel> WasPanel = Fe->Panel;
	ON_SCOPE_EXIT { Fe->Panel = WasPanel; GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	AEIMenuGameMode* Menu = World->SpawnActor<AEIMenuGameMode>();
	if (!TestNotNull(TEXT("the menu"), Menu)) return false;

	// The Network screen is up and opened Options; Options closes.
	TSharedRef<SEINetworkPanel> Panel = SNew(SEINetworkPanel);
	Fe->Panel = Panel;
	Panel->bUp = true;
	Menu->bBusy = true;
	Menu->OptionsClosed();
	TestTrue(TEXT("the Network screen keeps the menu busy (before: freed under it)"), Menu->IsBusy());
	// Options opened from the menu itself: closing it frees the menu.
	Panel->bUp = false;
	Menu->OptionsClosed();
	TestFalse(TEXT("Options alone frees the menu"), Menu->IsBusy());

	// ONE-36c6e24: a world start rolled back to the lobby, or failed, no longer leaves the Network screen at "Loading".
	const FString WasStatus = Fe->Status;
	const bool bWasReturn = Fe->bReturnToScreen, bWasJoining = Fe->bJoining;
	ON_SCOPE_EXIT { Fe->Status = WasStatus; Fe->bReturnToScreen = bWasReturn; Fe->bJoining = bWasJoining; };
	for (const EEICoopSessionWorldPhase End : {EEICoopSessionWorldPhase::Lobby, EEICoopSessionWorldPhase::Failed})
	{
		Fe->Status.Reset();
		Fe->WorldStatus(uint8(EEICoopSessionWorldPhase::Loading));
		TestFalse(TEXT("a world start shows Loading"), Fe->Status.IsEmpty());
		Fe->WorldStatus(uint8(End));
		TestTrue(TEXT("its end clears it (before: Loading stayed)"), Fe->Status.IsEmpty());
	}
	Fe->Status = TEXT("another message");
	Fe->WorldStatus(uint8(EEICoopSessionWorldPhase::Lobby));
	TestEqual(TEXT("another message stays"), Fe->Status, FString(TEXT("another message")));

	// ONE-39b1713: a refused player reads why, whichever way the refusal arrives.
	Fe->bJoining = true;
	const FString Generic = EIText::T(TEXT("Could not connect to that address."));
	for (const EEICoopSessionReply Why : {EEICoopSessionReply::Banned, EEICoopSessionReply::Password, EEICoopSessionReply::Capacity,
		EEICoopSessionReply::InvalidName, EEICoopSessionReply::Compatibility})
	{
		const FString Error = EICoopSessionIdentity::RefusalError(uint8(Why)), Text = EICoopSessionIdentity::RefusalText(uint8(Why));
		TestNotEqual(TEXT("the refusal has its own text"), Text, Generic);
		Fe->Status.Reset();
		Fe->NetworkFailure(nullptr, nullptr, ENetworkFailure::PendingConnectionFailure, Error);
		TestEqual(*FString::Printf(TEXT("refusal %d at the connection (before: the generic text)"), int32(Why)), Fe->Status, Text);
		Fe->Status.Reset();
		Fe->TravelFailure(nullptr, ETravelFailure::ClientTravelFailure, Error);
		TestEqual(*FString::Printf(TEXT("refusal %d at the travel"), int32(Why)), Fe->Status, Text);
	}
	return !HasAnyErrors();
}
#endif
