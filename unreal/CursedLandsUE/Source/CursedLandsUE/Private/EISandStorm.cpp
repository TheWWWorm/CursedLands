#include "EISandStorm.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "EIDaylightSubsystem.h"
#include "EIGameData.h"
#include "EIGameMode.h"
#include "EIGraphicsSettings.h"
#include "EIMapActor.h"
#include "EIUnrealConvert.h"
#include "EIWindSubsystem.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
const TCHAR* SandStreaksPath = TEXT("/Game/EI/M_EISandStreaks.M_EISandStreaks");
// The streak field round the point the camera looks at on the ground: 60 m square, up to 12 m above the ground.
constexpr float HalfBoxCm = 3000.0f, BoxHeightCm = 1200.0f;
// The sand's drift: about 9 m/s along the world wind, faster with its force.
constexpr float DriftCm = 900.0f, DriftForceCm = 500.0f;
// Each streak's opacity at full strength.
constexpr float StreakOpacity = 0.45f;

// One grid for every zone (rooted, as the rain's): MaxStreaks quads, UV0 the streak's x / y seed, UV1 its corner
// (along 0 / 1, across 0 / 1), UV2 its height seed and rank (a streak shows while its rank is under the strength).
UStaticMesh* SharedStreaks(UMaterialInterface* Material)
{
	static TWeakObjectPtr<UStaticMesh> Shared;
	if (Shared.IsValid()) return Shared.Get();
	FRandomStream Rand(547);
	std::vector<ei::Vec3> Positions, Normals;
	std::vector<ei::Vec2> UV, UV1, UV2;
	std::vector<uint32_t> Indices;
	const int32 N = ei::weather::sand::MaxStreaks;
	for (int32 I = 0; I < N; ++I)
	{
		const float Sx = Rand.FRand(), Sy = Rand.FRand(), Sz = Rand.FRand();
		const float Rank = (float(I) + 0.5f) / float(N);
		const uint32_t Base = uint32_t(Positions.size());
		for (int32 K = 0; K < 4; ++K)
		{
			const float Along = (K == 1 || K == 2) ? 1.0f : 0.0f, Across = K >= 2 ? 1.0f : 0.0f;
			// The positions only give the grid its bounds (EI metres round the component); the material places it.
			Positions.push_back({(Sx - 0.5f) * 2.0f * HalfBoxCm / 100.0f, (Sy - 0.5f) * 2.0f * HalfBoxCm / 100.0f, Sz * BoxHeightCm / 100.0f});
			Normals.push_back({0.0f, 0.0f, 1.0f});
			UV.push_back({Sx, Sy});
			UV1.push_back({Along, Across});
			UV2.push_back({Sz, Rank});
		}
		for (const uint32_t K : {0u, 1u, 2u, 0u, 2u, 3u}) Indices.push_back(Base + K);
	}
	EIUnreal::FMeshInput In;
	In.Positions = &Positions;
	In.Normals = &Normals;
	In.UV = &UV;
	In.UV1 = &UV1;
	In.UV2 = &UV2;
	In.Indices = &Indices;
	In.bPrecise = true;
	UStaticMesh* Mesh = EIUnreal::BuildMesh(GetTransientPackage(), In, Material);
	if (Mesh)
	{
		Mesh->AddToRoot();
		Shared = Mesh;
	}
	return Mesh;
}
}  // namespace

AEISandStorm::AEISandStorm()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;  // after the camera has moved
	PrimaryActorTick.bTickEvenWhenPaused = true;    // the streaks follow a paused camera, as the rain's drops
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

AEISandStorm* AEISandStorm::Find(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (World)
		for (TActorIterator<AEISandStorm> It(World); It; ++It) return *It;
	return nullptr;
}

void AEISandStorm::Setup(bool bInDesert, bool bInAuthority)
{
	bDesert = bInDesert;
	bAuthority = bInAuthority;
	int32 Forced = -1;
	if (bAuthority && bDesert && FParse::Value(FCommandLine::Get(), TEXT("EISandStorm="), Forced)) Force(Forced != 0 ? 1 : 0);
	Build();
}

void AEISandStorm::Force(int32 InState)
{
	bHeld = true;
	ShowStorm(InState, 0.0f);
	View.shown = InState;  // at once
}

void AEISandStorm::ShowStorm(int32 InState, float FadeTicks)
{
	// A guest is shown the host's state as it stands; each change once.
	if (InState == Host.state) return;
	++Changes;
	Host.state = InState;
	ChangeFade = FadeTicks;
	ei::weather::onEvent(View, InState, FadeTicks, float(Ticks) + Accumulator / TickSeconds);
}

void AEISandStorm::Build()
{
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(SandStreaksPath);
	if (!Base) return;
	Material = UMaterialInstanceDynamic::Create(Base, this);
	Grid = NewObject<UStaticMeshComponent>(this);
	Grid->SetMobility(EComponentMobility::Movable);
	Grid->SetStaticMesh(SharedStreaks(Base));
	Grid->SetMaterial(0, Material);
	Grid->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Grid->SetCastShadow(false);
	Grid->bReceivesDecals = false;
	Grid->SetBoundsScale(1.5f);  // the streaks reach a little past the box as they drift and stretch
	Grid->TranslucencySortPriority = 90;  // over the particles, under the rain
	Grid->SetupAttachment(RootComponent);
	Grid->RegisterComponent();
	Grid->SetVisibility(false);
}

