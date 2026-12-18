#if WITH_DEV_AUTOMATION_TESTS
// Saving an unrelated option while the window and the stored display mode differ keeps the stored mode and leaves
// the window alone. Picking the stored display mode while the window differs applies it to the window.
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"

namespace EIOptions { extern TFunction<void(int32)> ApplyWindowForTest; }

namespace
{
UGameInstance* FindDisplayModeTestGameInstance()
{
	if (!GEngine) return nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
	{
		UWorld* World = Context.World();
		if (World && World->GetGameInstance()) return World->GetGameInstance();
	}
	return nullptr;
}

TSharedRef<SEIOptions> OpenDisplayModeTestOptions(UWorld* World)
{
	TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
	TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
	Panel->Setup(World, nullptr, nullptr, Box);
	Panel->Open(nullptr, false);
	return Panel;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsDisplayModeTest, "CursedLands.Options.SavedDisplayModeKept",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOptionsDisplayModeTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddError(TEXT("the options test requires Slate"));
		return false;
	}
	UGameInstance* GI = FindDisplayModeTestGameInstance();
	if (!TestNotNull(TEXT("game instance"), GI)) return false;

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};

	// Observe the requested modes without replacing the real test client window or saving its UE settings.
	TArray<int32> Requests;
	TGuardValue<TFunction<void(int32)>> WindowGuard(EIOptions::ApplyWindowForTest, [&Requests](int32 Mode) { Requests.Add(Mode); });
	const ei::options::Values OptionsBefore = EIOptions::Values();
	FString FileBefore;
	const bool bHadFile = FFileHelper::LoadFileToString(FileBefore, *EIOptions::Path());
	ON_SCOPE_EXIT
	{
		EIOptions::Commit(OptionsBefore);
		if (bHadFile) FFileHelper::SaveStringToFile(FileBefore, *EIOptions::Path());
		else IFileManager::Get().Delete(*EIOptions::Path());
	};

	// Start with a stored display mode that differs from the window's current mode.
	const int32 WindowMode = EIOptions::ActualWindowMode();
	const int32 StoredMode = WindowMode == 0 ? 2 : 0;
	if (!TestTrue(TEXT("the stored display mode can be chosen"), EIOptions::Keep("display_mode", StoredMode))) return false;
	TestEqual(TEXT("the stored display mode is saved"), EIOptions::Get("display_mode"), StoredMode);
	TestTrue(TEXT("the stored mode differs from the window's"), StoredMode != WindowMode);

	// 1. Save an unrelated option: the stored display mode stays and the window is not changed.
	{
		TSharedRef<SEIOptions> Panel = OpenDisplayModeTestOptions(World);
		ON_SCOPE_EXIT { if (Panel->IsUp()) Panel->Close(); };
		if (!TestTrue(TEXT("the options screen opens"), Panel->IsUp())) return false;
		TestEqual(TEXT("the screen starts at the window's mode"), Panel->Values["display_mode"], WindowMode);

		const int32 NewShowFps = Panel->Values["show_fps"] ? 0 : 1;
		Panel->SetValue(TEXT("show_fps"), NewShowFps);
		Panel->Accept();

		TestEqual(TEXT("the unrelated option is saved"), EIOptions::Get("show_fps"), NewShowFps);
		TestEqual(TEXT("the stored display mode is unchanged"), EIOptions::Get("display_mode"), StoredMode);
		TestEqual(TEXT("the window is left at its mode"), Requests.Num(), 0);

		FString SavedFile;
		TestTrue(TEXT("the options file is written"), FFileHelper::LoadFileToString(SavedFile, *EIOptions::Path()));
		TestTrue(TEXT("the file keeps the stored display mode"),
			SavedFile.Contains(FString::Printf(TEXT("display_mode=%d"), StoredMode)));
		TestFalse(TEXT("the file does not take the window's display mode"),
			SavedFile.Contains(FString::Printf(TEXT("display_mode=%d"), WindowMode)));
	}

	// A stale frame generation setting can be turned off even on hardware that cannot enable it.
	if (!TestTrue(TEXT("seed the old frame setting"), EIOptions::Keep("rtx_frame_generation", 1))) return false;
	{
		TSharedRef<SEIOptions> Panel = OpenDisplayModeTestOptions(World);
		ON_SCOPE_EXIT { if (Panel->IsUp()) Panel->Close(); };
		TestEqual(TEXT("generation was enabled"), Panel->Values["rtx_frame_generation"], 1);
		Panel->SetValue(TEXT("frame_generation"), ei::options::merged::NoFrames);
		Panel->Accept();
		TestEqual(TEXT("generation switched off"), EIOptions::Get("rtx_frame_generation"), 0);
		TestEqual(TEXT("the launch override remains"), EIOptions::ActualWindowMode(), WindowMode);
		TestEqual(TEXT("the saved mode stays"), EIOptions::Get("display_mode"), StoredMode);
		TestEqual(TEXT("frame generation alone does not force the preference"), Requests.Num(), 0);
	}

	// Selecting the stored mode together with a frame change should make exactly one window request.
	if (!TestTrue(TEXT("restore generation for a combined change"), EIOptions::Keep("rtx_frame_generation", 1))) return false;
	{
		TSharedRef<SEIOptions> Panel = OpenDisplayModeTestOptions(World);
		ON_SCOPE_EXIT { if (Panel->IsUp()) Panel->Close(); };
		if (!TestTrue(TEXT("the options screen opens"), Panel->IsUp())) return false;
		TestEqual(TEXT("the screen starts at the window's mode"), Panel->Values["display_mode"], WindowMode);

		Panel->SetValue(TEXT("frame_generation"), ei::options::merged::NoFrames);
		Panel->SetValue(TEXT("display_mode"), StoredMode);
		TestEqual(TEXT("the row holds the picked mode"), Panel->Values["display_mode"], StoredMode);
		TestTrue(TEXT("the row changed from the window's mode"), Panel->Snapshot["display_mode"] != StoredMode);
		Panel->Accept();

		TestEqual(TEXT("the picked display mode is stored"), EIOptions::Get("display_mode"), StoredMode);
		TestEqual(TEXT("the combined change saves generation"), EIOptions::Get("rtx_frame_generation"), 0);
		if (TestEqual(TEXT("one window adjustment"), Requests.Num(), 1))
			TestEqual(TEXT("the window gets the picked mode"), Requests[0], StoredMode);
	}
	Requests.Reset();
	{
		TSharedRef<SEIOptions> Panel = OpenDisplayModeTestOptions(World);
		ON_SCOPE_EXIT { if (Panel->IsUp()) Panel->Close(); };
		Panel->SetValue(TEXT("display_mode"), StoredMode);
		Panel->Accept();
		if (TestEqual(TEXT("selecting just the stored mode still applies it"), Requests.Num(), 1))
			TestEqual(TEXT("the selected mode"), Requests[0], StoredMode);
	}
	if (WindowMode == 0)
	{
		Requests.Reset();
		TestTrue(TEXT("store exclusive fullscreen"), EIOptions::Keep("display_mode", 1));
		TestTrue(TEXT("seed generation for live edit"), EIOptions::Keep("rtx_frame_generation", 1));
		TestTrue(TEXT("live toggle"), EIOptions::Set("rtx_frame_generation", 0));
		TestEqual(TEXT("a live edit respects the windowed override too"), Requests.Num(), 0);
	}
	return !HasAnyErrors();
}
#endif
