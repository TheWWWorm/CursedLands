#if WITH_DEV_AUTOMATION_TESTS
// PAR-c7aed27: Reload on a creature page with a chosen Appearance did nothing: the page's version went to
// OpenContext, which reads it as an item specification, finds no such item and does not navigate. A page still in the
// catalogue now shows again with its version.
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiReloadAppearanceTest, "CursedLands.Wiki.Catalog.ReloadKeepsTheAppearance",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIWikiReloadAppearanceTest::RunTest(const FString& Parameters)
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
		if (!K.StartsWith(TEXT("creature/"))) continue;
		Wiki->Navigate(K);
		if (Wiki->VersionIds.Num() > 1) { Key = K; break; }
	}
	if (!TestFalse(TEXT("a creature with appearances"), Key.IsEmpty())) return false;
	const FString Chosen = Wiki->VersionIds[1];
	Wiki->ChooseVersion(Chosen);
	if (!TestEqual(TEXT("the appearance is chosen"), Wiki->SelectedVariant(), Chosen)) return false;
	const int32 Before = Wiki->Selections;
	Wiki->Reload();
	TestEqual(TEXT("reload shows the page again (before: nothing)"), Wiki->Selections, Before + 1);
	TestEqual(TEXT("the same page"), Wiki->Current, Key);
	TestEqual(TEXT("the same appearance"), Wiki->SelectedVariant(), Chosen);
	return true;
}
#endif
