#if WITH_DEV_AUTOMATION_TESTS
// PAR-46fa775: the wiki was no pad panel (SEIWiki was not an IEIPadPanel): a controller had no snap targets, no pad
// close and no history or scroll keys, and over the Esc signpost the signpost stayed the top pad panel, its pause ->
// quicksave shortcut acting under the wiki. wiki_panel.gd joins "pad_panel" with pad_press and pad_targets.
#include "EIGameData.h"
#include "EIPadPanel.h"
#include "EISaveScreens.h"
#include "EIWiki.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiPadPanelTest, "CursedLands.Wiki.Pad.WikiIsAPadPanel",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIWikiPadPanelTest::RunTest(const FString& Parameters)
{
    UWorld* World = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* W = Context.World(); W && W->GetGameInstance()) { World = W; break; }
    if (!TestNotNull(TEXT("game world"), World)) return false;
    UEIGameDataSubsystem* Data = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen())) return false;
    if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
    // A covered Esc signpost takes no shortcut (before: Y quick-saved under the screen on top).
    {
        TSharedRef<SEIEscMenu> Esc = SNew(SEIEscMenu);
        int32 Actions = 0;
        Esc->OnAction = [&Actions](const FString&) { ++Actions; };
        Esc->Open(nullptr);
        ON_SCOPE_EXIT { Esc->SetCovered(false); };
        TestTrue(TEXT("an uncovered signpost quick-saves on Y"), Esc->PadPress(TEXT("pause"), true, false));
        Esc->SetCovered(true);
        TestFalse(TEXT("a covered one does not (before: it did)"), Esc->PadPress(TEXT("pause"), true, false));
        TestFalse(TEXT("nor quick-loads on a held X"), Esc->PadPress(TEXT("context"), false, true));
        TestEqual(TEXT("one shortcut in all"), Actions, 1);
    }
    const TSharedRef<SEIWiki> Wiki = SNew(SEIWiki);
    Wiki->Setup(World);
    ON_SCOPE_EXIT { Wiki->Close(); Wiki->ReleaseControls(); };
    Wiki->Open();
    if (!TestTrue(TEXT("the wiki opens"), Wiki->IsUp())) return false;
    TestTrue(TEXT("the open wiki is the top pad panel (before: never one)"), IEIPadPanel::Top() == static_cast<IEIPadPanel*>(&Wiki.Get()));
    Wiki->LastSize = FVector2f(1280, 720);
    TArray<FBox2D> Targets;
    Wiki->PadTargets(Targets);
    TestTrue(TEXT("it has snap targets"), Targets.Num() > 0);
    if (!TestTrue(TEXT("its list has pages"), Wiki->Results.Num() > 0)) return false;
    const FString Page = Wiki->Results[0];
    Wiki->Navigate(Page);
    TestEqual(TEXT("a page is open"), Wiki->Current, Page);
    TestTrue(TEXT("the left shoulder is the wiki's"), Wiki->PadPress(TEXT("actions"), true));
    TestEqual(TEXT("and steps back (to home)"), Wiki->Current, FString(TEXT("home")));
    Wiki->PadPress(TEXT("items"), true);
    TestEqual(TEXT("the right shoulder steps forward"), Wiki->Current, Page);
    TestFalse(TEXT("other buttons are left to the pad (D-pad snaps)"), Wiki->PadPress(TEXT("interact"), true));
    TestTrue(TEXT("B is the wiki's"), Wiki->PadPress(TEXT("cancel"), true));
    TestFalse(TEXT("and closes it"), Wiki->IsUp());
    TestTrue(TEXT("closed, it is no pad panel"), IEIPadPanel::Top() != static_cast<IEIPadPanel*>(&Wiki.Get()));
    return !HasAnyErrors();
}
#endif
