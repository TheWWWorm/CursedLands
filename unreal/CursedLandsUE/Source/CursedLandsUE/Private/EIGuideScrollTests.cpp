#if WITH_DEV_AUTOMATION_TESTS
// AUD-ee99d5e: Up and Down chose a guide entry below the list's clipped edge without scrolling, and opening a late topic
// directly started the list at the top. The guide now scrolls the chosen row into view (wiki_results.gd).
#include "EIGameData.h"
#include "EIGuide.h"
#include "EITutorial.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuideScrollTest, "CursedLands.Tutorial.GuideKeepsChosenRowInView",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGuideScrollTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				World = Context.World();
				break;
			}
	if (!TestNotNull(TEXT("a world with an open campaign"), World)) return false;
	// Reading topics marks them read: the player's progress is put back afterwards.
	const ei::tutorial::Progress Before = EITutorial::Progress();
	TSharedRef<SEIGuide> Guide = SNew(SEIGuide);
	Guide->Setup(World);
	ON_SCOPE_EXIT
	{
		Guide->Close();
		EITutorial::Progress() = Before;
		EITutorial::Save();
	};
	const FVector2f Size(800.0f, 600.0f);
	const auto Key = [&Guide](const FKey& K)
	{
		Guide->OnKeyDown(FGeometry(), FKeyEvent(K, FModifierKeysState(), 0, false, 0, 0));
	};
	// Down through the whole list from the top.
	Guide->Open(TEXT("guide/recent"));
	Guide->Arrange(Size);
	if (!TestTrue(TEXT("more entries than the list shows"), Guide->Entries.Num() > 1 && !Guide->EntryShown(Guide->Entries.Num() - 1))) return false;
	for (int32 I = 1; I < Guide->Entries.Num(); ++I) Key(EKeys::Down);
	const int32 Last = Guide->Entries.Num() - 1;
	TestEqual(TEXT("Down reaches the last entry"), Guide->Current, Guide->Entries[Last]);
	TestTrue(TEXT("its row is in view (before: clipped, scroll 0)"), Guide->EntryShown(Last) && Guide->ListScroll > 0.0f);
	// Up from there back to the first.
	for (int32 I = 0; I < Last; ++I) Key(EKeys::Up);
	TestTrue(TEXT("Up brings the first back into view"), Guide->Current == Guide->Entries[0] && Guide->EntryShown(0));
	Guide->Close();
	// A late topic opened directly, before the guide was ever painted at a size.
	TSharedRef<SEIGuide> Fresh = SNew(SEIGuide);
	Fresh->Setup(World);
	ON_SCOPE_EXIT { Fresh->Close(); };
	Fresh->Open(TEXT("guide/recent"));
	const FString Late = Fresh->Entries.Last();
	Fresh->Close();
	Fresh->Open(TEXT("guide/") + Late);
	Fresh->Arrange(Size);
	TestEqual(TEXT("the late topic is chosen"), Fresh->Current, Late);
	TestTrue(TEXT("and shown (before: the list opened at the top)"), Fresh->EntryShown(Fresh->Entries.Num() - 1));
	return !HasAnyErrors();
}
#endif
