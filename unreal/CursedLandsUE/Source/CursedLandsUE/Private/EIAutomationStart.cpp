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
#include "Misc/CommandLine.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/Parse.h"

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
		GEngine->Exec(nullptr, *(TEXT("Automation RunTests ") + Tests));
		return false;
	});
});
}
#endif
