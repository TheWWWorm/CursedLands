#if WITH_DEV_AUTOMATION_TESTS
// UPS-e35ef7d: with DLSS frame generation the counter's "presented" rate is Streamline's estimate (the average rendered
// rate times the frames presented per rendered frame), not a count of presents, yet it read like FSR's measured rate.
// The DLSS line is marked "≈" in English, Russian and German; FSR's measured line and the plain counter are unchanged.
#include "EIText.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

TArray<FString> EIFpsOverlayLines(float RenderedFps, int32 Generator, float Presented, int32 PresentedFrames);

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFpsOverlayEstimateTest, "CursedLands.Options.FpsCounterMarksTheDlssEstimate",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFpsOverlayEstimateTest::RunTest(const FString& Parameters)
{
	const FString Was = EIText::Language();
	ON_SCOPE_EXIT {EIText::SetLanguage(Was);};
	struct FWant { const TCHAR* Lang; const TCHAR* Rendered; const TCHAR* Estimate; const TCHAR* Measured; };
	for (const FWant& W : {FWant{TEXT("en"), TEXT("60 FPS rendered"), TEXT("≈120 FPS presented"), TEXT("118 FPS presented")},
		FWant{TEXT("ru"), TEXT("60 FPS отрисовано"), TEXT("≈120 FPS выведено"), TEXT("118 FPS выведено")},
		FWant{TEXT("de"), TEXT("60 FPS gerendert"), TEXT("≈120 FPS ausgegeben"), TEXT("118 FPS ausgegeben")}})
	{
		EIText::SetLanguage(W.Lang);
		const TArray<FString> Dlss = EIFpsOverlayLines(57.0f, 1, 120.0f, 2);
		TestEqual(FString(W.Lang) + TEXT(": DLSS lines"), Dlss.Num(), 2);
		if (Dlss.Num() == 2)
		{
			TestEqual(FString(W.Lang) + TEXT(": DLSS rendered, from Streamline's window"), Dlss[0], FString(W.Rendered));
			TestEqual(FString(W.Lang) + TEXT(": DLSS presented is an estimate (before: no mark)"), Dlss[1], FString(W.Estimate));
		}
		const TArray<FString> Fsr = EIFpsOverlayLines(60.0f, 2, 118.0f, 0);
		if (TestEqual(FString(W.Lang) + TEXT(": FSR lines"), Fsr.Num(), 2))
		{
			TestEqual(FString(W.Lang) + TEXT(": FSR rendered"), Fsr[0], FString(W.Rendered));
			TestEqual(FString(W.Lang) + TEXT(": FSR's measured rate has no mark"), Fsr[1], FString(W.Measured));
		}
	}
	EIText::SetLanguage(TEXT("en"));
	const TArray<FString> Plain = EIFpsOverlayLines(59.6f, 0, -1.0f, 0);
	TestTrue(TEXT("no generator: one plain line"), Plain.Num() == 1 && Plain[0] == TEXT("60 FPS"));
	const TArray<FString> Pending = EIFpsOverlayLines(60.0f, 1, -1.0f, 0);
	TestTrue(TEXT("no sample yet"), Pending.Num() == 2 && Pending[1] == TEXT("Presented FPS: …"));
	return !HasAnyErrors();
}
#endif
