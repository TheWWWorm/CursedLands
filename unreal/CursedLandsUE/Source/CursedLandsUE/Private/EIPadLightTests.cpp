#if WITH_DEV_AUTOMATION_TESTS
// AUD-58c68a1: the light bar is written only when the colour changes, so a pad connected while the leader's health
// stayed the same (a second pad, the owner's pad plugged in again) kept its own light until the health changed.
// pad_input.gd light() keys "already sent" on the device too; a device connection now sends the colour again.
#include "EIPadLight.h"
#include "Async/TaskGraphInterfaces.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPadLightConnectionTest, "CursedLands.Gamepad.LightResentOnConnection",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPadLightConnectionTest::RunTest(const FString& Parameters)
{
	// The write runs on a worker and reports back on the game thread: wait for the count to settle.
	const auto Settle = []
	{
		int32 Last = EIPadLight::Writes();
		double Quiet = FPlatformTime::Seconds();
		const double Until = FPlatformTime::Seconds() + 10.0;
		while (FPlatformTime::Seconds() < Until && FPlatformTime::Seconds() - Quiet < 0.5)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FPlatformProcess::Sleep(0.01f);
			if (EIPadLight::Writes() != Last)
			{
				Last = EIPadLight::Writes();
				Quiet = FPlatformTime::Seconds();
			}
		}
		return Last;
	};
	const ei::padlight::Rgb Restore = EIPadLight::Last();
	const ei::padlight::Rgb Colour{0.25f, 0.5f, 0.125f};  // a colour no health share gives
	const int32 Before = Settle();
	EIPadLight::Set(Colour);
	const int32 Sent = Settle();
	if (!TestEqual(TEXT("a new colour is written once"), Sent, Before + 1)) return false;
	EIPadLight::Set(Colour);
	TestEqual(TEXT("the same colour again is not"), Settle(), Sent);
	// A pad connects at the same colour. Before: no write until the colour changed.
	IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().Broadcast(EInputDeviceConnectionState::Connected,
		FPlatformUserId::CreateFromInternalId(0), FInputDeviceId::CreateFromInternalId(77));
	TestEqual(TEXT("a connected pad gets the colour"), Settle(), Sent + 1);
	// A disconnection writes nothing.
	IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().Broadcast(EInputDeviceConnectionState::Disconnected,
		FPlatformUserId::CreateFromInternalId(0), FInputDeviceId::CreateFromInternalId(77));
	TestEqual(TEXT("a disconnection does not"), Settle(), Sent + 1);
	if (Restore.r >= 0.0f) EIPadLight::Set(Restore);
	Settle();
	return !HasAnyErrors();
}
#endif
