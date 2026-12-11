#if WITH_DEV_AUTOMATION_TESTS
// PAR-bc72622: wiki_panel.gd:254-269. A campaign tab whose campaign is not installed is disabled, and its tip says
// "Install this campaign through Game files to browse its wiki."; an available one's tip is "Browse this campaign
// without changing the current game."; a campaign whose data could not be read says so in the sidebar status, seen on
// every page. The port clicked a dim tab into SelectCampaign, whose refusal went to a status slot with no size on the
// home page, and the tabs had no tips.
#include "EIWiki.h"
#include "EIWikiCampaign.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiCampaignTabTest, "CursedLands.Wiki.Campaign.UninstalledTabAnswers",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIWikiCampaignTabTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) { World = W; break; }
	if (!TestNotNull(TEXT("game world"), World)) return false;
	UEIGameDataSubsystem* Data = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen())) return false;
	if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
	const TArray<FString>& Campaigns = EIWikiCampaign::Campaigns();
	int32 Own = INDEX_NONE, Missing = INDEX_NONE;
	for (int32 I = 0; I < 2; ++I)
	{
		if (Campaigns[I] == Data->CampaignId()) Own = I;
		else if (!EIWikiCampaign::Available(*Data, Campaigns[I])) Missing = I;
	}
	if (!TestTrue(TEXT("the running campaign has a tab"), Own != INDEX_NONE)) return false;
	if (Missing == INDEX_NONE)
	{
		AddWarning(TEXT("both campaigns are installed here: the uninstalled tab is not checked"));
	}
	const TSharedRef<SEIWiki> Wiki = SNew(SEIWiki);
	Wiki->Setup(World);
	ON_SCOPE_EXIT { Wiki->SelectCampaign(Data->CampaignId()); Wiki->Close(); Wiki->ReleaseControls(); };
	Wiki->Open();
	if (!TestTrue(TEXT("the wiki opens"), Wiki->IsUp())) return false;
	Wiki->LastSize = FVector2f(1920, 1080);
	Wiki->Home();
	const SEIWiki::FWikiFrame F = Wiki->Layout(Wiki->LastSize);
	const FString Browse = Wiki->PageT("Browse this campaign without changing the current game.");
	const FString Install = Wiki->PageT("Install this campaign through Game files to browse its wiki.");
	TestEqual(TEXT("the running campaign's tab tip (before: none)"), Wiki->TipUnder(F, F.CampaignTab[Own].GetCenter()), Browse);
	if (Missing != INDEX_NONE)
	{
		TestEqual(TEXT("the uninstalled tab's tip (before: none)"), Wiki->TipUnder(F, F.CampaignTab[Missing].GetCenter()), Install);
		Wiki->ClickAt(F.CampaignTab[Missing].GetCenter());
		TestEqual(TEXT("a click on the disabled tab changes nothing"), EIWikiCampaign::Selected(*Data), Data->CampaignId());
		TestTrue(TEXT("and gives no refusal (the tab is disabled)"), Wiki->CreationStatus.IsEmpty());
		TestEqual(TEXT("the page stays home"), Wiki->Current, FString(TEXT("home")));
	}
	// A refusal on the home page (an installed campaign whose data could not be read): it has a place in the sidebar.
	Wiki->CreationStatus = TEXT("The installed campaign data could not be read.");
	const SEIWiki::FWikiFrame R = Wiki->Layout(Wiki->LastSize);
	TestTrue(TEXT("the home page's refusal has a box (before: zero height)"), R.ActionStatus.GetSize().Y > 0.0f && R.ActionStatus.GetSize().X > 0.0f);
	TestTrue(TEXT("in the sidebar, above the results line"), R.ActionStatus.Max.Y <= R.Status.Min.Y && R.ActionStatus.Max.X <= R.Paper.Min.X);
	TestTrue(TEXT("the results list ends above it"), R.List.Max.Y <= R.ActionStatus.Min.Y);
	Wiki->CreationStatus.Reset();
	return !HasAnyErrors();
}
#endif
