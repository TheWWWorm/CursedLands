#if WITH_DEV_AUTOMATION_TESTS
// Upscaler audit UPS-a4ac929: an Apply whose new upscaler the renderer refuses (EIDlss::Apply false after the row's own
// check) was saved anyway: the file and the row said DLSS while DLSS was off, and FSR was blocked by that value, with
// no message. The commit now applies the upscaler before writing; a refusal fails the Apply with its reason and leaves
// the store, the file and the previous upscaler as they were. On a machine where DLSS cannot run (this one's stock
// engine, a GPU without it), EIDlss::Apply refuses every mode, which is the refusal the commit must report.
#include "EIDlss.h"
#include "EIFsr.h"
#include "Misc/ScopeExit.h"
#include "EIOptions.h"
#include "EIText.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"

namespace EIOptions { extern int32 UpscalerRefusals; extern bool GWriteFailsForTest; extern TFunction<bool(bool, int32, int32)> ApplyForTest; extern int32 UpscalerRestores; }

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsRefusedUpscalerTest, "CursedLands.Options.RefusedUpscalerIsReported",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIOptionsRefusedUpscalerTest::RunTest(const FString& Parameters)
{
	if (EIDlss::CommandLineOwnsSettings() || !EIDlss::SelectionBlock())
	{
		AddInfo(TEXT("DLSS runs here or the command line owns it: no refusal to provoke"));
		return true;
	}
	const ei::options::Values Before = EIOptions::Values();
	FString FileBefore;
	const bool bHadFile = FFileHelper::LoadFileToString(FileBefore, *EIOptions::Path());
	const int32 Refusals = EIOptions::UpscalerRefusals;
	// The draft asks for DLSS Quality (as a stored choice or a stale row would) and changes a volume with it.
	ei::options::Values Draft = Before;
	Draft["rtx_upscaling"] = Before.at("rtx_upscaling") == 2 ? 3 : 2;
	Draft["volume_sfx"] = Before.at("volume_sfx") == 10 ? 20 : 10;
	TestFalse(TEXT("the refused upscaler fails the Apply (before: saved)"), EIOptions::Commit(Draft));
	TestEqual(TEXT("one refusal"), EIOptions::UpscalerRefusals, Refusals + 1);
	TestEqual(TEXT("its reason is the Apply's error"), EIOptions::CommitError(),
		FString(TEXT("The upscaler could not be turned on at this output size. The previous settings were kept.")));
	TestNotEqual(TEXT("the reason is translated"), EIText::T(*EIOptions::CommitError()).Len(), 0);
	TestEqual(TEXT("the row keeps the previous upscaler"), EIOptions::Values().at("rtx_upscaling"), Before.at("rtx_upscaling"));
	TestEqual(TEXT("and the rest of the draft is not half committed"), EIOptions::Values().at("volume_sfx"), Before.at("volume_sfx"));
	FString FileAfter;
	const bool bHasFile = FFileHelper::LoadFileToString(FileAfter, *EIOptions::Path());
	TestTrue(TEXT("the profile on disk is untouched"), bHasFile == bHadFile && FileAfter == FileBefore);
	return !HasAnyErrors();
}

// PAR-139de0d: a newly chosen upscaler is applied before the file is written; when the write then fails, the settings
// went back and the error said so, but the renderer kept the new upscaler for the session. Now it goes back as well.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsFailedWriteUpscalerTest, "CursedLands.Options.FailedWriteRestoresUpscaler",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIOptionsFailedWriteUpscalerTest::RunTest(const FString& Parameters)
{
	const ei::options::Values Before = EIOptions::Values();
	FString FileBefore;
	const bool bHadFile = FFileHelper::LoadFileToString(FileBefore, *EIOptions::Path());
	TGuardValue<bool> WriteFails(EIOptions::GWriteFailsForTest, true);
	ON_SCOPE_EXIT { EIOptions::ApplyForTest = nullptr; EIOptions::Preview(Before); };
	for (const int32 Original : {0, 1})
	{
		auto Initial = Before;
		Initial["rtx_upscaling"] = 0;
		Initial["fsr_upscaling"] = Original;
		Initial["fsr_quality"] = 1;
		EIOptions::Preview(Initial);
		auto Draft = Initial;
		Draft["fsr_upscaling"] = 1;
		Draft["fsr_quality"] = 2;
		int32 Version = Original, Quality = 1, Calls = 0;
		EIOptions::ApplyForTest = [&](bool Dlss, int32 Mode, int32 Detail)
		{
			TestFalse(TEXT("only the chosen provider changes"), Dlss);
			if (++Calls == 1) TestTrue(TEXT("new renderer state before write"), Mode == 1 && Detail == 2);
			Version = Mode;
			Quality = Detail;
			return true;
		};
		const int32 Refusals = EIOptions::UpscalerRefusals;
		TestFalse(TEXT("the failed write fails the Apply"), EIOptions::Commit(Draft));
		TestEqual(TEXT("it is no refusal"), EIOptions::UpscalerRefusals, Refusals);
		TestEqual(TEXT("activation and restoration"), Calls, 2);
		TestEqual(TEXT("provider restored"), Version, Original);
		TestEqual(TEXT("quality restored"), Quality, 1);
		TestTrue(TEXT("store restored"), EIOptions::Values() == Initial);
		EIOptions::ApplyForTest = nullptr;
	}
	for (bool FromDlss : {true,false})
	{
		auto Initial = Before;
		Initial["rtx_upscaling"] = FromDlss ? 3 : 0;
		Initial["pt_ray_reconstruction"] = 1;
		Initial["fsr_upscaling"] = FromDlss ? 0 : 1;
		Initial["fsr_quality"] = 2;
		EIOptions::Preview(Initial);
		auto Draft = Initial;
		Draft["rtx_upscaling"] = FromDlss ? 0 : 2;
		Draft["fsr_upscaling"] = FromDlss ? 1 : 0;
		int32 Owner = FromDlss ? 1 : 2, Calls = 0;
		EIOptions::ApplyForTest = [&](bool Dlss, int32 Mode, int32 Detail)
		{
			const int32 Provider = Dlss ? 1 : 2;
			TestEqual(TEXT("stop only the running provider before enabling another"), Owner, Mode ? 0 : Provider);
			Owner = Mode ? Provider : 0;
			++Calls;
			if (Calls == 2) TestEqual(TEXT("replacement activated"), Owner, FromDlss ? 2 : 1);
			if (Calls == 4) TestTrue(TEXT("previous mode and detail restored"), Mode == (FromDlss ? 3 : 1) && Detail == (FromDlss ? 1 : 2));
			return true;
		};
		TestFalse(TEXT("switch followed by failed save"), EIOptions::Commit(Draft));
		TestEqual(TEXT("release, activate, release, restore"), Calls, 4);
		TestEqual(TEXT("original provider running"), Owner, FromDlss ? 1 : 2);
		TestTrue(TEXT("original draft"), EIOptions::Values() == Initial);
		EIOptions::ApplyForTest = nullptr;
	}
	FString FileAfter;
	const bool bHasFile = FFileHelper::LoadFileToString(FileAfter, *EIOptions::Path());
	TestTrue(TEXT("the profile on disk is untouched"), bHasFile == bHadFile && FileAfter == FileBefore);
	return !HasAnyErrors();
}
#endif
