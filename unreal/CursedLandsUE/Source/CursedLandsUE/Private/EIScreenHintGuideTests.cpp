#if WITH_DEV_AUTOMATION_TESTS
// AUD-ace5f5e: the camp's and the objectives' forced help expands their screen hint, whose card draws a Guide button, but
// FEIScreenHint::Click tested only "?" and "x": a Guide click fell through to the screen below. It now opens the card's
// topic in the guide (TutorialPanel.open_guide).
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
#endif
