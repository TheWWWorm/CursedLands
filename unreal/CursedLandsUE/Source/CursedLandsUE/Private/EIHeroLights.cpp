#include "EIHeroLights.h"
#include "EILightRadius.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "GameFramework/PlayerController.h"

#include "EIGameMode.h"
#include "EIGraphicsSettings.h"
#include "Components/PointLightComponent.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_gfx.h"
#include "EIFormats_lights.h"
#include "EIRenderLighting.h"
#include "EIUnitView.h"
#include "EICoopSessionPlayerController.h"
#include "EngineUtils.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"

namespace
{
// Must agree with the generated figure material's collection.
const FName ClassicPositionNames[] = {
	TEXT("HeroPosition0"), TEXT("HeroPosition1"), TEXT("HeroPosition2"), TEXT("HeroPosition3"),
	TEXT("HeroPosition4"), TEXT("HeroPosition5"), TEXT("HeroPosition6"), TEXT("HeroPosition7"),
};
const FName ClassicHeroColour(TEXT("HeroColour"));
}

AEIHeroLights::AEIHeroLights()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	bOff = FParse::Param(FCommandLine::Get(), TEXT("EINoHeroLight"));
	HeroR = ei::gfx::HeroLightR;
	HeroG = ei::gfx::HeroLightG;
	HeroB = ei::gfx::HeroLightB;
	HeroRadius = ei::gfx::HeroLightRadius;
	FString Override;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIHeroLight="), Override, false))
	{
		TArray<FString> Parts;
		Override.ParseIntoArray(Parts, TEXT(","));
		if (Parts.Num() == 4)
		{
			HeroR = FMath::Clamp(FCString::Atof(*Parts[0]) / 255.0f, 0.0f, 1.0f);
			HeroG = FMath::Clamp(FCString::Atof(*Parts[1]) / 255.0f, 0.0f, 1.0f);
			HeroB = FMath::Clamp(FCString::Atof(*Parts[2]) / 255.0f, 0.0f, 1.0f);
			HeroRadius = FMath::Max(FCString::Atof(*Parts[3]), 0.1f);
		}
	}
}

float AEIHeroLights::FirstReach() const
{
	for (const auto& Entry : Lights)
		if (const UPointLightComponent* L = Entry.Value.Get()) return L->AttenuationRadius / 100.0f;
	return -1.0f;
}

void AEIHeroLights::BeginPlay()
{
	Super::BeginPlay();
	if (GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5 && !bOff)
	{
		UMaterialParameterCollection* Collection = LoadObject<UMaterialParameterCollection>(nullptr,
			TEXT("/Game/EI/MPC_EIArena.MPC_EIArena"), nullptr, LOAD_NoWarn);
		if (Collection && Collection->GetParameterId(ClassicHeroColour).IsValid())
		{
			ClassicLightCollection = Collection;
		}
	}
}

AEIHeroLights* AEIHeroLights::Find(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (World)
	{
		for (TActorIterator<AEIHeroLights> It(World); It; ++It)
		{
			return *It;
		}
	}
	return nullptr;
}

void AEIHeroLights::Positions(TArray<FVector>& Out, TArray<uint32>* Keys) const
{
	for (const auto& Entry : Lights)
	{
		if (Entry.Value)
		{
			Out.Add(Entry.Value->GetComponentLocation());
			if (Keys)
			{
				Keys->Add(Entry.Value->GetUniqueID());
			}
		}
	}
}

