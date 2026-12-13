#include "EIGameEngine.h"

#include "EIDlssFG.h"
#include "EIFormats.h"
#include "EIFormats_stepcost.h"
#include "EIHostilitySubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "SceneView.h"
#include "SceneViewExtension.h"
#include "UnrealClient.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/App.h"
#include "HAL/IConsoleManager.h"

namespace
{
// The final world tick can be just a fraction of a rendered frame. Carry the whole
// real interval with this view family, including when the render thread trails the game.
FGameTime PresentationTime(const FGameTime& T, float Seconds)
{
    return FGameTime::CreateDilated(T.GetRealTimeSeconds(), Seconds, T.GetWorldTimeSeconds(), T.GetDeltaWorldTimeSeconds());
}

class FEIViewClock final : public FSceneViewExtensionBase
{
public:
    explicit FEIViewClock(const FAutoRegister& R) : FSceneViewExtensionBase(R) {}
    void BeginRenderViewFamily(FSceneViewFamily& Family) override
    {
        if (Family.bIsMainViewFamily && GEngine && GEngine->GameViewport &&
            Family.RenderTarget == GEngine->GameViewport->Viewport)
            Family.Time = PresentationTime(Family.Time, UEIGameEngine::ShownFrameSeconds());
    }
};

const UWorld* MotionWorld = nullptr;
double MotionRemaining = 0.0;

int32 EarlyStepLimit(bool Generating, bool RenderedViewAge)
{
    // Older Streamline builds age their views on simulation ticks. Keep their CL-553 guard.
    return Generating && !RenderedViewAge ? int32(ei::play::FrameGenerationEarlySteps) : MAX_int32;
}
}

float UEIGameEngine::FrameSeconds = 0.0f;
ei::play::StepCostGuard UEIGameEngine::StepCost;

double UEIGameEngine::MotionTime(const UWorld* World)
{
	return FApp::GetCurrentTime() - (World == MotionWorld ? MotionRemaining : 0.0);
}

float UEIGameEngine::ShownFrameSeconds()
{
	return Cast<UEIGameEngine>(GEngine) && FrameSeconds > 0.0f ? FrameSeconds : float(FApp::GetDeltaTime());
}

UWorld* UEIGameEngine::SteppedWorld(UGameInstance* Instance)
{
	UWorld* World = Instance ? Instance->GetWorld() : nullptr;
	if (!World || !World->IsGameWorld() || World->IsPaused() || World->GetNetMode() == NM_Client || World->bIsTearingDown)
		return nullptr;
	return UEIHostilitySubsystem::Get(World) ? World : nullptr;
}

float UEIGameEngine::RunEarlySteps(UWorld& World, float DeltaSeconds, int32& OutSteps, int32 MaxEarly)
{
	OutSteps = 0;
	const AWorldSettings* Settings = World.GetWorldSettings();
	const float Dilation = Settings ? Settings->GetEffectiveTimeDilation() : 1.0f;
	UEIHostilitySubsystem* Clock = UEIHostilitySubsystem::Get(&World);
	if (!Clock || !(Dilation > 0.0f) || !(DeltaSeconds > 0.0f)) return DeltaSeconds;
	const float WallSeconds = DeltaSeconds;
	DeltaSeconds = Clock->FieldFrameSeconds(WallSeconds, Dilation);
	const std::vector<float> Steps = ei::play::worldSteps(Clock->SimAccumNow(), DeltaSeconds * Dilation, Dilation);
	if (Steps.size() < 2) return DeltaSeconds;
	// CL-557: early steps that cost more real time than they play are held back (the frame plays the step completing
	// its next tick and drops the rest), so a reload hitch at 2x no longer leaves the frames growing to the cap.
	// CL-669: the frame's real time too, so a cost measured in a load's hitch is retried within a quarter second.
	const size_t Early = StepCost.allow(Steps.size() - 1, Dilation, ei::play::LogicTick, size_t(FMath::Max(0, MaxEarly)), WallSeconds);
	// CL-705: FApp advances once per render. Stamp each earlier pose at its own
	// real-time endpoint. The final pose keeps the full frame time even after dropped steps.
	double Remaining = WallSeconds;
	for (size_t I = 0; I < Early; ++I)
	{
		const float Step = Steps[I] / Dilation;
		Remaining = FMath::Max(0.0, Remaining - Step * WallSeconds / DeltaSeconds);
		TGuardValue<const UWorld*> ScopeWorld(MotionWorld, &World);
		TGuardValue<double> ScopeTime(MotionRemaining, Remaining);
		FApp::SetDeltaTime(Step);  // what the presentation reads as this step's frame
		++GFrameCounter;  // each tick function runs once per frame counter, as EIAbsence's catch-up
		const double Start = FPlatformTime::Seconds();
		World.Tick(LEVELTICK_All, Step);
		StepCost.measured(float(FPlatformTime::Seconds() - Start));
		++OutSteps;
	}
	// The frame's own world tick next: a counter of its own, or every tick function (the units, the modes) would
	// skip it as already run this frame and lose the frame's last step.
	++GFrameCounter;
	const float Last = (Early + 1 < Steps.size() ? Steps[Early] : Steps.back()) / Dilation;
	FApp::SetDeltaTime(Last);
	return Last;
}

