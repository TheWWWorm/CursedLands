#if WITH_DEV_AUTOMATION_TESTS
// CL-692: the loading cover falls back to counting ticks once the viewport has not drawn for ten seconds. Before, the
// fallback asked for no draw at all and more than 600 ticks: about 20 s at 30 Hz and 5 s at 120 Hz, and never once the
// viewport had drawn a single time.
#include "EILoadingScreen.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILoadingCoverStallTest, "CursedLands.Loading.StalledViewportFallsBackAfterTenSeconds",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEILoadingCoverStallTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (Context.World() && Context.World()->GetGameInstance()) { Game = Context.World()->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), Game)) return false;
	// A cover of its own over a finished load, as End leaves one: no picture, no window and no ticker. The stall is
	// made by moving its last draw back in time, so nothing here waits.
	const auto Finishing = [Game]
	{
		auto* Screen = NewObject<UEILoadingScreen>(Game);
		Screen->bUp = Screen->bFinishing = true;
		Screen->LastViewportDraw = FPlatformTime::Seconds();
		return Screen;
	};
	for (const int32 Hz : {30, 120})
		for (const int32 Draws : {0, 1})
		{
			const FString Case = FString::Printf(TEXT("%d draws at %d Hz"), Draws, Hz);
			UEILoadingScreen* Screen = Finishing();
			for (int32 I = 0; I < Draws; ++I) Screen->OnViewportDrawn(nullptr);
			bool bKept = true;
			for (int32 Tick = 1; Tick <= Hz * 9; ++Tick)
			{
				Screen->LastViewportDraw = FPlatformTime::Seconds() - double(Tick) / Hz;
				bKept &= Screen->TickCover(1.0f / Hz);
			}
			TestTrue(Case + TEXT(": the cover stays for nine seconds without another draw"), bKept && Screen->bUp);
			TestFalse(Case + TEXT(": and waits for the viewport still (before: five seconds at 120 Hz)"), Screen->bCoverTickFallback);
			Screen->LastViewportDraw = FPlatformTime::Seconds() - 10.01;
			bool bMore = Screen->TickCover(1.0f / Hz);
			TestTrue(Case + TEXT(": ten seconds without a draw start the fallback (before: 20 s at 30 Hz, never after one draw)"),
				Screen->bCoverTickFallback);
			for (int32 I = 0; I < 3 && bMore; ++I) bMore = Screen->TickCover(1.0f / Hz);
			TestTrue(Case + TEXT(": a few steady ticks then take the cover down"), !bMore && !Screen->bUp);
		}

	// Draws that come back in time take the cover down themselves.
	UEILoadingScreen* Resumed = Finishing();
	Resumed->OnViewportDrawn(nullptr);
	Resumed->LastViewportDraw = FPlatformTime::Seconds() - 9.0;
	TestTrue(TEXT("a nine-second stall keeps the cover"), Resumed->TickCover(1.0f / 60));
	for (int32 I = 0; I < 8; ++I) Resumed->OnViewportDrawn(nullptr);
	TestFalse(TEXT("the resumed draws take it down"), Resumed->TickCover(1.0f / 60));
	TestTrue(TEXT("without the fallback"), !Resumed->bCoverTickFallback && !Resumed->bUp);
	return !HasAnyErrors();
}
#endif
