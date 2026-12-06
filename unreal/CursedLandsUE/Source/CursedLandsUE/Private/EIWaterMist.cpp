#include "EIWaterMist.h"
#include "EIGraphicsSettings.h"

#include "Components/StaticMeshComponent.h"
#include "EIDaylightSubsystem.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIRainSnow.h"
#include "EIScriptSubsystem.h"
#include "EIWindSubsystem.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "TextureResource.h"

THIRD_PARTY_INCLUDES_START
#include "EIFormats_water.h"
THIRD_PARTY_INCLUDES_END

#include <algorithm>
#include <cmath>

AEIWaterMist::AEIWaterMist()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void AEIWaterMist::Setup(AEIMapActor* InMap, const FString& MapName)
{
	Map = InMap;
	const ei::Terrain* T = InMap ? InMap->TerrainData() : nullptr;
	const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this);
	Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIWaterMist.M_EIWaterMist"));
	Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	RegionName = D ? ei::mist::region(D->Zone.allod, TCHAR_TO_UTF8(*MapName), D->bCave) : std::string("unknown");
	Region = UTF8_TO_TCHAR(RegionName.c_str());
	if (!T || T->water.empty() || !Base || !Cube || !ei::mist::allowedRegion(RegionName) || FParse::Param(FCommandLine::Get(), TEXT("EINoWaterMist")) || !EIGraphicsSettings::On("gfx_weather_mist"))
	{
		SetActorTickEnabled(false);
		return;
	}
	Lava = ei::water::lavaMaterials(*T);
	Land = std::make_unique<ei::grass::Field>(*T);
	std::vector<float> Levels(64, 0.0f);
	for (int32 M = 0; M < 64; ++M)
	{
		Levels[size_t(M)] = InMap->WaterOffset(M);
	}
	Surface = std::make_unique<ei::falls::Surface>(*T, Lava, Levels);
}

void AEIWaterMist::Refresh()
{
	AEIMapActor* M = Map.Get();
	const ei::Terrain* T = M ? M->TerrainData() : nullptr;
	if (!T || !Surface)
	{
		return;  // no mist here
	}
	// The water mesh's surface at the new levels, the land's liquid heights
	// (the terrain's water cells, already moved), and every cell measured again.
	std::vector<float> Levels(64, 0.0f);
	for (int32 I = 0; I < 64; ++I)
	{
		Levels[size_t(I)] = M->WaterOffset(I);
	}
	Surface = std::make_unique<ei::falls::Surface>(*T, Lava, Levels);
	Land = std::make_unique<ei::grass::Field>(*T);
	Cache.clear();
	ClearVolumes();
	++Refreshes;
}

void AEIWaterMist::ClearVolumes()
{
	for (auto& [Key, V] : Live)
	{
		if (V.Component)
		{
			V.Component->DestroyComponent();
		}
	}
	Live.Reset();
	Masks.Reset();  // water/signature/time resets invalidate the paired GPU masks
}

void AEIWaterMist::Install(const FIntPoint& Key, const ei::mist::Mask& Mask)
{
	UTexture2D* Tex = nullptr;
	if (const auto* Found = Masks.Find(Key))
	{
		Tex = Found->Get();
	}
	if (!Tex)
	{
		Tex = UTexture2D::CreateTransient(ei::mist::Grid, ei::mist::Grid, PF_A32B32G32R32F);
		if (!Tex)
		{
			return;
		}
		Tex->SRGB = false;
		Tex->Filter = TF_Nearest;
		Tex->CompressionSettings = TC_HDR;
		FTexture2DMipMap& Mip = Tex->GetPlatformData()->Mips[0];
		FMemory::Memcpy(Mip.BulkData.Lock(LOCK_READ_WRITE), Mask.texels.data(), sizeof(float) * Mask.texels.size());
		Mip.BulkData.Unlock();
		Tex->UpdateResource();
		Masks.Add(Key, Tex);
	}
	UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base, this);
	M->SetTextureParameterValue(TEXT("SourceMask"), Tex);
	M->SetVectorParameterValue(TEXT("CellOrigin"), FLinearColor(float(Key.X) * ei::mist::Cell, float(Key.Y) * ei::mist::Cell, 0.0f, 0.0f));
	// -EIWaterMistScale=<k>: development only, thickens the cap to find the volumes.
	float Scale = 1.0f;
	FParse::Value(FCommandLine::Get(), TEXT("EIWaterMistScale="), Scale);
	M->SetScalarParameterValue(TEXT("DensityCap"), ei::mist::maxDensity() * Scale);
	M->SetScalarParameterValue(TEXT("Reveal"), 0.0f);
	// The box: the cell, from the lowest surface to the highest plus the layer.
	const float Height = Mask.high - Mask.low + ei::mist::LayerHeight;
	const float CX = (float(Key.X) + 0.5f) * ei::mist::Cell, CY = (float(Key.Y) + 0.5f) * ei::mist::Cell;
	UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
	C->SetStaticMesh(Cube);
	C->SetMaterial(0, M);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCastShadow(false);
	C->SetupAttachment(RootComponent);
	C->SetWorldLocationAndRotation(FVector(CX * 100.0, -CY * 100.0, (Mask.low + Height * 0.5f) * 100.0), FQuat::Identity);
	C->SetWorldScale3D(FVector(ei::mist::Cell, ei::mist::Cell, Height));  // the engine cube is 1 m
	C->RegisterComponent();
	AddInstanceComponent(C);
	Live.Add(Key, {C, M, Clock});
}

