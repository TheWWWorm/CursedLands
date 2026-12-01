#include "EIWindSubsystem.h"

#include "EIParticles.h"
#include "EIRainSnow.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/CommandLine.h"

namespace
{
const TCHAR* CollectionPath = TEXT("/Game/EI/MPC_EIWind.MPC_EIWind");
}  // namespace

UEIWindSubsystem* UEIWindSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEIWindSubsystem>() : nullptr;
}

void UEIWindSubsystem::Start(const FString& MapName, bool bInSheltered)
{
	Seed = ei::wind::mapSeed(TCHAR_TO_UTF8(*MapName.ToLower()));
	bSheltered = bInSheltered;
	Force = ei::wind::DefaultForce;
	FParse::Value(FCommandLine::Get(), TEXT("EIWindForce="), Force);
	Force = FMath::Clamp(Force, 0.0f, 1.0f);
	Collection = LoadObject<UMaterialParameterCollection>(nullptr, CollectionPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	bCollectionFound = Collection != nullptr;
	bStarted = true;
	Tick(0.0f);
}

void UEIWindSubsystem::Tick(float DeltaTime)
{
	if (!bStarted)
	{
		return;
	}
	Seconds += DeltaTime;
	// The original has no wind gradient at zone start: the remake's default
	// direction (sample's fallback) wandering with the noise. Rain and snow
	// (terrain.gd wind_frame: WeatherWind.precipitation) raise the storm term:
	// stronger, gustier sway and a wider direction wander; caves ignore it.
	Rain = Snow = 0.0f;
	if (const AEIRainSnow* W = AEIRainSnow::Find(this))
	{
		Rain = W->Precipitation(1);
		Snow = W->Precipitation(2);
	}
	Frame = ei::wind::sample(Seconds, Seed, 0.0f, 0.0f, Force, Rain, Snow, bSheltered);
	++Updates;
	UWorld* World = GetWorld();
	if (Collection)
	{
		UKismetMaterialLibrary::SetVectorParameterValue(World, Collection, TEXT("WindState"), FLinearColor(Frame.dirX, Frame.dirY, Frame.amplitude, Frame.gust));
		UKismetMaterialLibrary::SetVectorParameterValue(World, Collection, TEXT("WindPhases"),
			FLinearColor(Frame.phases[0], Frame.phases[1], Frame.phases[2], Frame.phases[3]));
	}
	// The foliage wind stays out of the particles: the remake's emitters have no weather wind (particle_system.gd
	// wind = 0), so a campfire's smoke rises straight instead of leaning with the grass (CL-123).
}