void AEIHeroLights::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const UEIDaylightSubsystem* Daylight = UEIDaylightSubsystem::Get(this);
	const int32 LightingMode = EIRenderLighting::EffectiveMode();
	Share = 1.0f;
	float Reach = HeroRadius;
	FLinearColor Colour(ei::lights::srgbToLinear(HeroR), ei::lights::srgbToLinear(HeroG), ei::lights::srgbToLinear(HeroB));
	if (Daylight && Daylight->IsRunning())
	{
		const ei::daylight::Rgb& S = Daylight->SunColor;
		const ei::daylight::Rgb& A = Daylight->AmbientColor;
		// In sampled modes, explicitly enabled character lights add to the sun.
		const float Up = FMath::Max(0.0f, -ei::daylight::sunDirection(Daylight->ShownHour, Daylight->bCave).z);
		if (LightingMode == 0)
		{
			// The light keeps a byte colour: the brightest channel goes to the share.
			const std::array<float, 3> Over = ei::gfx::mapLightOver({HeroR, HeroG, HeroB}, {S.r, S.g, S.b}, {A.r, A.g, A.b}, Up);
			Share = FMath::Max3(Over[0], Over[1], Over[2]);
			Reach = FMath::Max(ei::gfx::mapLightReach({HeroR, HeroG, HeroB}, {S.r, S.g, S.b}, {A.r, A.g, A.b}, Up, HeroRadius, Daylight->bRasterLit ? ei::gfx::HeroLightHeight : 0.0f), 0.01f);
			if (Share > 0.0f)
			{
				Colour = FLinearColor(Over[0] / Share, Over[1] / Share, Over[2] / Share);
			}
		}
	}
	Intensity = Share * ei::gfx::FlatLightGain * (Daylight && Daylight->SunIntensity > 0.0f ? Daylight->SunIntensity : EIFullLight());
	const bool bVisible = Share > 0.0f;
	// The living, shown units of the player (the remake removes a light on death), each with its light's point.
	TMap<AActor*, FVector> Want;
	// Auto follows the camera and the active renderer.
	// The seat's direct view, one rule on every seat (FieldDirectView: direct_control.gd active(), CL-463).
	const AEICampaignViewController* Seat = Cast<AEICampaignViewController>(GetWorld()->GetFirstPlayerController());
	const bool bDirect = Seat && Seat->FieldDirectView();
	const bool bPathTracing = LightingMode >= 2 || EIGraphicsSettings::ProgressivePathTracingActive(GetWorld());
	if (!bOff && ei::camera::characterLight(EIOptions::Get("character_light"), bDirect, bPathTracing))
	{
		EIUnitView::ForEachPresentation(*GetWorld(), [&](const EIUnitView::Presentation& Unit)
		{
			if (Unit.PlayerUnit && Unit.Alive && Unit.Visible)
				Want.Add(Unit.Actor, Unit.Feet + FVector(0.0, 0.0, ei::gfx::HeroLightHeight * 100.0));
		});
	}
	// Classic figures interpolate the original per-vertex diffuse contribution.
	// The engine point remains available for water, and still lights all surfaces
	// with sampled lighting, on mobile, or if the generated materials predate this pass.
	UMaterialParameterCollectionInstance* ClassicLight = ClassicLightCollection
		? GetWorld()->GetParameterCollectionInstance(ClassicLightCollection) : nullptr;
	const bool bVertexLight = ClassicLight && LightingMode == 0 && !bPathTracing
		&& Daylight && Daylight->bRasterLit && !Daylight->HasSceneOverride()
		&& Want.Num() <= UE_ARRAY_COUNT(ClassicPositionNames);
	const int32 Positions = bVertexLight ? Want.Num() : 0;
	if (ClassicLight && (Positions > 0 || ClassicPositionCount > 0))
	{
		if (Positions > 0)
		{
			int32 Index = 0;
			for (const auto& Entry : Want)
			{
				const FVector& At = Entry.Value;
				ClassicLight->SetVectorParameterValue(ClassicPositionNames[Index++],
					FLinearColor(At.X, At.Y, At.Z, HeroRadius * 100.0f));
			}
		}
		for (int32 Index = Positions; Index < ClassicPositionCount; ++Index)
		{
			ClassicLight->SetVectorParameterValue(ClassicPositionNames[Index], FLinearColor::Transparent);
		}
		const float Full = Daylight && Daylight->SunIntensity > 0.0f ? Daylight->SunIntensity : EIFullLight();
		ClassicLight->SetVectorParameterValue(ClassicHeroColour,
			FLinearColor(HeroR, HeroG, HeroB, Positions > 0 ? Full / UE_PI : 0.0f));
		ClassicPositionCount = Positions;
	}
	for (auto It = Lights.CreateIterator(); It; ++It)
	{
		AActor* U = It.Key().Get();
		if (!U || !Want.Contains(U))
		{
			Owned.Remove(It.Value());
			It.Value()->DestroyComponent();
			It.RemoveCurrent();
			++Removed;
		}
	}
	for (const TPair<AActor*, FVector>& Entry : Want)
	{
		AActor* U = Entry.Key;
		TObjectPtr<UPointLightComponent>* Found = Lights.Find(U);
		UPointLightComponent* L = Found ? Found->Get() : nullptr;
		if (!L)
		{
			L = NewObject<UPointLightComponent>(this);
			L->SetMobility(EComponentMobility::Movable);
			L->SetupAttachment(RootComponent);
			L->bUseInverseSquaredFalloff = false;
			L->SetLightFalloffExponent(1.0f);
			L->SetIntensityUnits(ELightUnits::Unitless);
			L->SetAttenuationRadius(HeroRadius * 100.0f);
			L->SetCastShadows(false);
			L->SetSpecularScale(0.0f);  // light_specular 0
			L->RegisterComponent();
			Owned.Add(L);
			Lights.Add(U, L);
			++Made;
		}
		L->SetLightColor(Colour);
		EISetLightRadius(*L, Reach * 100.0f);
		L->SetIntensity(Intensity);
		// gfx.gd: lin(display colour x falloff) under raster; the tracer's is linear.
		L->SetLightFalloffExponent(LightingMode == 0 ? 2.2f : 1.0f);
		if (bool(L->LightingChannels.bChannel2) != bVertexLight)
		{
			L->SetLightingChannels(!bVertexLight, false, bVertexLight);
			L->SetIndirectLightingIntensity(bVertexLight ? 0.0f : 1.0f);
		}
		L->SetVisibility(bVisible);
		L->SetWorldLocation(Entry.Value);
	}
}
