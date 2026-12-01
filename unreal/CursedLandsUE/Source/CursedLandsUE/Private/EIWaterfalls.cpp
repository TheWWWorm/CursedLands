#include "EIWaterfalls.h"
#include "EIGraphicsSettings.h"

#include "Components/StaticMeshComponent.h"
#include "EIDaylightSubsystem.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIUnrealConvert.h"
#include "Engine/StaticMesh.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"

THIRD_PARTY_INCLUDES_START
#include "EIFormats_water.h"
#include "EIFormats_waterfall.h"
THIRD_PARTY_INCLUDES_END

#include <cmath>

namespace
{
const TCHAR* ShellPath = TEXT("/Game/EI/M_EIWaterfall.M_EIWaterfall");
const TCHAR* SprayPath = TEXT("/Game/EI/M_EIWaterSpray.M_EIWaterSpray");
// The water's wave clock and enable, copied to the shell each frame.
const TCHAR* WaveScalars[] = {TEXT("WavePhase"), TEXT("WaveTicks"), TEXT("WaveAmplitude"), TEXT("WaveForce"), TEXT("Waves")};
}  // namespace

AEIWaterfalls::AEIWaterfalls()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void AEIWaterfalls::Setup(AEIMapActor* InMap)
{
	Map = InMap;
	const ei::Terrain* Terrain = InMap ? InMap->TerrainData() : nullptr;
	UMaterialInterface* ShellBase = UEIGameDataSubsystem::LoadBase(ShellPath);
	UMaterialInterface* SprayBase = UEIGameDataSubsystem::LoadBase(SprayPath);
	if (!Terrain || Terrain->water.empty() || !ShellBase || !SprayBase)
	{
		SetActorTickEnabled(false);
		return;
	}
	const double Start = FPlatformTime::Seconds();
	const ei::Terrain& T = *Terrain;
	const std::array<bool, ei::water::Materials> Lava = ei::water::lavaMaterials(T);
	ei::falls::Field Field(T, Lava);
	// AUD-137e25d: waterfalls.gd _refresh (field.refresh(_terrain._level)): the levels the map's liquids stand at now,
	// not the authored ones, so a scripted rise moves the lip, the spray and the foam with the water.
	std::vector<float> Levels(ei::water::Materials, 0.0f);
	for (int32 Mat = 0; Mat < ei::water::Materials; ++Mat) Levels[size_t(Mat)] = InMap->WaterOffset(Mat);
	Field.refresh(Levels);
	Candidates = Field.candidates;
	Conflicts = Field.conflicts;
	if (!Field.falls.empty())
	{
		const ei::falls::Fall& F = Field.falls[0];
		FirstLip = FVector2D(F.lip.x, F.lip.y);
		FirstDirection = FVector2D(F.direction.x, F.direction.y);
		FirstDrop = F.top - F.bottom;
		FirstWidth = F.width;
	}
	// -EINoWaterfalls keeps the classification (smoke framing) but draws nothing.
	if (Field.falls.empty() || FParse::Param(FCommandLine::Get(), TEXT("EINoWaterfalls")) || !EIGraphicsSettings::On("gfx_waterfalls"))
	{
		BuildMs = (FPlatformTime::Seconds() - Start) * 1000.0;
		SetActorTickEnabled(false);
		return;
	}
	ShellMaterial = UMaterialInstanceDynamic::Create(ShellBase, this);
	SprayMaterial = UMaterialInstanceDynamic::Create(SprayBase, this);
	const ei::falls::Surface Surface(T, Lava, Field.levels);
	const std::vector<float> PhaseGrid = ei::waves::phaseGrid();
	for (const ei::falls::Fall& F : Field.falls)
	{
		const ei::falls::Shell S = ei::falls::shell(Field, T, Lava, F, ei::falls::MaxShellVertices - ShellVertices);
		if (S.positions.empty())
		{
			continue;
		}
		// UV1 as the water's (M_EIWater): the material's wave (type 4 stays
		// still) and the phase grid at its 1 m cell, + 48 on surf.
		std::vector<ei::Vec2> WaveUV(S.positions.size());
		std::vector<ei::Color> Colors(S.positions.size());
		for (size_t I = 0; I < S.positions.size(); ++I)
		{
			const int Mat = int(S.material[I]) % 64;
			const ei::TerrainMaterial* M = Mat < int(T.materials.size()) ? &T.materials[size_t(Mat)] : nullptr;
			const ei::Vec3& V = S.positions[I];
			const int CX = ((int(std::floor(V.x + 0.5f)) % 32) + 32) % 32;
			const int CY = ((int(std::floor(V.y + 0.5f)) % 32) + 32) % 32;
			const bool bSurf = ei::water::surfMaterial(T.prefix, Mat, false);
			WaveUV[I] = {M && M->type != 4 ? M->wave : 0.0f, PhaseGrid[size_t(CY * 33 + CX)] + (bSurf ? 48.0f : 0.0f)};
			Colors[I] = {1.0f, 1.0f, 1.0f, S.alpha[I]};
		}
		EIUnreal::FMeshInput In;
		In.Positions = &S.positions;
		In.Normals = &S.normals;
		In.UV = &S.uv;
		In.UV1 = &WaveUV;
		In.Colors = &Colors;
		In.Indices = &S.indices;
		UStaticMesh* ShellMesh = EIUnreal::BuildMesh(this, In, ShellMaterial, false);
		if (!ShellMesh)
		{
			continue;
		}
		AddMesh(ShellMesh);
		++Falls;
		ShellVertices += int32(S.positions.size());
		// The spray: six vertices at each anchor; the corner (UV0), seed and
		// role (UV1) and the downstream direction in Unreal axes (UV2) let
		// M_EIWaterSpray pose the billboard.
		const std::vector<ei::falls::Sprite> Sp = ei::falls::spray(Field, Surface, F, ei::falls::MaxSprites - Sprites);
		if (Sp.empty())
		{
			continue;
		}
		std::vector<ei::Vec3> P, N;
		std::vector<ei::Vec2> Corner, Seed, Dir;
		std::vector<uint32_t> Idx;
		static const ei::Vec2 Corners[6] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}};
		for (const ei::falls::Sprite& K : Sp)
		{
			for (const ei::Vec2& C : Corners)
			{
				Idx.push_back(uint32_t(P.size()));
				P.push_back(K.anchor);
				N.push_back({0.0f, 0.0f, 1.0f});
				Corner.push_back(C);
				Seed.push_back({K.seed, float(K.role)});
				Dir.push_back({F.direction.x, -F.direction.y});
			}
			++Roles[K.role];
		}
		EIUnreal::FMeshInput SprayIn;
		SprayIn.Positions = &P;
		SprayIn.Normals = &N;
		SprayIn.UV = &Corner;
		SprayIn.UV1 = &Seed;
		SprayIn.UV2 = &Dir;
		SprayIn.Indices = &Idx;
		if (UStaticMesh* SprayMesh = EIUnreal::BuildMesh(this, SprayIn, SprayMaterial, false))
		{
			AddMesh(SprayMesh);
			Sprites += int32(Sp.size());
		}
	}
	BuildMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	if (Falls == 0)
	{
		SetActorTickEnabled(false);
	}
}

