#if WITH_DEV_AUTOMATION_TESTS
// PAR-59d7bc6: the home page did not scroll (Godot's WikiHome is a ScrollContainer), so below about 1080 lines its
// lowest guide rows ran off the panel and could not be reached. It now scrolls in the article like a page.
#include "EIWiki.h"
#include "EIGameData.h"
#include "EIWikiCampaign.h"
#include "EIWikiPlannerText.h"
#include "EIWikiPlanner.h"
#include "EIWikiReference.h"
#include "EIFormats_wikiplan.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiHomeScrollTest, "CursedLands.Wiki.Home.LowestRowReachableBelow1080",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIWikiHomeScrollTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) { World = W; break; }
	if (!TestNotNull(TEXT("game world"), World)) return false;
	UEIGameDataSubsystem* Data = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen())) return false;
	if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
	const TSharedRef<SEIWiki> Wiki = SNew(SEIWiki);
	Wiki->Setup(World);
	ON_SCOPE_EXIT { Wiki->Close(); Wiki->ReleaseControls(); };
	Wiki->Open();
	if (!TestTrue(TEXT("the wiki opens"), Wiki->IsUp())) return false;
	TestEqual(TEXT("home"), Wiki->Current, FString(TEXT("home")));
	Wiki->LastSize = FVector2f(1280, 720);
	const auto F = Wiki->Layout(Wiki->LastSize);
	const auto Unscrolled = Wiki->HomeButtons(F);
	if (!TestTrue(TEXT("the home page has its rows"), Unscrolled.Num() > 3)) return false;
	TestTrue(TEXT("at 720 lines the lowest row starts below the article (the case)"), Unscrolled.Last().Box.Max.Y > F.Article.Max.Y);
	TestTrue(TEXT("the home page scrolls (before: 0)"), Wiki->ArticleScrollMax() > 0);
	Wiki->SetArticleScroll(1e6f);
	const auto Rows = Wiki->HomeButtons(F);
	const auto& Last = Rows.Last();
	TestTrue(TEXT("scrolled down, the lowest row is inside the article"), Last.Box.Min.Y >= F.Article.Min.Y && Last.Box.Max.Y <= F.Article.Max.Y + .5f);
	const FString Target = Last.Target;
	Wiki->ClickAt(Last.Box.GetCenter());
	TestEqual(TEXT("and a click opens it"), Wiki->Current, Target);
	return true;
}
#endif
