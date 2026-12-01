#if WITH_DEV_AUTOMATION_TESTS
// AUD-1719080: the Options Player name link opened its dialog at viewport layer 1004 while main-menu Options stayed
// visible at 1005, its frozen backdrop painted over the dialog and the screen kept taking clicks. As Game setup (and
// options_panel.gd's child dialogs, whose parent takes no input while one is up), Options now hides under the dialog,
// ignores its check mark and Esc, and comes back with the keyboard when the dialog closes.
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EIPlayerNameDialog.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsPlayerNameTest, "CursedLands.Options.PlayerNameOverOptions",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOptionsPlayerNameTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("no Slate here: the options screen is not built"));
		return true;
	}
	UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport : nullptr;
	UWorld* World = Viewport ? Viewport->GetWorld() : nullptr;
	if (!TestNotNull(TEXT("the game's viewport world"), World)) return false;
	const ei::options::Values Before = EIOptions::Values();
	ON_SCOPE_EXIT {EIOptions::Commit(Before);};

	TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
	TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
	// Main-menu Options' layer (EIOptionsFlow.cpp).
	Viewport->AddViewportWidgetContent(Panel, 1005);
	ON_SCOPE_EXIT {Viewport->RemoveViewportWidgetContent(Panel);};
	Panel->Setup(World, nullptr, nullptr, Box);
	Panel->Open(nullptr, false);
	ON_SCOPE_EXIT {Panel->Close();};
	Panel->ShowGroup(ei::options::CoopGroup);
	int32 NameRow = -1;
	for (const auto& [R, Row] : Panel->Rows) if (Row.Name == TEXT("player_name")) NameRow = R;
	if (!TestTrue(TEXT("the Player name row"), NameRow >= 0)) return false;

	Panel->Toggle(NameRow);
	if (!TestTrue(TEXT("the dialog opened"), bool(Panel->PlayerNameClose))) return false;
	ON_SCOPE_EXIT {if (Panel->PlayerNameClose) Panel->PlayerNameClose();};
	TestTrue(TEXT("above main-menu Options and its box"), EIPlayerName::Layer > 1006);
	TestEqual(TEXT("Options is hidden under the dialog (before: painted over it)"), Panel->GetVisibility(), EVisibility::Hidden);
	const TSharedPtr<SWidget> Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
	TestTrue(TEXT("the dialog has the keyboard"), Focus.IsValid() && Focus != StaticCastSharedRef<SWidget>(Panel));
	// The screen under the dialog takes nothing: its check mark and Esc wait.
	const int32 Accepts = Panel->Accepts;
	Panel->Accept();
	Panel->Cancel();
	TestEqual(TEXT("the check mark waits"), Panel->Accepts, Accepts);
	TestTrue(TEXT("and Esc does not close Options"), Panel->IsUp());
	// A second press of the link (a stray click) opens no second dialog.
	const TFunction<void()> Close = Panel->PlayerNameClose;
	Panel->Toggle(NameRow);
	TestTrue(TEXT("one dialog"), Panel->GetVisibility() == EVisibility::Hidden);

	// Cancel: Options is back with the keyboard.
	Close();
	TestFalse(TEXT("the dialog's close is spent"), bool(Panel->PlayerNameClose));
	TestEqual(TEXT("Options shows again"), Panel->GetVisibility(), EVisibility::Visible);
	TestTrue(TEXT("and has the keyboard"), FSlateApplication::Get().GetKeyboardFocusedWidget() == StaticCastSharedRef<SWidget>(Panel));
	Panel->Accept();
	TestEqual(TEXT("its check mark works again"), Panel->Accepts, Accepts + 1);
	return !HasAnyErrors();
}
#endif
