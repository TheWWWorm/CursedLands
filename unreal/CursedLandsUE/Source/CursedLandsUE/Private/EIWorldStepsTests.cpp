#if WITH_DEV_AUTOMATION_TESTS
// AUD-f89ab3a: a slow frame is played as whole 55 ms world steps (UEIGameEngine, ei::play::worldSteps), so every
// tick function (the units, the modes) runs once per logic tick, the simulation clock with it. The frame's own world
// tick after the early steps needs a frame counter of its own: on the first try every tick function skipped it as
// already run, the units lost the frame's last step and fights at 9 fps ran 2-3 times slower than at 60.
#include "EIFormats.h"
#include "EIGameEngine.h"
#include "EIHostilitySubsystem.h"
#include "Engine/Engine.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
struct FEICountTick : public FTickFunction
{
	int32 Runs = 0;
	virtual void ExecuteTick(float, ELevelTick, ENamedThreads::Type, const FGraphEventRef&) override { ++Runs; }
	virtual FString DiagnosticMessage() override { return TEXT("EIWorldStepsTest count"); }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWorldStepsTest, "CursedLands.Campaign.Combat.SlowFramesPlayWholeWorldSteps",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIWorldStepsTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	FEICountTick Count;
	Count.bCanEverTick = true;
	Count.TickGroup = TG_PrePhysics;
	Count.RegisterTickFunction(World->PersistentLevel);
	const double OldDelta = FApp::GetDeltaTime();
	ON_SCOPE_EXIT
	{
		Count.UnRegisterTickFunction();
		FApp::SetDeltaTime(OldDelta);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const UEIHostilitySubsystem* Clock = UEIHostilitySubsystem::Get(World);
	if (!TestNotNull(TEXT("the simulation clock"), Clock)) return false;

	// The engine's frame: the early steps, then the frame's own world tick (as UGameEngine::Tick does).
	const auto Frame = [&](float Seconds)
	{
		++GFrameCounter;
		int32 Steps = 0;
		const float Last = UEIGameEngine::RunEarlySteps(*World, Seconds, Steps);
		World->Tick(LEVELTICK_All, Last);
		return Steps;
	};
	// 60 fps: no split, one run a frame.
	const double Start = Clock->SimTimeNow();
	int32 Split = 0;
	for (int32 I = 0; I < 60; ++I) Split += Frame(1.0f / 60.0f);
	TestEqual(TEXT("60 fps: no frame split"), Split, 0);
	TestEqual(TEXT("60 fps: one run a frame"), Count.Runs, 60);
	// 9 fps for 2 s: two whole ticks a frame, each a world step of its own, every tick function in each (before the
	// counter fix: once a frame).
	const int32 Before = Count.Runs;
	const double Mid = Clock->SimTimeNow();
	for (int32 I = 0; I < 18; ++I) Split += Frame(1.0f / 9.0f);
	TestTrue(TEXT("9 fps: the frames are split"), Split >= 16);
	TestEqual(TEXT("9 fps: a run for each step"), Count.Runs - Before, 18 + Split);
	const double Ticks = (Clock->SimTimeNow() - Mid) / 0.055;
	TestTrue(FString::Printf(TEXT("9 fps: the clock keeps time (%.1f ticks in 2 s)"), Ticks), FMath::Abs(Ticks - 2.0 / 0.055) <= 1.01);
	TestTrue(TEXT("60 fps kept time too"), FMath::Abs((Mid - Start) - 1.0) <= 0.056);
	return !HasAnyErrors();
}
#endif
