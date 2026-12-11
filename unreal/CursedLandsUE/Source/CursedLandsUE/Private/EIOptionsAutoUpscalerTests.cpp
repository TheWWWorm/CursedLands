#if WITH_DEV_AUTOMATION_TESTS
// AUD-9849813: the start's automatic upscaler pick (ApplyAutoUpscaler: DLSS, else FSR 4, else TSR) lives in memory only,
// so a new card or window size chooses again. Saving an unrelated option through the real Commit must not write it
// into the player's file, where the next start's presence check would keep it as a choice. The native
// testOptionsAutoUpscalerNotPersisted covers the rule; this runs the game's own Commit and file write, also in a
// package.
#include "EIDlss.h"
#include "EIOptions.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsAutoUpscalerTest, "CursedLands.Options.AutomaticUpscalerNotSaved",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIOptionsAutoUpscalerTest::RunTest(const FString& Parameters)
{
	if (EIOptions::IsSet("rtx_upscaling") || EIOptions::IsSet("fsr_upscaling"))
	{
		AddWarning(TEXT("this profile already holds an upscaler choice: the automatic pick is not checked"));
		return true;
	}
	if (!EIDlss::Supported())
	{
		AddWarning(TEXT("DLSS is not supported here: no automatic DLSS pick to check"));
		return true;
	}
	FString FileBefore;
	const bool bHadFile = FFileHelper::LoadFileToString(FileBefore, *EIOptions::Path());
	const int32 RtxBefore = EIOptions::Get("rtx_upscaling");
	const int32 SfxBefore = EIOptions::Get("volume_sfx");
	ON_SCOPE_EXIT
	{
		ei::options::Values Back = EIOptions::Values();
		Back["volume_sfx"] = SfxBefore;
		EIOptions::Commit(Back);
		EIOptions::Set("rtx_upscaling", RtxBefore);
		if (bHadFile) FFileHelper::SaveStringToFile(FileBefore, *EIOptions::Path());
		else IFileManager::Get().Delete(*EIOptions::Path());
	};

	// The start's pick, as ApplyAutoUpscaler makes it: DLSS Quality in memory, not written.
	const int32 Pick = RtxBefore == 2 ? 3 : 2;
	if (!TestTrue(TEXT("the automatic DLSS pick applies"), EIOptions::Set("rtx_upscaling", Pick))) return false;
	TestFalse(TEXT("the pick is not a written choice"), EIOptions::IsSet("rtx_upscaling"));

	// The player saves a sound change only.
	ei::options::Values Draft = EIOptions::Values();
	Draft["volume_sfx"] = SfxBefore == 10 ? 20 : 10;
	if (!TestTrue(TEXT("the sound change saves"), EIOptions::Commit(Draft))) return false;

	FString Saved;
	TestTrue(TEXT("the options file is written"), FFileHelper::LoadFileToString(Saved, *EIOptions::Path()));
	TestTrue(TEXT("the sound change is in the file"), Saved.Contains(FString::Printf(TEXT("volume_sfx=%d"), Draft["volume_sfx"])));
	TestFalse(TEXT("the automatic DLSS pick is not in the file"), Saved.Contains(TEXT("rtx_upscaling=")));
	TestFalse(TEXT("no FSR row comes with it"), Saved.Contains(TEXT("fsr_upscaling=")));
	TestFalse(TEXT("the pick is still not a written choice"), EIOptions::IsSet("rtx_upscaling"));
	TestEqual(TEXT("the pick still runs"), EIOptions::Get("rtx_upscaling"), Pick);
	return !HasAnyErrors();
}
#endif