void AEIWaterfalls::AddMesh(UStaticMesh* Mesh)
{
	// extra_cull_margin 4 m: the spray quads are posed in the vertex shader.
	Mesh->SetPositiveBoundsExtension(FVector(400.0));
	Mesh->SetNegativeBoundsExtension(FVector(400.0));
	Mesh->CalculateExtendedBounds();
	Meshes.Add(Mesh);
	UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
	C->SetStaticMesh(Mesh);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCastShadow(false);
	C->bReceivesDecals = false;
	C->SetCullDistance(ei::falls::VisibleRange * 100.0f);
	C->SetupAttachment(RootComponent);
	C->RegisterComponent();
	AddInstanceComponent(C);
	Parts.Add(C);
}

void AEIWaterfalls::Refresh()
{
	for (const TWeakObjectPtr<UStaticMeshComponent>& P : Parts)
	{
		if (UStaticMeshComponent* C = P.Get())
		{
			RemoveInstanceComponent(C);
			C->DestroyComponent();
		}
	}
	Parts.Reset();
	Meshes.Reset();
	Falls = Candidates = Conflicts = ShellVertices = Sprites = 0;
	Roles[0] = Roles[1] = Roles[2] = 0;
	SetActorTickEnabled(true);
	Setup(Map.Get());
	SetActorHiddenInGame(false);  // shown again at the final levels (AEIMapActor::SetWaterOffset hides it while they move)
	++Refreshes;
}

void AEIWaterfalls::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	AEIMapActor* M = Map.Get();
	if (!M || !ShellMaterial || !SprayMaterial)
	{
		return;
	}
	// The shell keeps the water's own displacement program and wave clock.
	if (UMaterialInstanceDynamic* Water = M->GetWaterMaterial())
	{
		for (const TCHAR* Name : WaveScalars)
		{
			ShellMaterial->SetScalarParameterValue(Name, Water->K2_GetScalarParameterValue(Name));
		}
		ShellMaterial->SetVectorParameterValue(TEXT("Gradient"), Water->K2_GetVectorParameterValue(TEXT("Gradient")));
	}
	// fall_clock: the water's wave seconds modulo 16 (held while paused).
	const float Clock = float(std::fmod(M->Waves.timeTicks() * double(ei::waves::Tick), double(ei::falls::ClockPeriod)));
	ShellMaterial->SetScalarParameterValue(TEXT("FallClock"), Clock);
	SprayMaterial->SetScalarParameterValue(TEXT("FallClock"), Clock);
	// The spray's light: clamp(ambient + sun x 0.6, 0, 1).
	FLinearColor Light(0.6f, 0.6f, 0.6f, 1.0f);
	if (const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this); D && D->IsRunning())
	{
		Light = FLinearColor(FMath::Clamp(D->AmbientColor.r + D->SunColor.r * 0.6f, 0.0f, 1.0f),
			FMath::Clamp(D->AmbientColor.g + D->SunColor.g * 0.6f, 0.0f, 1.0f),
			FMath::Clamp(D->AmbientColor.b + D->SunColor.b * 0.6f, 0.0f, 1.0f), 1.0f);
	}
	SprayMaterial->SetVectorParameterValue(TEXT("Light"), Light);
	++ClockUpdates;
}
