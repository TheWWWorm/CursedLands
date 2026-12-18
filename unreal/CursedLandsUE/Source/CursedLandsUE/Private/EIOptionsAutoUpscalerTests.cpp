#if WITH_DEV_AUTOMATION_TESTS
// AUD-9849813: the start's automatic upscaler pick (ApplyAutoUpscaler: DLSS, else FSR 4, else TSR) lives in memory only,
// so a new card or window size chooses again. Saving an unrelated option through the real Commit must not write it
// into the player's file, where the next start's presence check would keep it as a choice. The native
// testOptionsAutoUpscalerNotPersisted covers the rule; this runs the game's own Commit and file write, also in a
// package.
#include "EIDlss.h"
#include "EIFormats_fsr.h"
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

// CL-718: a player who chose only FSR's quality lost it at the next start: a save left the row out unless the FSR version
// was chosen too, and the automatic FSR 4 pick then took the quality of the window's height.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsExplicitQualityTest, "CursedLands.Options.ExplicitFsrQualityIsKept",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIOptionsExplicitQualityTest::RunTest(const FString& Parameters)
{
	// The rule of what a save writes, whatever this profile holds.
	const ei::options::Values Row = ei::options::persisted({{"rtx_upscaling", 0}, {"fsr_upscaling", 2}, {"fsr_quality", 2}}, {"fsr_quality"});
	TestTrue(TEXT("a chosen quality is saved without a chosen version (before: dropped)"), Row.count("fsr_quality") == 1 && Row.at("fsr_quality") == 2);
	TestTrue(TEXT("and brings no automatic provider with it"), Row.count("rtx_upscaling") == 0 && Row.count("fsr_upscaling") == 0);

	// The next start on a card that runs FSR 4: ApplyAutoUpscaler's call.
	ei::fsr::Facts Fsr4;
	Fsr4.engine = Fsr4.api = Fsr4.sr3 = Fsr4.sr4 = true;
	const ei::fsr::AutoUpscale Pick = ei::fsr::autoUpscale(false, Fsr4, false, 1440, 2);
	TestEqual(TEXT("FSR 4 is picked"), Pick.fsr, 2);
	TestEqual(TEXT("with the chosen quality (before: 1, the height's)"), Pick.fsrQuality, 2);
	TestEqual(TEXT("without a choice, the height's quality (control)"), ei::fsr::autoUpscale(false, Fsr4, false, 1440).fsrQuality, 1);

	// The game's own Commit and file.
	if (EIOptions::IsSet("rtx_upscaling") || EIOptions::IsSet("fsr_upscaling"))
	{
		AddWarning(TEXT("this profile already holds an upscaler choice: the options file is not checked"));
		return !HasAnyErrors();
	}
	FString FileBefore;
	const bool bHadFile = FFileHelper::LoadFileToString(FileBefore, *EIOptions::Path());
	const int32 QualityBefore = EIOptions::Get("fsr_quality");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("fsr_quality", QualityBefore);
		if (bHadFile) FFileHelper::SaveStringToFile(FileBefore, *EIOptions::Path(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		else IFileManager::Get().Delete(*EIOptions::Path());
	};
	if (QualityBefore == 2 && !TestTrue(TEXT("another quality in force first"), EIOptions::Set("fsr_quality", 1))) return false;
	ei::options::Values Draft = EIOptions::Values();
	Draft["fsr_quality"] = 2;
	if (!TestTrue(TEXT("the quality saves"), EIOptions::Commit(Draft))) return false;
	TestTrue(TEXT("it is the player's choice"), EIOptions::IsSet("fsr_quality"));
	FString Saved;
	if (!TestTrue(TEXT("the options file is written"), FFileHelper::LoadFileToString(Saved, *EIOptions::Path()))) return false;
	TestTrue(TEXT("with the quality"), Saved.Contains(TEXT("fsr_quality=2")));
	TestFalse(TEXT("without an FSR version"), Saved.Contains(TEXT("fsr_upscaling=")));
	TestFalse(TEXT("and without a DLSS row"), Saved.Contains(TEXT("rtx_upscaling=")));
	return !HasAnyErrors();
}
#endif
