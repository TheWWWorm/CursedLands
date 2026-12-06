#if WITH_DEV_AUTOMATION_TESTS
// AUD-d427e64: under path tracing the sky capture's lower hemisphere holds the tracer's ground share of the fill, and
// only a new capture changes it. The ambient's rule alone recaptured a Gipat day five times, so late in the evening the
// ground still had the morning's share (red 0.090 against 0.136 at 22.25 h). The daylight's admission rule
// (EISkyGround::Recapture, which UEIDaylightSubsystem::Apply calls) now also recaptures when the share has drifted.
// This walks the original's Gipat table a game minute at a time through that rule, as Apply does.
#include "EISkyGround.h"
#include "EIGameData.h"
#include "EIFormats.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISkyGroundTest, "CursedLands.Rendering.Daylight.SkyGroundFollowsThePalette",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISkyGroundTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance())
			{
				GI = W->GetGameInstance();
				break;
			}
	UEIGameDataSubsystem* Data = GI ? GI->GetSubsystem<UEIGameDataSubsystem>() : nullptr;
	if (!TestTrue(TEXT("the original's data is open (-EIRoot)"), Data && Data->IsOpen())) return false;
	const ei::Bytes Ini = Data->Game().readFile(ei::daylight::lightsFile("gipat", false));
	if (!TestTrue(TEXT("Gipat's lights table"), !Ini.empty())) return false;
	const ei::daylight::Lights Lights = ei::daylight::parseLights(std::string(Ini.begin(), Ini.end()));
	const auto A = [](const ei::daylight::Rgb& C) { return std::array<float, 3>{C.r, C.g, C.b}; };
	// Apply's inputs: the ambient the capture is keyed on and the path tracer's palette.
	const auto Palette = [&](float Hour) { return ei::gfx::pathSky(A(Lights.sample("sunlight", Hour)), A(Lights.sample("ambient", Hour)), A(Lights.sample("sky", Hour))); };
	const auto Linear = [](float C) { return C <= 0.04045f ? C / 12.92f : FMath::Pow((C + 0.055f) / 1.055f, 2.4f); };
	const auto Ambient = [&](float Hour) { const auto C = Lights.sample("ambient", Hour); return std::array<float, 3>{Linear(C.r), Linear(C.g), Linear(C.b)}; };

	struct FRun { int32 Captures = 0; float Worst = 0.0f, WorstHour = 0.0f; std::array<float, 3> Late{}; };
	const auto Walk = [&](bool bGroundRule)
	{
		FRun Run;
		std::array<float, 3> CapturedAmbient{}, CapturedShare{};
		for (int32 Minute = 0; Minute <= 24 * 60; ++Minute)
		{
			const float Hour = Minute / 60.0f;
			const std::array<float, 3> NowAmbient = Ambient(Hour), Share = EISkyGround::Share(Palette(Hour));
			const bool bTake = bGroundRule ? EISkyGround::Recapture(Run.Captures, false, CapturedAmbient, NowAmbient, true, CapturedShare, Share)
				: ei::gfx::skyRecapture(Run.Captures, CapturedAmbient, NowAmbient);
			if (bTake) { CapturedAmbient = NowAmbient; CapturedShare = Share; ++Run.Captures; }
			for (int32 C = 0; C < 3; ++C)
			{
				const float Drift = FMath::Abs(CapturedShare[C] - Share[C]) / FMath::Max(Share[C], 1e-4f);
				if (Drift > Run.Worst) { Run.Worst = Drift; Run.WorstHour = Hour; }
			}
			if (Minute == 22 * 60 + 15) Run.Late = CapturedShare;
		}
		return Run;
	};
	const FRun Before = Walk(false), After = Walk(true);
	const std::array<float, 3> Late = EISkyGround::Share(Palette(22.25f));
	AddInfo(FString::Printf(TEXT("ambient rule: %d captures, worst drift %.3f at %.2f h, 22.25 h red %.4f (now %.4f)"),
		Before.Captures, Before.Worst, Before.WorstHour, Before.Late[0], Late[0]));
	AddInfo(FString::Printf(TEXT("with the ground: %d captures, worst drift %.3f at %.2f h, 22.25 h red %.4f"),
		After.Captures, After.Worst, After.WorstHour, After.Late[0]));
	TestTrue(TEXT("the ambient's rule alone left the evening ground on an old share (the report)"), Before.Worst > 0.25f);
	TestTrue(TEXT("now the ground never drifts more than a minute past the tolerance"), After.Worst <= EISkyGround::ShareTolerance * 1.5f);
	TestTrue(TEXT("at 22.25 h the ground is the evening's"), FMath::Abs(After.Late[0] - Late[0]) <= EISkyGround::ShareTolerance * Late[0]);
	TestTrue(TEXT("at a bounded cost: a few dozen captures a day at most"), After.Captures <= 40);
	// Raster and Lumen worlds keep the ambient's rule: no ground share there.
	TestFalse(TEXT("no extra capture without path tracing"), EISkyGround::Recapture(3, false, {1, 1, 1}, {1, 1, 1}, false, {0.1f, 0.1f, 0.1f}, {0.2f, 0.2f, 0.2f}));
	TestTrue(TEXT("a change of mode still recaptures"), EISkyGround::Recapture(3, true, {1, 1, 1}, {1, 1, 1}, false, {}, {}));
	return !HasAnyErrors();
}
#endif
