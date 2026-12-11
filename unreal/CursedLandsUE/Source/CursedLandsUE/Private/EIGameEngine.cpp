#include "EIGameEngine.h"

#include "EIDlssFG.h"
#include "EIFormats.h"
#include "EIFormats_stepcost.h"
#include "EIHostilitySubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/App.h"

float UEIGameEngine::FrameSeconds = 0.0f;
ei::play::StepCostGuard UEIGameEngine::StepCost;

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
	const UEIHostilitySubsystem* Clock = UEIHostilitySubsystem::Get(&World);
	if (!Clock || !(Dilation > 0.0f) || !(DeltaSeconds > 0.0f)) return DeltaSeconds;
	const std::vector<float> Steps = ei::play::worldSteps(Clock->SimAccumNow(), DeltaSeconds * Dilation, Dilation);
	if (Steps.size() < 2) return DeltaSeconds;
	// CL-557: early steps that cost more real time than they play are held back (the frame plays the step completing
	// its next tick and drops the rest), so a reload hitch at 2x no longer leaves the frames growing to the cap.
	// CL-669: the frame's real time too, so a cost measured in a load's hitch is retried within a quarter second.
	const size_t Early = StepCost.allow(Steps.size() - 1, Dilation, ei::play::LogicTick, size_t(FMath::Max(0, MaxEarly)), DeltaSeconds);
	for (size_t I = 0; I < Early; ++I)
	{
		const float Step = Steps[I] / Dilation;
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
	FrameSeconds = DeltaSeconds;
	if (UWorld* World = SteppedWorld(GameInstance))
	{
		int32 Steps = 0;
		// CL-553: under DLSS frame generation no frame moves the frame counter past Streamline's view slack.
		DeltaSeconds = RunEarlySteps(*World, DeltaSeconds, Steps,
			EIDlssFG::Generating() ? int32(ei::play::FrameGenerationEarlySteps) : MAX_int32);
		if (Steps)
		{
			++FramesSplit;
			StepsRun += Steps;
		}
	}
	Super::Tick(DeltaSeconds, bIdleMode);
}
