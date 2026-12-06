#if WITH_DEV_AUTOMATION_TESTS
// AUD-de2ec40: Android maps ACTION_CANCEL and ACTION_UP to one touch end, and the viewport's release clicked a short
// touch the system had taken (a notification shade, a system gesture), which could issue a field order or a pending
// targeted action. The input callback now notes the cancel per finger and the viewport's step releases that finger as
// cancelled; focus loss cancels the gesture (Godot's TouchInput canceled bit and cancel_gesture). This drives the
// viewport's own step with the action codes the Android callback passes on.
#include "EIGameViewportClient.h"
#include "Misc/AutomationTest.h"
#include "Engine/Engine.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITouchCancelTest, "CursedLands.Input.Touch.SystemCancelIssuesNoClick",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEITouchCancelTest::RunTest(const FString& Parameters)
{
	using ei::touch::Kind;
	constexpr int32 Down = 0, Up = 1, Cancel = 3, PointerDown = 5;  // AMOTION_EVENT_ACTION_*
	const auto Clicks = [](const std::vector<ei::touch::Event>& Events)
	{
		int32 N = 0;
		for (const auto& E : Events) N += E.kind == Kind::Click;
		return N;
	};
	UEIGameViewportClient* Client = GEngine ? NewObject<UEIGameViewportClient>(GEngine) : nullptr;  // a viewport client lives within the engine
	if (!TestNotNull(TEXT("viewport client"), Client)) return false;

	// A short field touch released normally: one click (the control).
	UEIGameViewportClient::NoteSystemTouch(Down, {0});
	Client->TouchStep(0, ETouchType::Began, {400.f, 300.f}, false, 0);
	UEIGameViewportClient::NoteSystemTouch(Up, {0});
	TestEqual(TEXT("a released tap clicks"), Clicks(Client->TouchStep(0, ETouchType::Ended, {403.f, 300.f}, false, 100)), 1);

	// The same touch cancelled by the system. Before: the end clicked, and the field took an order.
	UEIGameViewportClient::NoteSystemTouch(Down, {0});
	Client->TouchStep(0, ETouchType::Began, {400.f, 300.f}, false, 1000);
	UEIGameViewportClient::NoteSystemTouch(Cancel, {0});
	TestEqual(TEXT("a cancelled tap does not click"), Clicks(Client->TouchStep(0, ETouchType::Ended, {403.f, 300.f}, false, 1100)), 0);
	TestFalse(TEXT("the cancel is used up"), UEIGameViewportClient::TakeCancelled(0));

	// A cancel the engine never delivered as an end is cleared by the finger's next touch-down.
	UEIGameViewportClient::NoteSystemTouch(Cancel, {1});
	UEIGameViewportClient::NoteSystemTouch(PointerDown, {1});
	TestFalse(TEXT("a new touch-down clears an unused cancel"), UEIGameViewportClient::TakeCancelled(1));

	// Focus lost mid-tap: the gesture ends unclicked and the later end finds nothing.
	UEIGameViewportClient::NoteSystemTouch(Down, {0});
	Client->TouchStep(0, ETouchType::Began, {400.f, 300.f}, false, 5000);
	Client->CancelGesture();
	TestEqual(TEXT("focus lost: no click"), Clicks(Client->TouchStep(0, ETouchType::Ended, {400.f, 300.f}, false, 5100)), 0);
	// The next tap clicks again.
	Client->TouchStep(0, ETouchType::Began, {200.f, 200.f}, false, 9000);
	TestEqual(TEXT("the next tap clicks"), Clicks(Client->TouchStep(0, ETouchType::Ended, {200.f, 200.f}, false, 9100)), 1);
	return !HasAnyErrors();
}

// AUD-79a70be: every first finger-down on the field made a new recognizer (for the screen's touch target), which
// dropped the last tap, so a double tap on Android was never seen. The touch-down now only sets the target.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITouchDoubleTapTest, "CursedLands.Input.Touch.DoubleTapKeptAcrossTouches",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEITouchDoubleTapTest::RunTest(const FString& Parameters)
{
	UEIGameViewportClient* Client = GEngine ? NewObject<UEIGameViewportClient>(GEngine) : nullptr;
	if (!TestNotNull(TEXT("viewport client"), Client)) return false;
	const auto Tap = [&](float X, int32 Ms)
	{
		// InputTouch's field touch-down: a 400 dpi screen, as the Retroid reports.
		Client->BeginWorldGesture(400);
		UEIGameViewportClient::NoteSystemTouch(0, {0});
		Client->TouchStep(0, ETouchType::Began, {X, 300.f}, false, Ms);
		UEIGameViewportClient::NoteSystemTouch(1, {0});
		const auto Events = Client->TouchStep(0, ETouchType::Ended, {X, 300.f}, false, Ms + 60);
		for (const auto& E : Events)
			if (E.kind == ei::touch::Kind::Click) return E.twice ? 2 : 1;
		return 0;
	};
	TestEqual(TEXT("the first tap clicks once"), Tap(400.f, 20000), 1);
	// 180 ms later and 24 px away (inside 0.4 of a 120 px target). Before: a plain click.
	TestEqual(TEXT("the second tap is a double tap"), Tap(424.f, 20180), 2);
	// A third tap long after is a single click again.
	TestEqual(TEXT("a later tap is single"), Tap(424.f, 22000), 1);
	return !HasAnyErrors();
}
#endif
