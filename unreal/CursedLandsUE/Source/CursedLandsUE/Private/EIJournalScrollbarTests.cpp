#if WITH_DEV_AUTOMATION_TESTS
// AUD-226d081: the journal's painted scroll bar did nothing, and a press on it fell through to the field (a box
// selection or a ground order). ClickJournal, both seats' one function, pages on a track press (a page less one line,
// as Page Down), takes the thumb for a drag, and claims the whole panel; a press outside it is the field's.
#include "EIHUD.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIJournalScrollbarTest, "CursedLands.Campaign.Hud.JournalScrollbar",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIJournalScrollbarTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	AEIHUD* Hud = World->SpawnActor<AEIHUD>();
	if (!TestNotNull(TEXT("a HUD"), Hud)) return false;

	// What DrawJournal leaves: a 400 x 400 panel, a 14 px track on its right edge, 100 lines of which 10 show.
	Hud->SetJournal(true);
	Hud->JournalPanel = FBox2D(FVector2D(100.0, 100.0), FVector2D(500.0, 500.0));
	Hud->JournalTrack = FBox2D(FVector2D(480.0, 110.0), FVector2D(494.0, 490.0));
	Hud->JournalTrackTop = 110.0f;
	Hud->JournalTrackHeight = 380.0f;
	Hud->JournalThumbMin = 20.0f;
	Hud->JournalTotal = 100;
	Hud->JournalVisible = 10;
	Hud->JournalFirst = 0;
	Hud->JournalThumbTop = 0.0f;
	Hud->JournalThumbHeight = 38.0f;  // 380 * 10 / 100
	Hud->JournalLinks.Reset();

	// A press on the track below the thumb is claimed and pages down by visible - 1 (before: nothing, or the field).
	TestTrue(TEXT("the track press is claimed"), Hud->ClickJournal(487.0f, 110.0f + 300.0f));
	TestEqual(TEXT("it pages down one page less a line (before: the painted bar did nothing)"), Hud->JournalFirst, 9);
	TestFalse(TEXT("a track press below the thumb is no thumb grab"), Hud->bJournalThumbDrag);
	TestTrue(TEXT("a second press pages again"), Hud->ClickJournal(487.0f, 110.0f + 300.0f) && Hud->JournalFirst == 18);

	// A press on the thumb is taken for a drag and moves nothing yet. The next draw puts the thumb at line 18's place.
	Hud->JournalThumbTop = 380.0f * 18.0f / 100.0f;
	TestTrue(TEXT("the thumb press is claimed"), Hud->ClickJournal(487.0f, 110.0f + Hud->JournalThumbTop + 5.0f));
	TestTrue(TEXT("and starts a drag"), Hud->bJournalThumbDrag);
	TestEqual(TEXT("holding the thumb where it stands"), Hud->JournalFirst, 18);
	TestTrue(TEXT("the grab point is where the thumb was taken"), FMath::IsNearlyEqual(Hud->JournalThumbGrab, 5.0f, 0.01f));

	// The panel's background (no link, no bar) is claimed too: a PanelContainer stops the click (7ce464753).
	Hud->bJournalThumbDrag = false;
	TestTrue(TEXT("a press on the panel's background is claimed (before: the field got it)"), Hud->ClickJournal(200.0f, 300.0f));
	TestEqual(TEXT("and scrolls nothing"), Hud->JournalFirst, 18);
	// Outside the panel the field plays on.
	TestFalse(TEXT("a press outside the panel is the field's"), Hud->ClickJournal(50.0f, 50.0f));
	// A closed journal claims nothing, bar included.
	Hud->SetJournal(false);
	TestFalse(TEXT("a closed journal claims no press"), Hud->ClickJournal(487.0f, 410.0f));
	return !HasAnyErrors();
}
#endif
