#if WITH_DEV_AUTOMATION_TESTS
// AUD-f89ab3a: a slow frame is played as whole 55 ms world steps (UEIGameEngine, ei::play::worldSteps), so every
// tick function (the units, the modes) runs once per logic tick, the simulation clock with it. The frame's own world
// tick after the early steps needs a frame counter of its own: on the first try every tick function skipped it as
// already run, the units lost the frame's last step and fights at 9 fps ran 2-3 times slower than at 60.
#include "EIFormats.h"
#include "EIFormats_coop_timeline.h"
#include "EIFormats_stepcost.h"
#include "EIDiagnostics.h"
#include "EIGameEngine.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/PlatformProcess.h"
#include "EIHostilitySubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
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
	TFunction<void()> Capture;
	int32 Runs = 0;
	float Cost = 0.0f;  // real seconds each run takes: a world whose steps are really that dear
	virtual void ExecuteTick(float, ELevelTick, ENamedThreads::Type, const FGraphEventRef&) override
	{
		++Runs;
		if (Capture) Capture();
		if (Cost > 0.0f) FPlatformProcess::Sleep(Cost);
	}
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
	// A fresh step cost (CL-557): the running game's measured cost would hold these frames' steps back.
	const ei::play::StepCostGuard OldGuard = UEIGameEngine::StepCost;
	UEIGameEngine::StepCost = ei::play::StepCostGuard();
	ON_SCOPE_EXIT { UEIGameEngine::StepCost = OldGuard; };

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
	// CL-705: per-step serials, one fixed app time. Drain the real guest timeline.
	for (const float Rate : {1.f, 55.f/27.f})
	{
		World->GetWorldSettings()->SetTimeDilation(Rate);
		UEIGameEngine::StepCost = {};
		ei::coop::PoseTimeline Line;
		ei::coop::TimedPose Pose;
		Count.Capture = [&] {
			Pose.host = UEIGameEngine::MotionTime(World);
			Pose.x += 10;
			++Pose.id;
			TestTrue(TEXT("every split pose accepted"), Line.push(FApp::GetCurrentTime(), Pose));
		};
		TestTrue(TEXT("slow frame splits"), Frame(Rate == 1.f ? .110f : .108f) > 0);
		Count.Capture = nullptr;
		TestEqual(TEXT("final pose at frame end"), Pose.host, FApp::GetCurrentTime());
		TestFalse(TEXT("duplicate still rejected"), Line.push(FApp::GetCurrentTime(), Pose));
		TestEqual(TEXT("settles on the last position"), Line.sample(FApp::GetCurrentTime()+1.).x, Pose.x);
	}
	return !HasAnyErrors();
}

