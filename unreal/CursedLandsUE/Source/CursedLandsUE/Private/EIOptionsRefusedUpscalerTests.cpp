#if WITH_DEV_AUTOMATION_TESTS
// Upscaler audit UPS-a4ac929: an Apply whose new upscaler the renderer refuses (EIDlss::Apply false after the row's own
// check) was saved anyway: the file and the row said DLSS while DLSS was off, and FSR was blocked by that value, with
// no message. The commit now applies the upscaler before writing; a refusal fails the Apply with its reason and leaves
// the store, the file and the previous upscaler as they were. On a machine where DLSS cannot run (this one's stock
// engine, a GPU without it), EIDlss::Apply refuses every mode, which is the refusal the commit must report.
#include "EIDlss.h"
#include "EIOptions.h"
#include "EIText.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"

namespace EIOptions { extern int32 UpscalerRefusals; }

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
#endif
