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
#endif
