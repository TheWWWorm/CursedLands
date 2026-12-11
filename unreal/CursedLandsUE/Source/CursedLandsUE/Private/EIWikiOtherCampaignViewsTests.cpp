#if WITH_DEV_AUTOMATION_TESTS
// PAR-4d7ddce (extends CL-536): while the wiki browsed the other campaign, the build planner's slots and doll were
// drawn from the running campaign's archives, and the home page left out its sword and spell. They now read the
// browsed campaign's (EIWikiCampaign::Asset, the rule the article's preview uses). Needs the other campaign: run with
// -EIWikiRoots=<campaign>=<folder>; without it the test warns and checks nothing.
#include "EIWiki.h"
#include "EIWikiCampaign.h"
#include "EIWikiPlanner.h"
#include "EIPortraits.h"
#include "EIFigureComponent.h"
#include "Widgets/SWindow.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiOtherCampaignViewsTest, "CursedLands.Wiki.Campaign.OtherCampaignViews",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIWikiOtherCampaignViewsTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) { World = W; break; }
	if (!TestNotNull(TEXT("game world"), World)) return false;
	UEIGameDataSubsystem* Data = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen())) return false;
	if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
	const FString Other = Data->CampaignId() == TEXT("lost_in_astral") ? TEXT("cursed_lands") : TEXT("lost_in_astral");
	if (!EIWikiCampaign::Available(*Data, Other))
	{
		AddWarning(FString::Printf(TEXT("%s is not installed: run with -EIWikiRoots=%s=<folder>"), *Other, *Other));
		return true;
	}
	const TSharedRef<SEIWiki> Wiki = SNew(SEIWiki);
	Wiki->Setup(World);
	ON_SCOPE_EXIT { Wiki->Close(); Wiki->ReleaseControls(); };
	Wiki->Open();
	if (!TestTrue(TEXT("the wiki opens"), Wiki->IsUp())) return false;
	ON_SCOPE_EXIT { Wiki->SelectCampaign(Data->CampaignId()); };
	Wiki->LastSize = FVector2f(1920, 1080);
	if (!TestTrue(TEXT("the wiki browses the other campaign"), Wiki->SelectCampaign(Other))) return false;
	TSharedRef<SWindow> Window = SNew(SWindow);
	FSlateWindowElementList Out(Window);
	const FGeometry G = FGeometry::MakeRoot(FVector2D(1920, 1080), FSlateLayoutTransform());
	Wiki->Home();
	Wiki->HomeItemBrush[0] = FSlateBrush();
	Wiki->PaintHomeViews(Wiki->Layout(Wiki->LastSize), G, Out, 0);
	TestNotNull(TEXT("the home page's sword view, of the browsed campaign (before: none)"), Wiki->HomeItemBrush[0].GetResourceObject());
	Wiki->OpenPlanner();
	SEIWikiPlanner* Planner = Wiki->PlannerNow();
	if (!TestTrue(TEXT("the planner opens"), Planner && Planner->IsUp())) return false;
	Planner->PaintArt(G, Out, 0);
	AEIPortraits* Stage = AEIPortraits::Get(World);
	UEIFigureComponent* Doll = Stage ? Stage->BoardFigure(TEXT("wiki-plan-doll")) : nullptr;
	if (!TestNotNull(TEXT("the planner's doll"), Doll)) return false;
	TestTrue(FString::Printf(TEXT("the doll is the browsed campaign's (%s; before: the running one's)"), *Doll->Template()),
		Doll->Template().StartsWith(UEIGameDataSubsystem::WikiAssetPrefix));
	return true;
}
#endif
