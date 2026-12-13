#if WITH_DEV_AUTOMATION_TESTS
// PAR-6515777: a creature's mark on a map belongs to that history visit (WikiPanel's history entry highlight). Before,
// it was kept per map: visiting the same map again from another page cleared it, and Back to the first visit lost it.
#include "EIFormats_wikisearch.h"
#include "EIWiki.h"
#include "EIGameData.h"
#include "EIFormats_wikipage.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiMapMarkFollowsTheVisitTest, "CursedLands.Wiki.Map.MarkFollowsTheVisit",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIWikiMapMarkFollowsTheVisitTest::RunTest(const FString& Parameters)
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
	FString Creature, Map, Item;
	for (const auto& [PageKey, Page] : Wiki->Pages)
	{
		const FString K = UTF8_TO_TCHAR(PageKey.c_str());
		if (Creature.IsEmpty() && K.StartsWith(TEXT("creature/"))) Creature = K;
		if (Map.IsEmpty() && K.StartsWith(TEXT("map/"))) Map = K;
		if (Item.IsEmpty() && K.StartsWith(TEXT("item/"))) Item = K;
	}
	if (!TestTrue(TEXT("a creature, a map and an item page"), !Creature.IsEmpty() && !Map.IsEmpty() && !Item.IsEmpty())) return false;
	const FString Mark = UTF8_TO_TCHAR(ei::wiki::page::godotKey(TCHAR_TO_UTF8(*Creature)).c_str());

	Wiki->Navigate(Creature);
	Wiki->Navigate(Map);
	TestEqual(TEXT("the map from the creature marks it"), Wiki->MapHighlightNow(), Mark);
	Wiki->Navigate(Item);
	Wiki->Navigate(Map);
	TestTrue(TEXT("the same map from another page has no mark"), Wiki->MapHighlightNow().IsEmpty());
	Wiki->MapKinds[2] = false;
	Wiki->HistoryStep(-1);
	Wiki->HistoryStep(-1);
	TestEqual(TEXT("Back reaches the first map visit"), Wiki->Current, Map);
	TestEqual(TEXT("which marks the creature again (before: no mark)"), Wiki->MapHighlightNow(), Mark);
	TestTrue(TEXT("and shows the creatures"), Wiki->MapKindOn(2));
	Wiki->HistoryStep(1);
	Wiki->HistoryStep(1);
	TestTrue(TEXT("Forward to the second visit: still no mark"), Wiki->MapHighlightNow().IsEmpty());
	return true;
}

// PAR-1e19291: the rows' subtitles (island, map) are searched: an island name finds its maps.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiSearchSubtitlesTest, "CursedLands.Wiki.Search.SubtitleWordsFindThePage",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIWikiSearchSubtitlesTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* W = Context.World(); W && W->GetGameInstance()) { World = W; break; }
	if (!TestNotNull(TEXT("game world"), World)) return false;
	UEIGameDataSubsystem* Data = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen() && FSlateApplication::IsInitialized())) return false;
	const TSharedRef<SEIWiki> Wiki = SNew(SEIWiki);
	Wiki->Setup(World);
	ON_SCOPE_EXIT { Wiki->Close(); Wiki->ReleaseControls(); };
	Wiki->Open();
	if (!TestTrue(TEXT("the wiki opens"), Wiki->IsUp())) return false;
	int32 Checked = 0, Found = 0;
	for (const TPair<FString, FString>& Row : Wiki->Subtitles)
	{
		if (!Row.Key.StartsWith(TEXT("map/"))) continue;
		const auto Page = Wiki->Pages.find(TCHAR_TO_UTF8(*Row.Key));
		if (Page == Wiki->Pages.end()) continue;
		const FString Own = (FString(UTF8_TO_TCHAR(Page->second.title.c_str())) + TEXT(" ") + UTF8_TO_TCHAR(Page->second.body.c_str())).ToLower();
		TArray<FString> Words;
		Row.Value.ParseIntoArray(Words, TEXT(" "));
		for (FString Word : Words)
		{
			Word.TrimStartAndEndInline();
			if (Word.Len() < 4 || Own.Contains(Word.ToLower())) continue;     // a word the page does not carry itself
			++Checked;
			bool bHit = false;
			for (const auto& Hit : Wiki->SearchIndex.query(TCHAR_TO_UTF8(*Word))) bHit |= Hit.key == TCHAR_TO_UTF8(*Row.Key);
			Found += bHit ? 1 : 0;
			if (!bHit) AddError(FString::Printf(TEXT("'%s' (from %s's subtitle) does not find it"), *Word, *Row.Key));
			break;
		}
		if (Checked >= 12) break;
	}
	TestTrue(TEXT("some map subtitle has a word its page does not carry"), Checked > 0);
	TestEqual(TEXT("every such word finds its map (before: none did)"), Found, Checked);
	return !HasAnyErrors();
}
#endif
