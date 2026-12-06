#if WITH_DEV_AUTOMATION_TESTS
// AUD-35f8f9f: a long frame owes the music several 55 ms world ticks, and each one computed the combat flag again,
// two passes over every AI controller, though the units had not moved between them. game_sound.gd samples combat on
// the first tick of a frame only. A 0.5 s frame now runs nine ticks on one sample.
#include "EIGameData.h"
#include "EIMusicSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMusicCatchUpSampleTest, "CursedLands.Campaign.Music.CatchUpSamplesCombatOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMusicCatchUpSampleTest::RunTest(const FString& Parameters)
{
	UEIMusicSubsystem* Music = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && UEIGameDataSubsystem::Get(W) && UEIGameDataSubsystem::Get(W)->IsOpen())
				if ((Music = W->GetSubsystem<UEIMusicSubsystem>()) != nullptr) break;
	if (!TestNotNull(TEXT("the open game's music"), Music)) return false;
	if (!TestTrue(TEXT("its deck opens"), Music->EnsureOpen())) return false;
	Music->TickAcc = 0.0;
	const int32 Ticks = Music->WorldTicks, Samples = Music->CombatSamples;
	Music->WorldTicksFor(0.5f);
	TestEqual(TEXT("a 0.5 s frame owes nine world ticks"), Music->WorldTicks - Ticks, 9);
	TestEqual(TEXT("and samples combat once (before: nine times)"), Music->CombatSamples - Samples, 1);
	// A short frame owes no tick and samples nothing; the next one that completes a tick samples.
	Music->TickAcc = 0.0;
	const int32 Samples2 = Music->CombatSamples;
	Music->WorldTicksFor(0.03f);
	TestEqual(TEXT("no tick, no sample"), Music->CombatSamples, Samples2);
	Music->WorldTicksFor(0.03f);
	TestEqual(TEXT("the frame completing a tick samples"), Music->CombatSamples, Samples2 + 1);
	return !HasAnyErrors();
}
#endif