void AEIWaterMist::Admit(const ei::Vec2& Centre)
{
	const int OX = int(std::floor(Centre.x / ei::mist::Cell)), OY = int(std::floor(Centre.y / ei::mist::Cell));
	struct FCandidate
	{
		FIntPoint Key;
		float Distance;
	};
	TArray<FCandidate> Candidates;
	for (int Y = OY - 1; Y <= OY + 1; ++Y)
	{
		for (int X = OX - 1; X <= OX + 1; ++X)
		{
			const float DX = Centre.x - (float(X) + 0.5f) * ei::mist::Cell, DY = Centre.y - (float(Y) + 0.5f) * ei::mist::Cell;
			const float Distance = std::sqrt(DX * DX + DY * DY);
			if (Distance < ei::mist::Range)
			{
				Candidates.Add({FIntPoint(X, Y), Distance});
			}
		}
	}
	Candidates.StableSort([](const FCandidate& A, const FCandidate& B) { return A.Distance < B.Distance; });
	TArray<FIntPoint> Wanted;
	for (const FCandidate& K : Candidates)
	{
		const auto Found = Cache.find({K.Key.X, K.Key.Y});
		if (Found != Cache.end() && !Found->second.empty() && Wanted.Num() < ei::mist::MaxVolumes)
		{
			Wanted.Add(K.Key);
		}
	}
	TArray<FIntPoint> Gone;
	for (auto& [Key, V] : Live)
	{
		if (!Wanted.Contains(Key))
		{
			Gone.Add(Key);
		}
	}
	for (const FIntPoint& Key : Gone)
	{
		Live[Key].Component->DestroyComponent();
		Live.Remove(Key);
	}
	for (const FIntPoint& Key : Wanted)
	{
		if (!Live.Contains(Key))
		{
			Install(Key, Cache[{Key.X, Key.Y}]);
		}
	}
	// AUD-61f92cb: the masks know the floors over the water; when those change, the cells are measured again.
	if (const AEIMapActor* FloorMap = Map.Get(); FloorMap && FloorMap->AuthoredFloorRevision() != CacheFloorRevision)
	{
		CacheFloorRevision = FloorMap->AuthoredFloorRevision();
		Cache.clear();
	}
	// One new cell a frame (the remake builds one incrementally within 2 ms).
	for (const FCandidate& K : Candidates)
	{
		if (Cache.count({K.Key.X, K.Key.Y}))
		{
			continue;
		}
		const double Start = FPlatformTime::Seconds();
		const ei::mist::LiquidAt Liquid = [this](ei::Vec2 P)
		{
			ei::mist::Liquid L;
			const ei::falls::SurfaceHit Hit = Surface->sample(P);
			const ei::Terrain& T = Land->terrain();
			const int W = T.sectorsX * 32, H = T.sectorsY * 32;
			if (!Hit.valid || P.x < 0.0f || P.y < 0.0f || P.x >= float(W) || P.y >= float(H))
			{
				return L;
			}
			const size_t At = size_t(int(P.y)) * size_t(W) + size_t(int(P.x));
			const ei::TerrainMaterial* M = Hit.material < int(T.materials.size()) ? &T.materials[size_t(Hit.material)] : nullptr;
			L.valid = true;
			L.height = Hit.height;
			L.type = Hit.lava || (M && M->selfIllum > 0.0f) ? ei::mist::LavaGround : At < T.liquidGround.size() ? int(T.liquidGround[At]) : 255;
			return L;
		};
		const ei::mist::GroundAt Ground = [this](ei::Vec2 P)
		{
			const ei::grass::Surface S = Land->sample(P.x, P.y);
			return S.valid ? S.height : INFINITY;
		};
		// weather_mist_sources.gd: a bridge deck or floor over the water covers it (the highest authored floor).
		const ei::mist::FloorAt Floor = [Owner = Map](ei::Vec2 P)
		{
			const AEIMapActor* M = Owner.Get();
			return M ? M->StandableHeightAtEI(P.x, P.y) : -INFINITY;
		};
		const ei::mist::Mask M = ei::mist::cellMask(RegionName, Liquid, Ground, K.Key.X, K.Key.Y, Floor);
		Cache[{K.Key.X, K.Key.Y}] = M;
		++CellsBuilt;
		SourceCells += M.empty() ? 0 : 1;
		if (!M.empty() && FirstSource.X < 0.0)
		{
			FirstSource = FVector2D((K.Key.X + 0.5) * ei::mist::Cell, (K.Key.Y + 0.5) * ei::mist::Cell);
		}
		SourceTexels += M.count;
		BuildMs += (FPlatformTime::Seconds() - Start) * 1000.0;
		break;
	}
	while (Cache.size() > size_t(ei::mist::CacheCells))
	{
		auto Farthest = Cache.begin();
		float Far = -1.0f;
		for (auto It = Cache.begin(); It != Cache.end(); ++It)
		{
			const float DX = Centre.x - (float(It->first.first) + 0.5f) * ei::mist::Cell, DY = Centre.y - (float(It->first.second) + 0.5f) * ei::mist::Cell;
			if (DX * DX + DY * DY > Far && !Live.Contains(FIntPoint(It->first.first, It->first.second)))
			{
				Far = DX * DX + DY * DY;
				Farthest = It;
			}
		}
		if (Far < 0.0f)
		{
			break;
		}
		Masks.Remove(FIntPoint(Farthest->first.first, Farthest->first.second));
		Cache.erase(Farthest);
	}
}

