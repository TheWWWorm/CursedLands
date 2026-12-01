#if WITH_DEV_AUTOMATION_TESTS
// AUD-b74cfab: Open and Close kept the scrollbars' hold states, which only the page's mouse-up cleared. An arrow held
// while Escape closed the page, released over the field, kept scrolling the list when the page opened again.
#include "EIZoneObjectives.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIObjectivesHoldResetTest, "CursedLands.UI.ObjectivesHoldEndsWithThePage",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIObjectivesHoldResetTest::RunTest(const FString& Parameters)
{
	const TSharedRef<SEIZoneObjectives> Page = SNew(SEIZoneObjectives);
	Page->Open(SEIZoneObjectives::EMode::Field, TEXT("gz1g"), {}, {}, nullptr);
	// The list's down arrow, the description's up arrow and the zone text's thumb held; Escape closes the page.
	Page->ListBar.held = 3;
	Page->DescBar.held = 2;
	Page->ZoneBar.held = 1;
	Page->Close();
	TestTrue(TEXT("closing ends the holds"), Page->ListBar.held == 0 && Page->DescBar.held == 0 && Page->ZoneBar.held == 0);
	// A hold set while hidden (no release ever reached the page) does not survive the next opening either.
	Page->ListBar.held = 3;
	Page->Open(SEIZoneObjectives::EMode::Field, TEXT("gz1g"), {}, {}, nullptr);
	TestEqual(TEXT("the reopened list holds nothing (before: it scrolled on)"), Page->ListBar.held, 0);
	Page->ListBar.maxPos = 8.0f;
	const float Pos = Page->ListBar.pos;
	Page->Tick(FGeometry(), 0.0, 0.25f);
	TestEqual(TEXT("and stays where it opened"), Page->ListBar.pos, Pos);
	Page->Close();
	return !HasAnyErrors();
}
#endif
