#include "EIGameEngine.h"

#include "EIFormats.h"
#include "EIHostilitySubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/App.h"

UWorld* UEIGameEngine::SteppedWorld(UGameInstance* Instance)
{
	UWorld* World = Instance ? Instance->GetWorld() : nullptr;
	if (!World || !World->IsGameWorld() || World->IsPaused() || World->GetNetMode() == NM_Client || World->bIsTearingDown)
		return nullptr;
	return UEIHostilitySubsystem::Get(World) ? World : nullptr;
}

float UEIGameEngine::RunEarlySteps(UWorld& World, float DeltaSeconds, int32& OutSteps)
{
	OutSteps = 0;
	const AWorldSettings* Settings = World.GetWorldSettings();
	const float Dilation = Settings ? Settings->GetEffectiveTimeDilation() : 1.0f;
	const UEIHostilitySubsystem* Clock = UEIHostilitySubsystem::Get(&World);
	if (!Clock || !(Dilation > 0.0f) || !(DeltaSeconds > 0.0f)) return DeltaSeconds;
	const std::vector<float> Steps = ei::play::worldSteps(Clock->SimAccumNow(), DeltaSeconds * Dilation, Dilation);
	if (Steps.size() < 2) return DeltaSeconds;
	for (size_t I = 0; I + 1 < Steps.size(); ++I)
	{
		const float Step = Steps[I] / Dilation;
		FApp::SetDeltaTime(Step);  // what the presentation reads as this step's frame
		++GFrameCounter;  // each tick function runs once per frame counter, as EIAbsence's catch-up
		World.Tick(LEVELTICK_All, Step);
		++OutSteps;
	}
	// The frame's own world tick next: a counter of its own, or every tick function (the units, the modes) would
	// skip it as already run this frame and lose the frame's last step.
	++GFrameCounter;
	const float Last = Steps.back() / Dilation;
	FApp::SetDeltaTime(Last);
	return Last;
}

void UEIGameEngine::Tick(float DeltaSeconds, bool bIdleMode)
{
	if (UWorld* World = SteppedWorld(GameInstance))
	{
		int32 Steps = 0;
		DeltaSeconds = RunEarlySteps(*World, DeltaSeconds, Steps);
		if (Steps)
		{
			++FramesSplit;
			StepsRun += Steps;
		}
	}
	Super::Tick(DeltaSeconds, bIdleMode);
}
