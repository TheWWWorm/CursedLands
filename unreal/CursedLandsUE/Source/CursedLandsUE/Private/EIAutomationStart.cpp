// CL-543 (hosted board): -EIRunTests=<A+B+...> starts "Automation RunTests" once the game is ready for them: a world
// has begun play and the shader warmup (EIShaderWarmup) has stayed over for QuietTicks ticks. Before, the harness
// passed -ExecCmds="Automation RunTests ...", which the automation controller starts a fixed few seconds after launch.
// On a slow package start the first world's warmup was still up then, and every test that opens the Esc menu
// (FieldOpenEscMenu waits for the warmup) or counts drawn frames (EIGfxDetect) failed in that launch only
// (pkg-20261207g/i/j: OneEscMenu, OneOptionsOpen, GfxDetect.ResultPendingUntilDrawn; -EIWarmupHold=20 repeats it).
#include "CoreMinimal.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Containers/Ticker.h"
#include "EIShaderWarmup.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"
#include "RHIGlobals.h"

namespace
{
constexpr int32 QuietTicks = 30;
constexpr double LongestWaitSeconds = 180.0;  // a warmup that never ends still runs the tests (and shows why)

const FDelayedAutoRegisterHelper RunTestsWhenReady(EDelayedRegisterRunPhase::EndOfEngineInit, []
{
	FString Tests;
	if (IsRunningCommandlet() || !FParse::Value(FCommandLine::Get(), TEXT("EIRunTests="), Tests, false) || Tests.IsEmpty()) return;
	const double Started = FPlatformTime::Seconds();
	FTSTicker::GetCoreTicker().AddTicker(TEXT("EIRunTests"), 0.0f, [Tests, Started, Quiet = 0](float) mutable
	{
		if (!GEngine) return true;
		const UGameViewportClient* Viewport = GEngine->GameViewport;
		const UWorld* World = Viewport ? Viewport->GetWorld() : nullptr;
		const bool bWarm = EIShaderWarmup::Active();
		Quiet = World && World->HasBegunPlay() && !bWarm ? Quiet + 1 : 0;
		const double Waited = FPlatformTime::Seconds() - Started;
		if (Quiet < QuietTicks && Waited < LongestWaitSeconds) return true;
		UE_LOG(LogTemp, Display, TEXT("EIRunTests: starting after %.1f s (warmup %s)"), Waited, bWarm ? TEXT("still up") : TEXT("over"));
		// CL-867: DestroyWorld unroots isolated test worlds, but their renderer scenes
		// keep reserved GPU address space until FinishDestroy. Request a full collection
		// at the next safe engine tick, leaving half of UE's 256 GiB warning budget free.
		auto& Framework = FAutomationTestFramework::Get();
		const FDelegateHandle Cleanup = Framework.OnTestEndEvent.AddLambda([](FAutomationTestBase*)
		{
			const int64 Reserved = FPlatformAtomics::AtomicRead(&GRHIGlobals.ReservedResources.VirtualSize);
			if (GEngine && Reserved >= (128LL << 30))
			{
				UE_LOG(LogTemp, Display, TEXT("EIRunTests: collecting finished worlds at %lld GiB reserved"), Reserved >> 30);
				GEngine->ForceGarbageCollection(true);
			}
		});
		Framework.OnAfterAllTestsEvent.AddLambda([Cleanup]
		{
			FAutomationTestFramework::Get().OnTestEndEvent.Remove(Cleanup);
		});
		GEngine->Exec(nullptr, *(TEXT("Automation RunTests ") + Tests));
		return false;
	});
});
}
#endif
