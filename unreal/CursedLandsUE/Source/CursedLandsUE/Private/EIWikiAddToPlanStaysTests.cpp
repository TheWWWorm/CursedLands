#if WITH_DEV_AUTOMATION_TESTS
// PAR-41e1b90: an article's Add to plan always switched to the planner, also when the plan was full or the entry was
// refused, so the article was left behind for a message. WikiPanel._add_current_to_plan stays on the article and puts
// the outcome in its status line; only the planner's own craft round trip goes back to the planner.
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiAddToPlanStaysTest, "CursedLands.Wiki.Planner.AddToPlanStaysOnTheArticle",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIWikiAddToPlanStaysTest::RunTest(const FString& Parameters)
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
	FString Key;
	for (const auto& [PageKey, Page] : Wiki->Pages)
	{
		const FString K = UTF8_TO_TCHAR(PageKey.c_str());
		if (!K.StartsWith(TEXT("item/"))) continue;
		Wiki->Navigate(K);
		if (Wiki->CanAddPlan()) { Key = K; break; }
	}
	if (!TestFalse(TEXT("an item that can go in a plan"), Key.IsEmpty())) return false;
	Wiki->AddCurrentToPlan();
	TestFalse(TEXT("the planner stays shut (before: it opened)"), Wiki->PlannerNow() && Wiki->PlannerNow()->IsUp());
	TestEqual(TEXT("the article stays"), Wiki->Current, Key);
	TestEqual(TEXT("its status says it was added"), Wiki->CreationStatusNow(), EIWikiPlannerText::T(TEXT("Added to your build plan.")));
	const std::string Campaign = EIWikiReference::Campaign(EIWikiCampaign::Source(*Data));
	auto Found = Wiki->Plans.find(Campaign);
	if (!TestTrue(TEXT("the plan has the entry"), Found != Wiki->Plans.end() && Found->second.entries.size() == 1)) return false;
	auto& Plan = Found->second;
	while (Plan.entries.size() < size_t(ei::wiki::plan::Limit)) Plan.entries.push_back(Plan.entries[0]);
	Wiki->AddCurrentToPlan();
	TestFalse(TEXT("a full plan: the planner stays shut"), Wiki->PlannerNow() && Wiki->PlannerNow()->IsUp());
	TestEqual(TEXT("a full plan: the article stays"), Wiki->Current, Key);
	TestEqual(TEXT("a full plan: the status says so"), Wiki->CreationStatusNow(), EIWikiPlannerText::T(TEXT("A plan can contain up to 32 entries.")));
	TestEqual(TEXT("nothing more was added"), int32(Plan.entries.size()), int32(ei::wiki::plan::Limit));
	return true;
}
#endif