void AEISandStorm::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!GetWorld()->IsPaused())
	{
		Accumulator += DeltaSeconds;
		int32 N = 0;
		while (Accumulator >= TickSeconds && N < ei::play::CatchUpTicks)
		{
			Accumulator -= TickSeconds;
			++N;
			++Ticks;
			// The authority's chance; a guest's state arrives through ShowStorm.
			if (!bAuthority || bHeld) continue;
			ei::weather::sand::Host Next = Host;
			const ei::weather::sand::Step Step = ei::weather::sand::hostTick(Next, Ticks, bDesert, [] { return FMath::Rand32(); });
			if (Step.changed) ShowStorm(Next.state, Step.fade);
		}
		if (Accumulator >= TickSeconds) Accumulator = FMath::Fmod(Accumulator, TickSeconds);
	}
	Draw();
}

void AEISandStorm::Draw()
{
	const float Now = float(Ticks) + Accumulator / TickSeconds;
	ei::weather::tick(View, Now);
	LastStrength = ei::weather::sand::strength(View, Now);
	LastShown = EIGraphicsSettings::On("gfx_weather_sand") ? LastStrength : 0.0f;
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager.Get() : nullptr;
	StreaksDrawn = ei::weather::sand::streaks(LastShown);
	if (!Grid || !Material || !Cam || StreaksDrawn == 0)
	{
		if (Grid && Grid->IsVisible()) Grid->SetVisibility(false);
		if (!Grid || !Material || !Cam) StreaksDrawn = 0;
		return;
	}
	// The field's centre: where the camera's view meets the ground (at most 80 m ahead), so the storm blows round
	// what the player looks at, not round the high camera.
	const FVector Eye = Cam->GetCameraLocation();
	const FVector Forward = Cam->GetCameraRotation().Vector();
	const AEIMapActor* Map = nullptr;
	for (TActorIterator<AEIMapActor> It(GetWorld()); It; ++It)
	{
		Map = *It;
		break;
	}
	auto Ground = [Map](const FVector& At) { return Map ? double(Map->HeightAtEI(float(At.X / 100.0), float(-At.Y / 100.0))) * 100.0 : 0.0; };
	double Reach = 3000.0;
	const double Below = Eye.Z - Ground(Eye);
	if (Forward.Z < -0.05) Reach = FMath::Clamp(Below / -Forward.Z, 0.0, 8000.0);
	FVector Centre = Eye + Forward * Reach;
	Centre.Z = Ground(Centre);
	Grid->SetWorldLocation(Centre);
	FVector2D Dir(1.0, 0.0);
	float Force = 0.5f;
	if (const UEIWindSubsystem* W = UEIWindSubsystem::Get(this); W && W->IsRunning())
	{
		const FVector2D D(W->Frame.dirX, -W->Frame.dirY);
		if (!D.IsNearlyZero()) Dir = D.GetSafeNormal();
		Force = FMath::Clamp(W->Frame.amplitude, 0.0f, 1.0f);
	}
	// The streaks take the hour's light: the sand as the fog lights it (ei::weather::sand::litSand), displayed as is.
	std::array<float, 3> Fog = ei::weather::sand::Sand;
	if (const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this); Day && Day->IsRunning()) Fog = Day->FogColor;
	const std::array<float, 3> Lit = ei::weather::sand::litSand(Fog);
	const FLinearColor Tint = FLinearColor::FromSRGBColor(FLinearColor(Lit[0], Lit[1], Lit[2]).ToFColor(false)) * (EIFullLight() / UE_PI);
	Material->SetVectorParameterValue(TEXT("Centre"), FLinearColor(float(Centre.X), float(Centre.Y), float(Centre.Z), 0.0f));
	Material->SetVectorParameterValue(TEXT("Eye"), FLinearColor(float(Eye.X), float(Eye.Y), float(Eye.Z), 0.0f));
	Material->SetVectorParameterValue(TEXT("Wind"), FLinearColor(float(Dir.X), float(Dir.Y), DriftCm + DriftForceCm * Force, 0.0f));
	Material->SetVectorParameterValue(TEXT("Box"), FLinearColor(HalfBoxCm, HalfBoxCm, BoxHeightCm, 0.0f));
	Material->SetVectorParameterValue(TEXT("Tint"), Tint);
	// The clock in seconds, wrapped so the drift keeps its precision (the field wraps in the box anyway).
	Material->SetScalarParameterValue(TEXT("TNow"), FMath::Fmod(Now * TickSeconds, 4096.0f));
	Material->SetScalarParameterValue(TEXT("Strength"), LastShown);
	Material->SetScalarParameterValue(TEXT("Opacity"), StreakOpacity * FMath::Sqrt(LastShown));
	if (!Grid->IsVisible()) Grid->SetVisibility(true);
}