void AEIWaterMist::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	AEIMapActor* M = Map.Get();
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	// A co-op guest views through its camera pawn without possessing it.
	const AActor* Rig = PC ? (PC->GetPawn() ? static_cast<const AActor*>(PC->GetPawn()) : PC->GetViewTarget()) : nullptr;
	if (!M || !Rig || !Surface)
	{
		return;
	}
	// The wave clock (holds while paused) and the game hours.
	const double Seconds = M->Waves.timeTicks() * double(ei::waves::Tick);
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	// The campaign's day and the scene hour (weather_mist.gd _process; AUD-03acbb3).
	const double GameHours = Script ? ei::mist::sceneHours(Script->GameHours, double(Script->WorldHour)) : 12.0;
	if (Seconds == Clock)
	{
		return;
	}
	const double Delta = Clock >= 0.0 ? Seconds - Clock : 0.0;
	const double Elapsed = Hours >= 0.0 ? GameHours - Hours : 0.0;
	if (ei::mist::restarts(Clock, Seconds, Hours, GameHours))
	{
		// A jump (load, script time change): start over.
		ClearVolumes();
		Cache.clear();
		Climate = ei::mist::Climate();
	}
	Clock = Seconds;
	Hours = GameHours;
	float Intensity = 0.0f;
	if (const AEIRainSnow* W = AEIRainSnow::Find(this))
	{
		Intensity = W->Shown() == 1 ? float(W->Density) / 64.0f : 0.0f;
	}
	const UEIWindSubsystem* Wind = UEIWindSubsystem::Get(this);
	const ei::wind::Frame F = Wind && Wind->IsRunning() ? Wind->Frame : ei::wind::Frame();
	Climate.advance(Intensity, float(FMath::Clamp(Elapsed, 0.0, 0.25)), float(FMath::Clamp(Delta, 0.0, 0.5)), F.dirX, F.dirY, F.gust);
	const std::array<float, 2> Weights = ei::mist::densityWeights(GameHours, Climate.wetness);
	Rain = Climate.rain;
	Wetness = Climate.wetness;
	WaterWeight = Weights[0];
	SwampWeight = Weights[1];
	const FVector L = Rig->GetActorLocation();
	const ei::Vec2 Centre{float(L.X / 100.0), float(-L.Y / 100.0)};
	Admit(Centre);
	for (auto& [Key, V] : Live)
	{
		const float DX = Centre.x - (float(Key.X) + 0.5f) * ei::mist::Cell, DY = Centre.y - (float(Key.Y) + 0.5f) * ei::mist::Cell;
		V.Material->SetVectorParameterValue(TEXT("Weights"), FLinearColor(Weights[0], Weights[1], 0.0f, 0.0f));
		V.Material->SetVectorParameterValue(TEXT("Drift"), FLinearColor(Climate.drift.x, Climate.drift.y, 0.0f, 0.0f));
		V.Material->SetScalarParameterValue(TEXT("Reveal"), ei::mist::reveal(float(Clock - V.Birth), std::sqrt(DX * DX + DY * DY)));
	}
	++Updates;
}
