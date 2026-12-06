#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-e7d1696: an Apply whose options file cannot be written must leave nothing half committed: the store,
// the key bindings, the live display (GameUserSettings' window mode and resolution, written only after a saved
// file) and the profile on disk keep what they had. EIOptions::GCommitFailsForTest refuses the write the way a full
// disk or a read-only profile does.
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "GameFramework/GameUserSettings.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"

namespace EIOptions { extern bool GCommitFailsForTest; }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsFailedApplyTest, "CursedLands.Options.FailedApplyLeavesNothing",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIOptionsFailedApplyTest::RunTest(const FString& Parameters)
{
	const ei::options::Values Before = EIOptions::Values();
	const ei::options::KeyMap KeysBefore = EIOptions::Keys();
	FString FileBefore;
	const bool bHadFile = FFileHelper::LoadFileToString(FileBefore, *EIOptions::Path());
	UGameUserSettings* Settings = GEngine ? GEngine->GetGameUserSettings() : nullptr;
	const FIntPoint ResolutionBefore = Settings ? Settings->GetScreenResolution() : FIntPoint::ZeroValue;
	const EWindowMode::Type WindowBefore = Settings ? Settings->GetFullscreenMode() : EWindowMode::Windowed;
	ON_SCOPE_EXIT { EIOptions::GCommitFailsForTest = false; };

	// A draft that changes the display, a volume, the difficulty and a key binding at once.
	ei::options::Values Draft = Before;
	const auto Flip = [&Draft](const char* Key, int32 A, int32 B)
	{
		const auto It = Draft.find(Key);
		if (It != Draft.end()) It->second = It->second == A ? B : A;
	};
	Flip("display_mode", 0, 2);
	Flip("resolution", 0, 1);
	Flip("volume_music", 0, 50);
	Flip("difficulty", 0, 2);
	Flip("vsync", 0, 1);
	ei::options::KeyMap Keys = KeysBefore;
	if (!Keys.empty()) Keys.begin()->second = {"F12"};
	int32 Changed = 0;
	for (const auto& [Key, Value] : Draft) Changed += Before.count(Key) && Before.at(Key) != Value ? 1 : 0;
	if (!TestTrue(TEXT("the draft changes several settings"), Changed >= 3)) return false;

	EIOptions::GCommitFailsForTest = true;
	const bool bSaved = EIOptions::Commit(Draft, &Keys);
	EIOptions::GCommitFailsForTest = false;
	TestFalse(TEXT("the refused write fails the Apply"), bSaved);
	for (const auto& [Key, Value] : Before)
		TestTrue(FString::Printf(TEXT("%s is as before"), UTF8_TO_TCHAR(Key.c_str())), EIOptions::Values().at(Key) == Value);
	TestTrue(TEXT("the key bindings are as before"), EIOptions::Keys() == KeysBefore);
	FString FileAfter;
	const bool bHasFile = FFileHelper::LoadFileToString(FileAfter, *EIOptions::Path());
	TestTrue(TEXT("the profile on disk is untouched"), bHasFile == bHadFile && FileAfter == FileBefore);
	if (Settings)
	{
		TestEqual(TEXT("the window mode is untouched"), int32(Settings->GetFullscreenMode()), int32(WindowBefore));
		TestEqual(TEXT("the resolution is untouched"), Settings->GetScreenResolution(), ResolutionBefore);
	}
	return !HasAnyErrors();
}
#endif
