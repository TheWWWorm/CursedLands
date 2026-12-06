#include "EISkyDome.h"
#include "EIGraphicsSettings.h"
#include "EIFormats_gfx.h"

#include "Camera/PlayerCameraManager.h"
#include "EIGameData.h"
#include "EIGameMode.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace
{
// The 40 m figure, scaled so the whole map (512 m at most) stays inside it.
constexpr float DomeScale = 250.0f;
const TCHAR* SkyPath = TEXT("/Game/EI/M_EISky.M_EISky");

uint8 Byte(float V)
{
	return uint8(FMath::RoundToInt(FMath::Clamp(V, 0.0f, 1.0f) * 255.0f));
}
}  // namespace

AEISkyDome::AEISkyDome()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;  // after the camera moved
	Mesh = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Dome"));
	RootComponent = Mesh;
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCastShadow(false);
	Mesh->SetCanEverAffectNavigation(false);
	Mesh->bAffectDistanceFieldLighting = false;
	// The path tracer sees the dome as its visible and bounced sky (it casts
	// no shadow, so shadow rays pass); Lumen keeps its captured sky light.
	Mesh->SetVisibleInRayTracing(EIPathTracingRequested());
}

void AEISkyDome::Setup(UTexture2D* Texture, bool bCave, float Brightness)
{
	bCaveSky = bCave;
	Dome = ei::daylight::sky::dome(8);
	Positions.Reset();
	Normals.Reset();
	UV.Reset();
	for (const ei::daylight::sky::DomeVertex& V : Dome.vertices)
	{
		// EI metres -> centimetres, y mirrored (EIUnreal's convention).
		Positions.Add(FVector(V.pos.x, -V.pos.y, V.pos.z) * (100.0f * DomeScale));
		Normals.Add(FVector(V.normal.x, -V.normal.y, V.normal.z));
		UV.Add(FVector2D(V.uv.x, V.uv.y));
	}
	TArray<int32> Triangles;
	for (uint32_t I : Dome.indices)
	{
		Triangles.Add(int32(I));
	}
	TArray<FColor> Colours;
	Colours.Init(FColor(0, 0, 0, 0), Positions.Num());
	Mesh->CreateMeshSection(0, Positions, Triangles, Normals, UV, Colours, TArray<FProcMeshTangent>(), false);
	bColoured = false;  // a new section starts uncoloured
	// The camera is always inside: never cull it by its (huge) bounds.
	Mesh->SetBoundsScale(1.0f);
	if (UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(SkyPath))
	{
		Material = UMaterialInstanceDynamic::Create(Base, this);
		if (Texture)
		{
			Material->SetTextureParameterValue(TEXT("Tex"), Texture);
		}
		Material->SetScalarParameterValue(TEXT("Brightness"), Brightness);
		Mesh->SetMaterial(0, Material);
	}
}

void AEISkyDome::SetColours(const ei::daylight::Rgb& Sky, const ei::daylight::Rgb& Ambient, const ei::daylight::Rgb& Sun, const ei::Vec3& LightTravel)
{
	if (Material)
	{
		Material->SetVectorParameterValue(TEXT("SkyCol"), FLinearColor(Sky.r, Sky.g, Sky.b));
		Material->SetVectorParameterValue(TEXT("Ambient"), FLinearColor(Ambient.r, Ambient.g, Ambient.b));
		// gfx_sky: the sun disc, or the stars and the moon at the light by night.
		Material->SetVectorParameterValue(TEXT("SunCol"), FLinearColor(Sun.r, Sun.g, Sun.b));
		Material->SetVectorParameterValue(TEXT("ToSun"), FLinearColor(-LightTravel.x, LightTravel.y, -LightTravel.z));
		Material->SetScalarParameterValue(TEXT("Night"), ei::gfx::sunDay(Sun.r, Sun.g, Sun.b) < 0.25f ? 1.0f : 0.0f);
		ShownFancy = bCaveSky || !EIGraphicsSettings::On("gfx_sky") ? 0.0f : 1.0f;
		Material->SetScalarParameterValue(TEXT("Fancy"), ShownFancy);
	}
	// The vertex colours depend only on the sun and the light's travel (the dome is built once).
	if (bColoured && ColouredSun.r == Sun.r && ColouredSun.g == Sun.g && ColouredSun.b == Sun.b
		&& ColouredTravel.x == LightTravel.x && ColouredTravel.y == LightTravel.y && ColouredTravel.z == LightTravel.z)
	{
		++ColourSkips;
		return;
	}
	bColoured = true;
	ColouredSun = Sun;
	ColouredTravel = LightTravel;
	TArray<FColor> Colours;
	Colours.Reserve(Positions.Num());
	for (const ei::daylight::sky::DomeVertex& V : Dome.vertices)
	{
		const float K = ei::daylight::sky::specular(V.normal, LightTravel);
		Colours.Add(FColor(Byte(Sun.r * K), Byte(Sun.g * K), Byte(Sun.b * K), Byte(V.fog)));
	}
	Mesh->UpdateMeshSection(0, Positions, Normals, UV, Colours, TArray<FProcMeshTangent>());
	++ColourUpdates;
}

void AEISkyDome::SetCaptureColour(const FLinearColor& Radiance)
{
	if (Material)
	{
		Material->SetVectorParameterValue(TEXT("CaptureCol"), Radiance);
	}
}

void AEISkyDome::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bCaveSky && !bFlatBackground)
	{
		Spin = FMath::Fmod(Spin + DeltaSeconds * ei::daylight::sky::SpinPerSecond, UE_TWO_PI);
	}
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const FVector Eye = PC && PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraLocation() : FVector::ZeroVector;
	// EI turns counter-clockwise about z; the mirrored y makes that a negative yaw.
	SetActorLocationAndRotation(Eye, FRotator(0.0f, -FMath::RadiansToDegrees(Spin), 0.0f));
}

void AEISkyDome::SetFlash(float Flash)
{
	if (Material)
	{
		Material->SetScalarParameterValue(TEXT("Flash"), Flash);
	}
}

void AEISkyDome::SetFlatBackground(bool Flat)
{
    bFlatBackground=Flat;if(Flat)Spin=0;
    if(Material)Material->SetScalarParameterValue(TEXT("FlatBackground"),Flat?1.f:0.f);
}
bool AEISkyDome::HasFlatBackground()const
{
    float Value=0;return bFlatBackground&&Material&&Material->GetScalarParameterValue(FMaterialParameterInfo(TEXT("FlatBackground")),Value)&&Value>.5f;
}

void AEISkyDome::SetCloudSheet(UTexture2D* Noise, const FVector4f& State, const FVector4f& Phases)
{
	if (!Material)
	{
		return;
	}
	if (Noise)
	{
		Material->SetTextureParameterValue(TEXT("SheetNoise"), Noise);
	}
	ShownSheet = State.W;
	Material->SetScalarParameterValue(TEXT("SheetOn"), State.W);
	Material->SetScalarParameterValue(TEXT("SheetThreshold"), State.X);
	Material->SetScalarParameterValue(TEXT("PhaseX"), Phases.X);
	Material->SetScalarParameterValue(TEXT("PhaseZ"), Phases.Y);
	Material->SetScalarParameterValue(TEXT("DetailX"), Phases.Z);
	Material->SetScalarParameterValue(TEXT("DetailZ"), Phases.W);
}