// CL-557: in a split frame the engine leaves FApp::GetDeltaTime at the last step's slice, and the FPS overlay and the
// 30 s pace line read it, so they under-reported exactly the slow frames the pace line was added to catch (a 111 ms
// frame at 2x read as about 24 ms). They now read the whole frame (UEIGameEngine::FrameSeconds).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWorldStepsFrameTimeTest, "CursedLands.Campaign.Combat.SplitFramesReportTheirWholeTime",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIWorldStepsFrameTimeTest::RunTest(const FString& Parameters)
{
	if (!Cast<UEIGameEngine>(GEngine))
	{
		AddWarning(TEXT("not the game's engine (an editor run): the frame time is the application's"));
		return true;
	}
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	const double OldDelta = FApp::GetDeltaTime();
	const float OldFrame = UEIGameEngine::FrameSeconds;
	ON_SCOPE_EXIT
	{
		FApp::SetDeltaTime(OldDelta);
		UEIGameEngine::FrameSeconds = OldFrame;
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	if (AWorldSettings* Settings = World->GetWorldSettings()) Settings->TimeDilation = 55.0f / 27.0f;  // the 2x speed
	const ei::play::StepCostGuard OldGuard = UEIGameEngine::StepCost;
	UEIGameEngine::StepCost = ei::play::StepCostGuard();
	ON_SCOPE_EXIT { UEIGameEngine::StepCost = OldGuard; };
	UEIDiagnostics* Diag = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UGameInstance* GI = Context.World() ? Context.World()->GetGameInstance() : nullptr) { Diag = GI->GetSubsystem<UEIDiagnostics>(); break; }
	if (!TestNotNull(TEXT("the game's diagnostics"), Diag)) return false;
	// A fresh window, so this frame's time is its maximum and no pace line resets it in between.
	Diag->MaxMs = 0.0;
	Diag->WindowStart = FPlatformTime::Seconds();
	// One 9 fps frame as UEIGameEngine::Tick plays it: the whole frame noted, then the early steps.
	const float Seconds = 1.0f / 9.0f;
	UEIGameEngine::FrameSeconds = Seconds;
	++GFrameCounter;
	int32 Steps = 0;
	const float Last = UEIGameEngine::RunEarlySteps(*World, Seconds, Steps);
	World->Tick(LEVELTICK_All, Last);
	if (!TestTrue(FString::Printf(TEXT("the 2x frame is split (%d early steps)"), Steps), Steps >= 2)) return false;
	TestTrue(TEXT("the application's delta is a step's slice"), FApp::GetDeltaTime() < Seconds * 0.5);
	TestEqual(TEXT("the shown frame time is the whole frame (before: the slice)"), UEIGameEngine::ShownFrameSeconds(), Seconds, 1e-5f);
	Diag->Tick(float(FApp::GetDeltaTime()));
	TestEqual(TEXT("the pace line counts the whole frame"), Diag->MaxMs, double(Seconds) * 1000.0, 0.01);
	return !HasAnyErrors();
}

// CL-557 (owner, Q-109: after a reload with 2x on, 30 -> 11 fps until 2x was switched off and on): every early world
// step is a whole world tick; when one costs more real time than the 27 ms it plays at 2x, each split frame makes the
// next longer and the frames grow to the cap. Such steps are now held back (ei::play::StepCostGuard): the frame plays
// the step that completes its next tick, drops the rest, and the game slows instead.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWorldStepsCostTest, "CursedLands.Campaign.Combat.DearWorldStepsAreHeldBack",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIWorldStepsCostTest::RunTest(const FString& Parameters)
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
	const ei::play::StepCostGuard OldGuard = UEIGameEngine::StepCost;
	ON_SCOPE_EXIT
	{
		UEIGameEngine::StepCost = OldGuard;
		Count.UnRegisterTickFunction();
		FApp::SetDeltaTime(OldDelta);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const UEIHostilitySubsystem* Clock = UEIHostilitySubsystem::Get(World);
	if (!TestNotNull(TEXT("the simulation clock"), Clock)) return false;
	const float Rate = 55.0f / 27.0f;
	if (AWorldSettings* Settings = World->GetWorldSettings()) Settings->TimeDilation = Rate;  // the 2x speed
	const auto Frame = [&](float Seconds)
	{
		++GFrameCounter;
		int32 Steps = 0;
		const float Last = UEIGameEngine::RunEarlySteps(*World, Seconds, Steps);
		World->Tick(LEVELTICK_All, Last);
		return Steps;
	};
	// Cheap steps (this empty world): a 9 fps frame at 2x is split into its whole ticks, as before.
	UEIGameEngine::StepCost = ei::play::StepCostGuard();
	TestTrue(TEXT("cheap steps: the frame is split"), Frame(1.0f / 9.0f) >= 2);
	TestFalse(TEXT("cheap steps are not held"), UEIGameEngine::StepCost.holding);
	// A world whose steps cost 40 ms (more than the 27 ms a tick takes at 2x): the next slow frames play no early
	// step, one world tick each (the step completing the next tick), and the game slows instead of the frames growing.
	// Every RetrySeconds of held time (CL-669) one early step is played to measure again; the steps really cost 40 ms
	// here, so the hold returns: at 9 fps the third, sixth and ninth frames measure, the other seven play no early step.
	UEIGameEngine::StepCost = ei::play::StepCostGuard();
	UEIGameEngine::StepCost.cost = 0.040f;
	Count.Cost = 0.040f;
	const int32 RunsBefore = Count.Runs;
	const double Start = Clock->SimTimeNow();
	int32 Early = 0;
	for (int32 I = 0; I < 10; ++I) Early += Frame(1.0f / 9.0f);
	Count.Cost = 0.0f;
	TestEqual(TEXT("dear steps: one measuring step a quarter second in ten 9 fps frames (before: 2-3 a frame)"), Early, 3);
	TestEqual(TEXT("one world tick a frame, and the measuring steps"), Count.Runs - RunsBefore, 10 + Early);
	const double Ticks = (Clock->SimTimeNow() - Start) / 0.055;
	TestTrue(FString::Printf(TEXT("a logic tick a frame (%.2f ticks in 10 frames; unheld: about %.0f)"), Ticks, 10.0 / 9.0 * Rate / 0.055),
		FMath::Abs(Ticks - (10.0 + Early)) <= 1.01);
	TestTrue(TEXT("held and counted"), UEIGameEngine::StepCost.holding && UEIGameEngine::StepCost.heldFrames == 10 - Early
		&& UEIGameEngine::StepCost.droppedTicks >= 10);
	// A measuring step in the now cheap world is cheap, so the split returns.
	for (int32 I = 0; I < ei::play::StepCostGuard::RetryFrames; ++I) Frame(1.0f / 9.0f);
	TestFalse(TEXT("a cheap measured step lifts the hold"), UEIGameEngine::StepCost.holding);
	TestTrue(TEXT("the split returns"), Frame(1.0f / 9.0f) >= 2);
	return !HasAnyErrors();
}

