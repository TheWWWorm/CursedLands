#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopGuest.h"
// AUD-3984ed7: a guest's Received events (its own finds) reach its Collected Items listing and its field log through the
// one seat rule; ONE-230555f: the host's save is told to every peer (the Saved event) and shown on its HUD.
#include "EICoopSessionPlayerController.h"
#include "EICoopTestSeat.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "EIPlayGameState.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopGuestReceivedEventTest, "CursedLands.Coop.Session.GuestReceivedEvent",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopGuestReceivedEventTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				Data = D;
				break;
			}
	if (!TestTrue(TEXT("a game instance with data"), Game && Data)) return false;
	UWorld::InitializationValues Init;
	Init.AllowAudioPlayback(false).RequiresHitProxies(false).ShouldSimulatePhysics(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated guest world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	EICoopTestSeat::Set(World, NM_Standalone);
	auto* PC = World->SpawnActor<AEICoopSessionPlayerController>();
	auto* GS = World->SpawnActor<AEIPlayGameState>();
	auto* Hud = World->SpawnActor<AEIHUD>();
	if (!TestTrue(TEXT("guest seat, game state and HUD"), PC && GS && Hud)) return false;
	World->SetGameState(GS);
	PC->MyHUD = Hud;
	Hud->PlayerOwner = PC;
	EICoopTestSeat::Set(World, NM_Client);
	PC->Player = NewObject<ULocalPlayer>(GEngine);
	ON_SCOPE_EXIT { PC->Player = nullptr; };
	if (!TestTrue(TEXT("a local guest seat"), PC->GetNetMode() == NM_Client && PC->IsLocalController())) return false;

	// AUD-3984ed7: the guest's own find, as the host's take_loot sends it.
	const FString Arrow = TEXT("arrow.iron");
	FEICoopGuestEvent Received;
	Received.Kind = EEICoopGuestEvent::Received;
	Received.Names = {Arrow};
	Received.Numbers = {3};
	const int32 Lines = GS->MessagesAdded, Revision = GS->TrophyRevision;
	PC->ClientGuestEvent_Implementation(Received);
	const int32 At = GS->TrophyIds.IndexOfByKey(Arrow);
	TestTrue(TEXT("the find is in the guest's Collected Items listing (before: never)"), At != INDEX_NONE && GS->TrophyCounts[At] == 3);
	TestTrue(TEXT("and the listing was told to redraw"), GS->TrophyRevision > Revision);
	TestEqual(TEXT("one pickup line"), GS->MessagesAdded, Lines + 1);
	TestTrue(TEXT("in the guest's own language, with the count"), GS->Messages.Last().Text.EndsWith(Data->ItemLogText(Arrow, 3)));
	PC->ClientGuestEvent_Implementation(Received);
	TestTrue(TEXT("a second find adds to the count"), GS->TrophyCounts[GS->TrophyIds.IndexOfByKey(Arrow)] == 6);

	// GH-363. A guest restores the receipt in its own language, without granting the same items again.
	auto* Snapshot = NewObject<UEISaveGame>();
	Snapshot->LogLines = {TEXT("a personal line"), TEXT("other language")};
	Snapshot->LogSources = {FEIFieldSource(), GS->Messages.Last().Source};
	Snapshot->TrophyIds = {Arrow};
	Snapshot->TrophyCounts = {6};
	const FString Local = GS->Messages.Last().Text;
	GS->RestoreLog(*Snapshot);
	GS->RestoreLog(*Snapshot);
	if (!TestEqual(TEXT("restoring twice replaces history"), GS->Messages.Num(), 2)) return false;
	TestEqual(TEXT("pickup uses the receiver's item formatter"), GS->Messages.Last().Text, Local);
	TestEqual(TEXT("a restored receipt adds no extra trophies"), GS->TrophyCounts[0], 6);
	TestTrue(TEXT("a personal line stays local"), GS->Messages[0].Source.Kind == EEIFieldLine::Personal);
	Snapshot->LogSources.Reset();
	GS->RestoreLog(*Snapshot);
	TestEqual(TEXT("an older save keeps its rendered text"), GS->Messages.Last().Text, Snapshot->LogLines.Last());
	TestEqual(TEXT("an older save keeps its item count"), GS->TrophyCounts[0], 6);

	// A coloured order result reaches the same local log as the host's, with no campaign replay.
	const FLinearColor Gold(FColor(0xff, 0xb3, 0x31));
	auto Feedback = EICoopGuest::FieldLine(TEXT("owner's order"), Gold);
	const int32 Before = GS->MessagesAdded;
	PC->ClientGuestEvent_Implementation(Feedback);
	TestEqual(TEXT("one line for this seat"), GS->MessagesAdded, Before + 1);
	TestTrue(TEXT("the guest keeps the order colour and scope"), GS->Messages.Last().Color.Equals(Gold)
		&& GS->Messages.Last().Text == TEXT("owner's order") && !GS->Messages.Last().Source.IsShared());
	Feedback.FieldLines.Reset();
	PC->ClientGuestEvent_Implementation(Feedback);
	TestEqual(TEXT("an empty order result is ignored"), GS->MessagesAdded, Before + 1);

	// ONE-230555f: the host's save is shown on the guest's HUD as on the host's.
	FEICoopGuestEvent Saved;
	Saved.Kind = EEICoopGuestEvent::Saved;
	const int32 Notices = Hud->Notifies;
	PC->ClientGuestEvent_Implementation(Saved);
	TestEqual(TEXT("the guest's HUD notifies (before: no Saved event)"), Hud->Notifies, Notices + 1);
	TestFalse(TEXT("with the save line"), Hud->NotifyText.IsEmpty());
	return !HasAnyErrors();
}
#endif
