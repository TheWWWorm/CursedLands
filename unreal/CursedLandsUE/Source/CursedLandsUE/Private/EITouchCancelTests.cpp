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
#endif
