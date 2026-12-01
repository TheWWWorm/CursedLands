#if WITH_DEV_AUTOMATION_TESTS
// AUD-d2ca941: the graphics test puts a handheld's frame cap in force with Preview and then Commits it. Commit compared
// against the already previewed values, saw no fps_limit change and skipped ApplyScreen, so the cap was saved but the
// engine kept the old one. A cap or VSync changed by a Preview is now applied by the Commit that follows.
#include "EIOptions.h"
#include "EIFormats_options.h"
#include "GameFramework/GameUserSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsPreviewCapTest, "CursedLands.Options.PreviewedFrameCapApplied",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOptionsPreviewCapTest::RunTest(const FString& Parameters)
{
	UGameUserSettings* U = UGameUserSettings::GetGameUserSettings();
	if (!TestNotNull(TEXT("game user settings"), U)) return false;
	const ei::options::Values Before = EIOptions::Values();
	const float CapBefore = U->GetFrameRateLimit();
	ON_SCOPE_EXIT
	{
		EIOptions::Commit(Before);
		U->SetFrameRateLimit(CapBefore);
		U->ApplyNonResolutionSettings();
	};
	// Start from a 60 FPS cap in force, as a handheld before its test.
	if (!TestTrue(TEXT("a 60 FPS cap"), EIOptions::Commit({{"fps_limit", 2}}))) return false;
	TestEqual(TEXT("60 in force"), U->GetFrameRateLimit(), 60.0f);

	// The detection's order: Preview, then Commit of the same row (before: saved 30, still capped at 60).
	EIOptions::Preview({{"fps_limit", 1}});
	if (!TestTrue(TEXT("the result is saved"), EIOptions::Commit({{"fps_limit", 1}}))) return false;
	TestEqual(TEXT("the saved cap"), EIOptions::Get("fps_limit"), 1);
	TestEqual(TEXT("the cap in force is the saved one"), U->GetFrameRateLimit(), float(ei::options::fpsLimit(1)));

	// Control: an ordinary change of the row applies at once.
	if (!TestTrue(TEXT("a manual change"), EIOptions::Commit({{"fps_limit", 2}}))) return false;
	TestEqual(TEXT("60 again"), U->GetFrameRateLimit(), 60.0f);
	return !HasAnyErrors();
}
#endif