void UEIGameEngine::Tick(float DeltaSeconds, bool bIdleMode)
{
	static const auto ViewClock = FSceneViewExtensions::NewExtension<FEIViewClock>();
	FrameSeconds = DeltaSeconds;
	if (UWorld* World = SteppedWorld(GameInstance))
	{
		int32 Steps = 0;
		const bool Generating = EIDlssFG::Generating();
		static IConsoleVariable* Age = nullptr;
		if (Generating && !Age) Age = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Streamline.RenderedViewAge"));
		DeltaSeconds = RunEarlySteps(*World, DeltaSeconds, Steps, EarlyStepLimit(Generating, Age && Age->TestFlags(ECVF_ReadOnly) && Age->GetInt() == 1));
		if (Steps)
		{
			++FramesSplit;
			StepsRun += Steps;
		}
	}
	Super::Tick(DeltaSeconds, bIdleMode);
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRenderedViewBudget, "CursedLands.Campaign.Combat.RenderedViewBudget",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIRenderedViewBudget::RunTest(const FString& Parameters)
{
    for (float Last : {0.f, .0167f, .0334f, .0649f})
    {
        const auto T = PresentationTime(FGameTime::CreateDilated(14., .032f, 20., Last), .120f);
        TestEqual(TEXT("vendors see full interval even when paused or split"), T.GetDeltaRealTimeSeconds(), .120f);
        TestEqual(TEXT("simulation time unchanged"), T.GetDeltaWorldTimeSeconds(), Last);
        TestEqual(TEXT("world clock unchanged"), T.GetWorldTimeSeconds(), 20.);
        TestEqual(TEXT("real clock unchanged"), T.GetRealTimeSeconds(), 14.);
    }
    TestEqual(TEXT("legacy DLSS-G protects its view"), EarlyStepLimit(true, false), 3);
    TestEqual(TEXT("no DLSS-G uses the normal budget"), EarlyStepLimit(false, false), MAX_int32);
    for (float Rate : {1.f, 55.f / 27.f})
    {
        for (float Seconds : {0.09f, 0.108f, 0.12f, 0.15f, 0.20f})
        {
            ei::play::StepCostGuard Guard;
            Guard.measured(0.003f);
            const auto Steps = ei::play::worldSteps(0.f, Seconds * Rate, Rate);
            const size_t Early = Guard.allow(Steps.size() - 1, Rate, ei::play::LogicTick, EarlyStepLimit(true, true), Seconds);
            float Played = 0.f;
            for (size_t I = 0; I <= Early; ++I) Played += Steps[I];
            TestTrue(TEXT("render-based view lifetime preserves cheap world steps"),
                Guard.droppedTicks == 0 && FMath::IsNearlyEqual(Played, Seconds * Rate, 0.0001f));
        }
    }
    return !HasAnyErrors();
}
#endif
