#if WITH_DEV_AUTOMATION_TESTS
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