// CL-601: the simulation clock behind the AI's waits (AEIUnitAI::SimNow), Autochess's logic ticks and the frame
// splitter's tick phase counts the world's seconds. UWorld::Tick broadcasts the tick start before it applies the time
// dilation, so at 2x it ran at real time, half the world's pace.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISimClockSpeedTest, "CursedLands.Campaign.Combat.SimClockRunsAtGameSpeed",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEISimClockSpeedTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	UEIHostilitySubsystem* Clock = UEIHostilitySubsystem::Get(World);
	AWorldSettings* Settings = World->GetWorldSettings();
	if (!TestNotNull(TEXT("the simulation clock"), Clock) || !TestNotNull(TEXT("world settings"), Settings)) return false;
	const auto Run = [&](float Dilation)
	{
		Settings->TimeDilation = Dilation;
		const double Start = Clock->SimTimeNow(), WorldStart = World->GetTimeSeconds();
		for (int32 I = 0; I < 60; ++I)
		{
			++GFrameCounter;
			World->Tick(LEVELTICK_All, 1.0f / 60.0f);
		}
		return TPair<double, double>(Clock->SimTimeNow() - Start, World->GetTimeSeconds() - WorldStart);
	};
	const TPair<double, double> Normal = Run(1.0f);
	TestTrue(FString::Printf(TEXT("normal speed: a second of real time is a second of clock (%.3f)"), Normal.Key), FMath::Abs(Normal.Key - 1.0) <= 0.056);
	const TPair<double, double> Fast = Run(55.0f / 27.0f);
	TestTrue(FString::Printf(TEXT("2x: the clock keeps the world's %.3f s (%.3f; before: about 1)"), Fast.Value, Fast.Key),
		Fast.Value > 1.9 && FMath::Abs(Fast.Key - Fast.Value) <= 0.056);
	const double SavedDelta = FApp::GetDeltaTime();
	const auto SavedCost = UEIGameEngine::StepCost;
	ON_SCOPE_EXIT { FApp::SetDeltaTime(SavedDelta); UEIGameEngine::StepCost = SavedCost; };
	UEIGameEngine::StepCost = {};
	auto Frame = [&](int32 Speed, float Ms)
	{
		UEIHostilitySubsystem::SetFieldSpeed(World, Speed);
		++GFrameCounter;
		int32 Early = 0;
		const float Last = UEIGameEngine::RunEarlySteps(*World, Ms * .001f, Early);
		World->Tick(LEVELTICK_All, Last);
		return FMath::RoundToInt32(Clock->SimTimeNow() / .055);
	};
	Clock->RestartSimClock();
	Frame(0,39);
	TestEqual(TEXT("39 + 15 real ms at the new 27 ms period"), Frame(1,15), 2);
	Clock->RestartSimClock();
	Frame(1,20);
	TestEqual(TEXT("20 + 20 real ms is short at 55 ms"), Frame(0,20), 0);
	TestEqual(TEXT("remaining credit is paid on the next frame"), Frame(0,15), 1);
	Clock->RestartSimClock();
	Frame(0,54);
	TestEqual(TEXT("the old partial phase can fund two whole ticks"), Frame(1,1), 2);
	Clock->RestartSimClock();
	Frame(1,24);
	Frame(0,2);
	TestEqual(TEXT("toggle with outstanding credit"), Frame(1,1), 1);

	return !HasAnyErrors();
}
// CL-553: Streamline frees a view's DLSS-G once the engine's frame counter has passed the frame that last set its
// constants by more than 5; an early world step advances that counter, and a 400 ms frame at 2x held 6 of them, so
// after a hitch every frame freed and rebuilt frame generation (30 -> 10 fps at 2x). While it runs, a frame plays at
// most ei::play::FrameGenerationEarlySteps early steps and moves the counter by 5 at most.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWorldStepsFrameGenerationTest, "CursedLands.Campaign.Combat.FrameGenerationKeepsTheFrameCounterSlack",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIWorldStepsFrameGenerationTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL());
	World->BeginPlay();
	const double OldDelta = FApp::GetDeltaTime();
	ON_SCOPE_EXIT
	{
		FApp::SetDeltaTime(OldDelta);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	if (AWorldSettings* Settings = World->GetWorldSettings()) Settings->TimeDilation = 55.0f / 27.0f;  // the 2x speed
	const ei::play::StepCostGuard OldGuard = UEIGameEngine::StepCost;
	ON_SCOPE_EXIT { UEIGameEngine::StepCost = OldGuard; };
	// One 400 ms frame (a reload's rebuild) as the engine plays it: its loop's counter, the early steps, its own tick.
	const auto Advance = [&](int32 MaxEarly, int32& Steps)
	{
		UEIGameEngine::StepCost = ei::play::StepCostGuard();
		const uint64 Before = GFrameCounter;
		++GFrameCounter;
		const float Last = UEIGameEngine::RunEarlySteps(*World, 0.4f, Steps, MaxEarly);
		World->Tick(LEVELTICK_All, Last);
		return GFrameCounter - Before;
	};
	int32 Free = 0, Capped = 0;
	const uint64 Unlimited = Advance(MAX_int32, Free);
	TestTrue(FString::Printf(TEXT("without frame generation the frame keeps worldSteps' budget (%d early steps, counter +%llu)"), Free, Unlimited),
		Free >= 4 && Unlimited > 5);
	const uint64 Kept = Advance(int32(ei::play::FrameGenerationEarlySteps), Capped);
	TestEqual(TEXT("with frame generation: three early steps"), Capped, int32(ei::play::FrameGenerationEarlySteps));
	TestTrue(FString::Printf(TEXT("with frame generation the counter moves by 5 at most (+%llu; Streamline frees a view past 5)"), Kept), Kept <= 5);
	return !HasAnyErrors();
}

#endif
