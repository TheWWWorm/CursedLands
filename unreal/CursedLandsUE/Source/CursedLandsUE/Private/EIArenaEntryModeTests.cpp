#if WITH_DEV_AUTOMATION_TESTS
// AUD-728cf56: the main menu opened Trials in Expedition every time, and the saved commander was then checked against
// Expedition, so a Lost in Astral commander chosen in LiA Autochess was gone on the next visit. The view settings now
// keep the mode (EIArenaPreferences), the menu asks for none, and StartPlay opens the remembered one
// (ei::arena::entryMode) before it checks the commander.
#include "EIArenaPreferences.h"
#include "EIArenaSave.h"
#include "EIFormats_arena.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaEntryModeTest, "CursedLands.Arena.Menu.EntryKeepsModeAndCommander",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaEntryModeTest::RunTest(const FString& Parameters)
{
	const FString File = FPaths::Combine(FPaths::GetPath(EIArenaSave::Path(0)), TEXT("arena-view.json"));
	FString Kept;
	const bool bHad = FFileHelper::LoadFileToString(Kept, *File);
	ON_SCOPE_EXIT
	{
		if (bHad) FFileHelper::SaveStringToFile(Kept, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		else IFileManager::Get().Delete(*File);
	};
	const FString Commander = UTF8_TO_TCHAR(ei::arena::validCommander("lia_hero:wrapped", true).c_str());
	if (!TestNotEqual(TEXT("a Lost in Astral commander"), Commander, FString(TEXT("hero")))) return false;
	// LiA Autochess chosen with that commander, battle speed 2.
	if (!TestTrue(TEXT("the view settings are saved"), EIArenaPreferences::Remember(2, Commander, 2))) return false;
	const EIArenaPreferences::FView View = EIArenaPreferences::Read();
	TestEqual(TEXT("the mode comes back (before: never saved)"), View.Mode, 2);
	TestEqual(TEXT("the commander comes back"), View.Commander, Commander);
	TestEqual(TEXT("the speed comes back"), View.Speed, 2);
	// The menu asks for no mode: the entry opens the remembered one, and the commander holds there.
	const int Mode = ei::arena::entryMode(-1, View.Mode, true);
	TestEqual(TEXT("Trials opens in LiA Autochess (before: Expedition)"), Mode, 2);
	TestEqual(TEXT("the commander survives the entry check"),
		FString(UTF8_TO_TCHAR(ei::arena::validCommander(TCHAR_TO_UTF8(*View.Commander), Mode == 2).c_str())), Commander);
	// Without Lost in Astral installed: Autochess.
	TestEqual(TEXT("no Lost in Astral: Autochess"), ei::arena::entryMode(-1, View.Mode, false), 1);
	// An older view file has no mode: Expedition, as before.
	FFileHelper::SaveStringToFile(TEXT("{\"speed\":1,\"commander\":\"hero\"}"), *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	TestEqual(TEXT("an older file: Expedition"), EIArenaPreferences::Read().Mode, 0);
	return !HasAnyErrors();
}
#endif
