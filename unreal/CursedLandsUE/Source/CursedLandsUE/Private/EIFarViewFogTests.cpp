#if WITH_DEV_AUTOMATION_TESTS
// AUD-78eb969: the Far view row reached the fog only when the hour was applied again, so under a fixed clock (or a
// paused one) switching it kept the old 100 m or 260 m end until the next hour; and caves never took it (Godot's
// gfx.gd fog_range stretches a cave's fog too, ei::gfx::fogRange's native case). The daylight's tick now applies a
// changed Far view at once. This switches the row in the running zone and ticks the daylight once, clock unchanged.
#include "EIDaylightSubsystem.h"
#include "EIFormats_gfx.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFarViewFogTest, "CursedLands.Rendering.Fog.FarViewAppliesAtOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFarViewFogTest::RunTest(const FString& Parameters)
{
	UEIDaylightSubsystem* Day = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->IsGameWorld())
				if (UEIDaylightSubsystem* D = W->GetSubsystem<UEIDaylightSubsystem>(); D && D->FogEndM > 0.0f) {Day = D; break;}
	if (!TestNotNull(TEXT("a zone's daylight (the play map)"), Day)) return false;
	const int32 Old = EIOptions::Get("gfx_far_view");
	ON_SCOPE_EXIT { EIOptions::Set("gfx_far_view", Old); Day->Tick(0.0f); };
	const int32 Applies = Day->Applies;
	EIOptions::Set("gfx_far_view", 0);
	Day->Tick(0.0f);
	TestEqual(TEXT("Far view off: the original's far plane"), Day->FogEndM, ei::gfx::FarClip);
	EIOptions::Set("gfx_far_view", 1);
	Day->Tick(0.0f);
	// Before: the end stayed at 100 m until the clock applied a new hour.
	TestEqual(TEXT("Far view on, the same hour: 260 m at once"), Day->FogEndM, ei::gfx::FarView);
	TestTrue(TEXT("applied by the row, not the clock"), Day->Applies > Applies);
	const int32 Steady = Day->Applies;
	Day->Tick(0.0f);
	TestEqual(TEXT("an unchanged row applies nothing more"), Day->Applies, Steady);
	return !HasAnyErrors();
}
#endif
