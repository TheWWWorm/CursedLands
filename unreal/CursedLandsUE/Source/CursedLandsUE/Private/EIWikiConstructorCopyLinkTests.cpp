#if WITH_DEV_AUTOMATION_TESTS
// PAR-56b7772: the constructor has its own Copy link, which shares the draft: an item's draft spell and craft=1
// (wiki_panel.gd _copy_link). Before, it had none, and the article's link after Apply carried neither.
#include "EIWiki.h"
#include "EIWikiConstructor.h"
#include "EIGameData.h"
#include "EIFormats_wikibrowse.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiConstructorCopyLinkTest, "CursedLands.Wiki.Constructor.CopyLinkSharesTheDraft",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIWikiConstructorCopyLinkTest::RunTest(const FString& Parameters)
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
		if (!Wiki->CanWorkbench()) continue;
		Wiki->OpenWorkbench();
		if (Wiki->Workbench.IsValid() && Wiki->Workbench->IsUp() && Wiki->Workbench->SpellChoices.Num() > 1) { Key = K; break; }
		Wiki->CloseWorkbench();
	}
	if (!TestFalse(TEXT("an item the constructor opens on, with spells to choose"), Key.IsEmpty())) return false;
	SEIWikiConstructor& Bench = *Wiki->Workbench;
	Bench.SpellBox->SetSelectedItem(Bench.SpellChoices[1]);
	const std::string Spell = Bench.DraftState().spell;
	if (!TestFalse(TEXT("the draft has a spell"), Spell.empty())) return false;

	Wiki->LastCopiedLink.Reset();
	Bench.LinkCopied.ExecuteIfBound();  // the constructor's Copy link button
	const FString Link = Wiki->LastCopiedLink;
	AddInfo(Link);
	TestTrue(TEXT("the constructor copies a link (before: no button)"), !Link.IsEmpty());
	TestTrue(TEXT("it opens the constructor on the site"), Link.EndsWith(TEXT("&craft=1")));
	const std::string Base = Spell.substr(0, Spell.find('{'));
	TestTrue(TEXT("it carries the draft's spell"), Link.Contains(FString(TEXT("&spell=")) + UTF8_TO_TCHAR(ei::wiki::browse::uriEncode(Base).c_str())));
	TestFalse(TEXT("the constructor stays open"), !Bench.IsUp());

	Wiki->CloseWorkbench();
	Wiki->LastCopiedLink.Reset();
	Wiki->CopyLink();
	TestFalse(TEXT("the article's own link has no craft=1"), Wiki->LastCopiedLink.Contains(TEXT("craft=1")));
	return true;
}
#endif
