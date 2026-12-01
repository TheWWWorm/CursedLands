// Port audit AUD-1b711a0: in a network game Enter opens the chat line and Backspace clears the chat lines, also while
// a village panel has the keyboard (the original village keys 0x6034a0, Godot dialog_panel.gd and inventory_panel.gd).
// The game view's key handler took them only with the viewport focused, and the conversation and the camp focus
// themselves, so Enter skipped a phrase instead. Both now ask one shared rule (UEICoopFrontend::ChatKey).
#include "EIBriefings.h"
#include "EICoopFrontend.h"
#include "EIDialogBox.h"
#include "EINetworkPanel.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIVillageChatKeysTest, "CursedLands.Coop.VillageChatKeys",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIVillageChatKeysTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance())
			{
				GI = W->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	UEICoopFrontend* Fe = GI->GetSubsystem<UEICoopFrontend>();
	if (!TestNotNull(TEXT("the co-op frontend"), Fe)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	const bool bWasInGame = Fe->bInGame;
	const TSharedPtr<SEICoopOverlay> WasOverlay = Fe->OverlayWidget;
	ON_SCOPE_EXIT
	{
		Fe->bInGame = bWasInGame;
		Fe->OverlayWidget = WasOverlay;
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	const TSharedRef<SEICoopOverlay> Overlay = SNew(SEICoopOverlay);
	Overlay->Setup(Fe);
	Fe->OverlayWidget = Overlay;
	const FKeyEvent Enter(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
	const FKeyEvent Backspace(EKeys::BackSpace, FModifierKeysState(), 0, false, 0, 0);

	// Outside a network game the keys are not the chat's.
	Fe->bInGame = false;
	TestFalse(TEXT("no network game: Enter is no chat key"), UEICoopFrontend::ChatKey(World, Enter));
	Fe->bInGame = true;

	// A conversation in a network game has the keyboard: Enter opens the chat line and the phrase stays.
	UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(World);
	if (!TestNotNull(TEXT("the briefings"), Briefings)) return false;
	const TSharedRef<SEIDialogBox> Box = SNew(SEIDialogBox);
	Box->SetOwner(Briefings);
	Box->Mode = SEIDialogBox::EMode::Playing;
	Box->Phrase = 0;
	TestTrue(TEXT("the conversation takes Enter"), Box->OnKeyDown(FGeometry(), Enter).IsEventHandled());
	TestTrue(TEXT("Enter opened the chat line"), Overlay->ChatOpen());
	TestTrue(TEXT("the phrase was not skipped"), Box->Mode == SEIDialogBox::EMode::Playing && Box->Phrase == 0);
	TestFalse(TEXT("with the chat line open Enter is the line's own"), UEICoopFrontend::ChatKey(World, Enter));
	Overlay->CloseChat();

	// Backspace clears the chat lines from the conversation.
	Overlay->AddNotice(TEXT("a line"));
	TestTrue(TEXT("a chat line is shown"), Overlay->Lines() > 0);
	TestTrue(TEXT("the conversation takes Backspace"), Box->OnKeyDown(FGeometry(), Backspace).IsEventHandled());
	TestEqual(TEXT("Backspace cleared the chat lines"), Overlay->Lines(), 0);

	// The game view's handler asks the same rule.
	TestTrue(TEXT("the shared rule opens the chat line"), Fe->HandleChatKey(Enter) && Overlay->ChatOpen());
	Overlay->CloseChat();
	return !HasAnyErrors();
}

#endif
