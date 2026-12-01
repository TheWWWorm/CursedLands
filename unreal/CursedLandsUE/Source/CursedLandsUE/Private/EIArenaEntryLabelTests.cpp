#if WITH_DEV_AUTOMATION_TESTS
// CL-483: the main menu's entry to the Trials of the Allods screen is named Autochess, in every language.
#include "EIArenaEntry.h"
#include "EIText.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaEntryLabelTest, "CursedLands.Arena.Menu.EntryIsAutochess",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaEntryLabelTest::RunTest(const FString& Parameters)
{
    const FString Was = EIText::Language();
    ON_SCOPE_EXIT { EIText::SetLanguage(Was); };
    const TPair<const TCHAR*, const TCHAR*> Expected[] = {{TEXT("en"), TEXT("Autochess")}, {TEXT("ru"), TEXT("Автошахматы")}, {TEXT("de"), TEXT("Autochess")}};
    for (const auto& Row : Expected)
    {
        EIText::SetLanguage(Row.Key);
        const TSharedRef<SEIArenaEntry> Entry = SNew(SEIArenaEntry);
        TestEqual(FString::Printf(TEXT("the menu entry in %s (before: Trials of the Allods)"), Row.Key), Entry->Label(), FString(Row.Value));
    }
    return !HasAnyErrors();
}
#endif
