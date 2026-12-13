#if WITH_DEV_AUTOMATION_TESTS
// AUD-ace5f5e: the camp's and the objectives' forced help expands their screen hint, whose card draws a Guide button, but
// FEIScreenHint::Click tested only "?" and "x": a Guide click fell through to the screen below. It now opens the card's
// topic in the guide (TutorialPanel.open_guide).
#include "EIOptions.h"
#include "EIGuide.h"
#include "EIHUD.h"
#include "EITutorial.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScreenHintGuideTest, "CursedLands.Tutorial.ScreenHintGuideOpensArticle",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScreenHintGuideTest::RunTest(const FString& Parameters)
{
	AEIHUD* Hud = nullptr;
	UWorld* World = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->IsGameWorld())
				if (APlayerController* PC = W->GetFirstPlayerController(); PC && Cast<AEIHUD>(PC->GetHUD()))
				{
					World = W;
					Hud = Cast<AEIHUD>(PC->GetHUD());
					break;
				}
	if (!TestNotNull(TEXT("a game world with the HUD"), Hud)) return false;
	const ei::tutorial::Progress Before = EITutorial::Progress();
	ON_SCOPE_EXIT
	{
		if (Hud->Guide.IsValid()) Hud->Guide->Close();
		EITutorial::Progress() = Before;
		EITutorial::Save();
	};
	FEIScreenHint Hint;
	Hint.Show(World, TEXT("camp_repair"), true);  // the help key on the repair page
	EITutorial::FLayout L;
	L.X = 20.0f;
	L.Bottom = 580.0f;
	Hint.Card = EITutorial::Lay(Hint.Hints, L);
	if (!TestTrue(TEXT("the forced help shows the expanded card's Guide"), Hint.Card.bShown && Hint.Card.Guide.bIsValid)) return false;
	const APlayerController* Seat = World->GetFirstPlayerController();
	const bool bWasPaused = Seat->IsPaused();
	const int32 Opens = Hud->GuideOpens;
	TestTrue(TEXT("a click on Guide is the card's (before: it fell through to the screen)"), Hint.Click(World, Hint.Card.Guide.GetCenter()));
	TestEqual(TEXT("the guide opens"), Hud->GuideOpens, Opens + 1);
	TestTrue(TEXT("at the card's topic"), Hud->Guide.IsValid() && Hud->Guide->IsUp() && Hud->Guide->Current == TEXT("camp_repair"));
	TestFalse(TEXT("the card closes"), Hint.Hints.visible);
	TestTrue(TEXT("the topic is read"), ei::tutorial::has(EITutorial::Progress(), "camp_repair", "read"));
	TestFalse(TEXT("a closed card takes no more clicks"), Hint.Click(World, Hint.Card.Guide.GetCenter()));
	// AUD-7af7d80: a solo game stands still under the guide.
	TestTrue(TEXT("the game is paused while the guide is up (before: running)"), Seat->IsPaused());
	Hud->Guide->Close();
	TestEqual(TEXT("and closing it gives back the state it found"), Seat->IsPaused(), bWasPaused);
	return !HasAnyErrors();
}
// AUD-d9f1f9c: TutorialPanel._process admits a queued lesson only while hints are on. Queued, then switched off, the lesson
// waits (and shows when hints come back); read by hand and closed, it is not queued again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScreenHintOffTest, "CursedLands.Tutorial.HintsOffKeepTheQueuedLesson",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScreenHintOffTest::RunTest(const FString& Parameters)
{
	const ei::tutorial::Progress Before = EITutorial::Progress();
	const int32 WasOn = EIOptions::Get("show_tutorial");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("show_tutorial", WasOn);
		EITutorial::Progress() = Before;
		EITutorial::Save();
	};

	// 1. A first visit queues the lesson with hints on; hints are switched off before the first usable tick.
	EITutorial::Progress() = ei::tutorial::Progress();
	EIOptions::Set("show_tutorial", 1);
	FEIScreenHint Hint;
	Hint.Show(nullptr, TEXT("camp_repair"), false);
	if (!TestTrue(TEXT("the first visit queues the lesson"), Hint.Hints.pending == "camp_repair")) return false;
	EIOptions::Set("show_tutorial", 0);
	for (int32 Tick = 0; Tick < 3; ++Tick) Hint.Update(nullptr, true);
	TestEqual(TEXT("no cue with hints off (before: one, at the first usable tick)"), Hint.Cues, 0);
	TestFalse(TEXT("no card was presented"), Hint.Hints.visible || Hint.Hints.presented > 0);
	TestFalse(TEXT("the lesson is not marked shown (before: it was, and a later save wrote it)"),
		ei::tutorial::has(EITutorial::Progress(), "camp_repair", "shown"));
	TestTrue(TEXT("it waits in the queue"), Hint.Hints.pending == "camp_repair");
	// Hints back on: the waiting lesson is shown, once.
	EIOptions::Set("show_tutorial", 1);
	Hint.Update(nullptr, true);
	TestEqual(TEXT("with hints on again the waiting lesson is cued"), Hint.Cues, 1);
	TestTrue(TEXT("and shown"), Hint.Hints.visible && ei::tutorial::has(EITutorial::Progress(), "camp_repair", "shown"));

	// 2. Queued, then read by hand (the help key's expanded card) and closed: it is not shown a second time by itself.
	EITutorial::Progress() = ei::tutorial::Progress();
	EIOptions::Set("show_tutorial", 1);
	FEIScreenHint Read;
	Read.Show(nullptr, TEXT("camp_repair"), false);
	Read.Show(nullptr, TEXT("camp_repair"), true);
	if (!TestTrue(TEXT("the card is up, read by hand"), Read.Hints.visible && Read.Hints.manual)) return false;
	TestTrue(TEXT("the queue no longer holds the lesson (before: it stayed pending)"), Read.Hints.pending.empty());
	Read.Hints.close(false, EITutorial::Progress());  // the player closes the card
	Read.Hints.quiet = 0.0f;                          // as if the quiet moment after a card had passed
	const int32 Cues = Read.Cues;
	Read.Update(nullptr, true);
	TestEqual(TEXT("no second, automatic presentation (before: one)"), Read.Cues, Cues);
	TestFalse(TEXT("and no card"), Read.Hints.visible);
	return !HasAnyErrors();
}

#endif
