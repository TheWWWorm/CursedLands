#if WITH_DEV_AUTOMATION_TESTS
// AUD-301e49a: the result volley read its target row in the viewport's current pixels but painted against the
// viewport size saved when the volley was presented, so after a resize from 1920 to 2560 a row at x=2400 was painted
// at x=3200. arena_result_volley.gd keeps 64 px per metre from the top left at any size (_fit on resized): the row's
// point is painted where the row is, before and after the resize.
#include "EIArenaVolley.h"
#include "EIFormats_arena_ui.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaVolleyResizeTest, "CursedLands.Arena.Volley.FollowsResize",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaVolleyResizeTest::RunTest(const FString& Parameters)
{
	namespace aui = ei::arena::ui;
	TSharedRef<SEIArenaVolley> Volley = SNew(SEIArenaVolley).Mode(nullptr);
	FVector2D Row(1800, 120);
	Volley->Present({}, [&Row](FVector2D& Out) { Out = Row; return true; }, 5, false, 1.f, FVector2D(1920, 1080));
	const auto Painted = [&](const FVector2D& Local)
	{
		const aui::VolleyPoint M = aui::volleyMetres(Row.X, Row.Y);
		return Volley->PaintedAt(FVector2D(M.x, M.y), Local);
	};
	Volley->Advance(.01f, FVector2D(1920, 1080));
	TestTrue(TEXT("before the resize the row's point is painted on the row"), Painted(FVector2D(1920, 1080)).Equals(Row, .01));
	// The window grows; the standings row moves with the new layout.
	Row = FVector2D(2400, 120);
	Volley->Advance(.01f, FVector2D(2560, 1440));
	const FVector2D Grown = Painted(FVector2D(2560, 1440));
	TestTrue(FString::Printf(TEXT("after growing to 2560x1440 the row at 2400,120 is painted there (painted %.1f,%.1f)"), Grown.X, Grown.Y), Grown.Equals(Row, .01));
	// And back down.
	Row = FVector2D(1500, 100);
	Volley->Advance(.01f, FVector2D(1600, 900));
	const FVector2D Shrunk = Painted(FVector2D(1600, 900));
	TestTrue(FString::Printf(TEXT("after shrinking to 1600x900 the row at 1500,100 is painted there (painted %.1f,%.1f)"), Shrunk.X, Shrunk.Y), Shrunk.Equals(Row, .01));
	// A Slate scale (DPI) between the viewport's pixels and the widget's units still lands on the row.
	const FVector2D Scaled = Painted(FVector2D(800, 450));
	TestTrue(TEXT("at half the widget size the row is painted at half its pixels"), Scaled.Equals(Row * .5, .01));
	return true;
}

// AUD-bbd78d6: two boards finishing in one tick present two results. A bolt of the first flew to the second's row,
// since the widget kept one target for all; each result's bolts now keep their own row through flight.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaVolleyOwnRowTest, "CursedLands.Arena.Volley.EachResultKeepsItsRow",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaVolleyOwnRowTest::RunTest(const FString& Parameters)
{
	namespace aui = ei::arena::ui;
	TSharedRef<SEIArenaVolley> Volley = SNew(SEIArenaVolley).Mode(nullptr);
	const FVector2D View(1920, 1080), First(192, 300), Second(768, 300);
	Volley->Present({FVector2D(960, 900)}, [First](FVector2D& Out) { Out = First; return true; }, 4, false, 1.f, View);
	Volley->Advance(.01f, View);
	if (!TestEqual(TEXT("the first result's bolt is in flight"), Volley->Flights(), 1)) return false;
	// The second board's loss, in the same tick, with no fighters of its own on screen.
	Volley->Present({}, [Second](FVector2D& Out) { Out = Second; return true; }, 3, false, 1.f, View);
	const aui::VolleyPoint A = aui::volleyMetres(First.X, First.Y), B = aui::volleyMetres(Second.X, Second.Y);
	FVector2D Last(0, 0);
	for (int32 Step = 0; Step < 400 && Volley->Flights() > 0; ++Step)
	{
		Volley->FlightAt(0, Last);
		Volley->Advance(1.f / 55.f, View);
	}
	TestEqual(TEXT("the bolt landed"), Volley->Flights(), 0);
	const double ToFirst = FVector2D::Distance(Last, FVector2D(A.x, A.y)), ToSecond = FVector2D::Distance(Last, FVector2D(B.x, B.y));
	TestTrue(FString::Printf(TEXT("it lands on its own row (%.2f m from it, %.2f m from the other; before: the other row)"), ToFirst, ToSecond),
		ToFirst < ToSecond && ToFirst < 1.0);
	TestEqual(TEXT("each loss shows its number"), Volley->Popups(), 2);

	// AUD-614cba0: a bolt whose row is gone goes out without a hit star (before: a star where it flew).
	bool bRow = true;
	const int32 Stars = Volley->StarsSpawned;
	Volley->Present({FVector2D(960, 900)}, [&bRow, First](FVector2D& Out) { Out = First; return bRow; }, 2, false, 1.f, View);
	Volley->Advance(.01f, View);
	TestEqual(TEXT("a third bolt in flight"), Volley->Flights(), 1);
	bRow = false;
	for (int32 Step = 0; Step < 40 && Volley->Flights() > 0; ++Step) Volley->Advance(1.f / 55.f, View);
	TestEqual(TEXT("the bolt went"), Volley->Flights(), 0);
	TestEqual(TEXT("no star without its row"), Volley->StarsSpawned, Stars);
	// Clear (the landing page, another run) takes the numbers and bolts.
	Volley->Present({FVector2D(960, 900)}, [First](FVector2D& Out) { Out = First; return true; }, 2, false, 1.f, View);
	Volley->Advance(.01f, View);
	Volley->Clear();
	TestTrue(TEXT("cleared: no bolt and no number"), Volley->Flights() == 0 && Volley->Popups() == 0);
	return !HasAnyErrors();
}
#endif
