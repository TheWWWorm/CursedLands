#if WITH_DEV_AUTOMATION_TESTS
// AUD-3f89202: "Game files…" and "Detect best settings" closed Options with its pending changes neither saved nor put
// back. As options_panel.gd does, a row that leaves the screen now applies the pending changes first
// (SEIOptions::ApplyBeforeLeaving). Esc on the "Save them?" box answered the cross (dropped the edits and closed);
// as Godot's esc_closes (owner, Q-75) it now puts only the question away, the screen and its edits staying.
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsLeaveTest, "CursedLands.Options.LeavingRowsKeepChanges",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOptionsLeaveTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("no Slate here: the options screen is not built"));
		return true;
	}
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance();break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
	const ei::options::Values Before = EIOptions::Values();
	ON_SCOPE_EXIT {EIOptions::Commit(Before);};

	TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
	TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
	Panel->Setup(World, nullptr, nullptr, Box);
	Panel->Open(nullptr, false);
	ON_SCOPE_EXIT {Panel->Close();};
	if (!TestTrue(TEXT("the screen is up"), Panel->IsUp())) return false;
	const int32 Was = Panel->Values["show_fps"];
	Panel->SetValue(TEXT("show_fps"), Was ? 0 : 1);
	if (!TestTrue(TEXT("a pending change"), Panel->Changed())) return false;
	TestEqual(TEXT("nothing saved yet"), EIOptions::Get("show_fps"), Was);

	// A row that leaves the screen applies the pending change first (before: closed with it unsaved).
	TestTrue(TEXT("leaving applies"), Panel->ApplyBeforeLeaving());
	TestEqual(TEXT("once"), Panel->LeaveApplies, 1);
	TestTrue(TEXT("the screen is still up for the caller to close"), Panel->IsUp());
	TestEqual(TEXT("the change is saved"), EIOptions::Get("show_fps"), Was ? 0 : 1);
	TestFalse(TEXT("nothing pending now"), Panel->Changed());
	TestTrue(TEXT("nothing to apply: leaves at once"), Panel->ApplyBeforeLeaving() && Panel->LeaveApplies == 1);

	// Esc on the question: only the question goes (before: the edit was dropped and the screen closed).
	Panel->SetValue(TEXT("show_fps"), Was);
	Panel->Cancel();
	if (!TestTrue(TEXT("asked"), Box->IsUp())) return false;
	const FKeyEvent Esc(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0);
	Box->OnKeyDown(FGeometry(), Esc);
	TestFalse(TEXT("Esc puts the question away"), Box->IsUp());
	TestEqual(TEXT("without an answer"), Box->Dismissals, 1);
	TestTrue(TEXT("the screen stays"), Panel->IsUp());
	TestTrue(TEXT("with its edit"), Panel->Changed());
	TestEqual(TEXT("still unsaved"), EIOptions::Get("show_fps"), Was ? 0 : 1);
	// Esc from the screen again asks again.
	Panel->Cancel();
	if (!TestTrue(TEXT("asked again"), Box->IsUp())) return false;
	Box->Answer(false);
	TestFalse(TEXT("the cross closes the screen"), Panel->IsUp());
	TestEqual(TEXT("the cross answers, not dismisses"), Box->Dismissals, 1);
	TestEqual(TEXT("and drops the change"), EIOptions::Get("show_fps"), Was ? 0 : 1);

	// Both leaving rows go through it.
	FString Source;
	if (FFileHelper::LoadFileToString(Source, *FPaths::Combine(FPaths::GameSourceDir(), TEXT("CursedLandsUE/Private/EIOptionsScreen.cpp"))))
	{
		TestTrue(TEXT("Game files applies first"), Source.Contains(TEXT("{if(!ApplyBeforeLeaving())return;Close();Menu->OpenGameFiles();}")));
		TestTrue(TEXT("Detect applies first"), Source.Contains(TEXT("if(!ApplyBeforeLeaving())return;TWeakObjectPtr<UWorld> W=World;Close();EIGfxDetect::Start(")));
	}
	return !HasAnyErrors();
}
#endif
