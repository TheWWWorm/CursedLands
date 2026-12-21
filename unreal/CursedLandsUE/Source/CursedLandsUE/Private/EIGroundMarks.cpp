#include "EIGroundMarks.h"
#include "EIFormats_burn.h"
#include "EIGraphicsSettings.h"
#include "EIArenaHooks.h"
#include "EIArenaGameMode.h"

#include "EICameraShake.h"
#include "EIBriefings.h"
#include "EIOptions.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "EIFormats_surface.h"

#include "Components/CapsuleComponent.h"
#include "Components/DecalComponent.h"
#include "EIFigureComponent.h"
#include "EIFormats_gfx.h"
#include "EIGameData.h"
#include "EISaveGame.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "EIUnitFog.h"
#include "EIFormats_marks.h"
#include "EIFormats_fog.h"
#include "EIUnitView.h"
#include "EIUnrealConvert.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
const TCHAR* DecalPath = TEXT("/Game/EI/M_EIDecal.M_EIDecal");
constexpr float DepthCm = 100.0f;  // half the remake's 2 m projection box
// hit: head, body, left / right hand, legs (HIT_PARTS).
const TCHAR* HitParts[6] = {TEXT("hd"), TEXT("bd"), TEXT("lh2"), TEXT("rh2"), TEXT("ll2"), TEXT("rl2")};
}  // namespace

AEIGroundMarks::AEIGroundMarks()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

AEIGroundMarks* AEIGroundMarks::Find(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (World)
	{
		const AEIUnit* Unit = Cast<AEIUnit>(WorldContext);
		const AEIMapActor* Board = Unit ? EIArenaHooks::MapFor(Unit) : nullptr;
		if (!Board) if (auto Mode = AEIArenaGameMode::Get(WorldContext)) Board = Mode->Map;
		for (TActorIterator<AEIGroundMarks> It(World); It; ++It)
		{
			if (Board && It->Map.Get() != Board) continue;
			return *It;
		}
	}
	return nullptr;
}

AEIGroundMarks* AEIGroundMarks::FindAt(const UObject* Context,float X,float Y)
{
	if (auto Board=EIArenaHooks::MapAt(Context,X,Y)) { for (TActorIterator<AEIGroundMarks> It(Context->GetWorld());It;++It) if (It->Map.Get()==Board) return *It; return nullptr; }
	return Find(Context);
}

void AEIGroundMarks::ClearMarks()
{
	for (TArray<FMark>* List : {&Blood, &Foot, &Fire, &ReplicaPools})
	{
		for (const FMark& M : *List)
			if (M.Decal) M.Decal->DestroyComponent();
		List->Reset();
	}
	++PoolRevision;  // a peer that mirrors the pools sees them go
}

void AEIGroundMarks::Setup(AEIMapActor* InMap, bool bInReplicaPools)
{
	Map = InMap;
	bReplicaPools = bInReplicaPools;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (Data && Data->IsOpen() && Data->Game().db)
	{
		BloodRows = ei::marks::printRows(*Data->Game().db, "blood_prints");
		BloodTexture = EIUnreal::MakeTexture(Data->Game().loadImage("bloodprints"), true, true);
		FootRows = ei::marks::printRows(*Data->Game().db, "foot_prints");
		FireRows = ei::marks::printRows(*Data->Game().db, "fire_prints");
	}
	// gfx_soft_ground: only zones with loose (9) or packed (12) snow keep tracks.
	const ei::Terrain* T = InMap ? InMap->TerrainData() : nullptr;
	if (T)
	{
		for (const uint8_t G : T->ground)
		{
			SnowCells += G == ei::surface::ground::LooseSnow || G == ei::surface::ground::PackedSnow ? 1 : 0;
		}
	}
	UMaterialInstanceDynamic* Land = InMap ? InMap->GetTerrainMaterial() : nullptr;
	// GitHub #167: the trails are the option's (the land's soft layer, EIMapActor, was the only part it switched off).
	const bool bSoftGround = !FParse::Param(FCommandLine::Get(), TEXT("EINoSoftGround")) && EIGraphicsSettings::On("gfx_soft_ground");
	if (SnowCells > 0 && Land && bSoftGround)
	{
		TrackTexture = UTexture2D::CreateTransient(TrackTexels, TrackTexels, PF_FloatRGBA);
		TrackTexture->SRGB = false;
		TrackTexture->Filter = TF_Bilinear;
		TrackTexture->AddressX = TrackTexture->AddressY = TA_Clamp;
		TrackTexture->CompressionSettings = TC_HDR;
		TrackTexture->UpdateResource();
		Track.Init(FFloat16Color(FLinearColor(0.0f, 0.0f, -1000.0f, 0.0f)), TrackTexels * TrackTexels);
		Land->SetTextureParameterValue(TEXT("SnowTrack"), TrackTexture);
		if (InMap->bArenaCoordinates) RecentreTrack(InMap->GetActorLocation()+FVector(3200,-3200,0));
	}
}

void AEIGroundMarks::RecentreTrack(const FVector& Hero)
{
	// The window moves in whole metres when the hero is 16 m off its centre.
	const int32 Size = TrackTexels / TrackPerMetre;
	const FIntPoint Want(FMath::FloorToInt(float(Hero.X / 100.0)) - Size / 2, FMath::FloorToInt(float(-Hero.Y / 100.0)) - Size / 2);
	if (TrackOrigin.X != MIN_int32 && FMath::Abs(Want.X - TrackOrigin.X) < 16 && FMath::Abs(Want.Y - TrackOrigin.Y) < 16)
	{
		return;
	}
	// The new window is filled from the world sectors it covers (AUD-5a24868).
	const bool bWasMarked = bTrackWindowMarked, bFirst = TrackOrigin.X == MIN_int32;
	bTrackWindowMarked = false;
	const FIntPoint Texel0(Want.X * TrackPerMetre, Want.Y * TrackPerMetre);
	const auto SectorOf = [](int32 T) { return T >= 0 ? T / TrackSectorTexels : -((-T + TrackSectorTexels - 1) / TrackSectorTexels); };
	TArray<FFloat16Color> Moved;
	for (int32 SY = SectorOf(Texel0.Y); SY <= SectorOf(Texel0.Y + TrackTexels - 1); ++SY)
	{
		for (int32 SX = SectorOf(Texel0.X); SX <= SectorOf(Texel0.X + TrackTexels - 1); ++SX)
		{
			const FTrackSector* Sector = TrackSectors.Find(FIntPoint(SX, SY));
			if (!Sector)
			{
				continue;
			}
			if (!bTrackWindowMarked)
			{
				Moved.Init(FFloat16Color(FLinearColor(0.0f, 0.0f, -1000.0f, 0.0f)), TrackTexels * TrackTexels);
				bTrackWindowMarked = true;
			}
			const int32 X0 = FMath::Max(SX * TrackSectorTexels, Texel0.X), X1 = FMath::Min((SX + 1) * TrackSectorTexels, Texel0.X + TrackTexels);
			const int32 Y0 = FMath::Max(SY * TrackSectorTexels, Texel0.Y), Y1 = FMath::Min((SY + 1) * TrackSectorTexels, Texel0.Y + TrackTexels);
			for (int32 Y = Y0; Y < Y1; ++Y)
			{
				FMemory::Memcpy(&Moved[(Y - Texel0.Y) * TrackTexels + X0 - Texel0.X],
					&Sector->Texels[(Y - SY * TrackSectorTexels) * TrackSectorTexels + X0 - SX * TrackSectorTexels], (X1 - X0) * sizeof(FFloat16Color));
			}
		}
	}
	if (bTrackWindowMarked)
	{
		Track = MoveTemp(Moved);
	}
	else if (bWasMarked || Track.Num() != TrackTexels * TrackTexels)
	{
		Track.Init(FFloat16Color(FLinearColor(0.0f, 0.0f, -1000.0f, 0.0f)), TrackTexels * TrackTexels);
	}
	TrackOrigin = Want;
	// A blank window over blank ground needs no new texture after the first (the audit's 8 MiB copy for every recentre).
	if (bTrackWindowMarked || bWasMarked || bFirst)
	{
		UploadTrack(0, 0, TrackTexels, TrackTexels);
		++TrackFullUploads;
	}
	if (AEIMapActor* M = Map.Get())
	{
		if (UMaterialInstanceDynamic* Land = M->GetTerrainMaterial())
		{
			Land->SetVectorParameterValue(TEXT("SnowTrackOrigin"), FLinearColor(float(TrackOrigin.X), float(TrackOrigin.Y), float(Size), 0.0f));
		}
	}
}

void AEIGroundMarks::StoreTrack(int32 X0, int32 Y0, int32 X1, int32 Y1)
{
	if (X1 <= X0 || Y1 <= Y0 || TrackOrigin.X == MIN_int32 || Track.Num() != TrackTexels * TrackTexels)
	{
		return;
	}
	const FIntPoint Texel0(TrackOrigin.X * TrackPerMetre, TrackOrigin.Y * TrackPerMetre);
	const auto SectorOf = [](int32 T) { return T >= 0 ? T / TrackSectorTexels : -((-T + TrackSectorTexels - 1) / TrackSectorTexels); };
	const int32 SX0 = SectorOf(Texel0.X + X0), SX1 = SectorOf(Texel0.X + X1 - 1), SY0 = SectorOf(Texel0.Y + Y0), SY1 = SectorOf(Texel0.Y + Y1 - 1);
	for (int32 SY = SY0; SY <= SY1; ++SY)
	{
		for (int32 SX = SX0; SX <= SX1; ++SX)
		{
			const FIntPoint Key(SX, SY);
			FTrackSector* Sector = TrackSectors.Find(Key);
			if (!Sector)
			{
				// soft_ground_deform _make_room: past the cap the sector stepped on longest ago goes, never one this
				// stamp writes; an expired one (no track left to draw) goes first.
				while (TrackSectors.Num() >= MaxTrackSectors)
				{
					const FIntPoint* Oldest = nullptr;
					float Time = TNumericLimits<float>::Max();
					for (const auto& [K, S] : TrackSectors)
					{
						if ((K.X < SX0 || K.X > SX1 || K.Y < SY0 || K.Y > SY1) && S.Last < Time)
						{
							Oldest = &K;
							Time = S.Last;
						}
					}
					if (!Oldest) break;
					TrackSectors.Remove(FIntPoint(*Oldest));
					++TrackSectorsRetired;
				}
				Sector = &TrackSectors.Add(Key);
				Sector->Texels.Init(FFloat16Color(FLinearColor(0.0f, 0.0f, -1000.0f, 0.0f)), TrackSectorTexels * TrackSectorTexels);
			}
			Sector->Last = TrackClock;
			const int32 WX0 = FMath::Max(SX * TrackSectorTexels, Texel0.X + X0), WX1 = FMath::Min((SX + 1) * TrackSectorTexels, Texel0.X + X1);
			const int32 WY0 = FMath::Max(SY * TrackSectorTexels, Texel0.Y + Y0), WY1 = FMath::Min((SY + 1) * TrackSectorTexels, Texel0.Y + Y1);
			for (int32 Y = WY0; Y < WY1; ++Y)
			{
				FMemory::Memcpy(&Sector->Texels[(Y - SY * TrackSectorTexels) * TrackSectorTexels + WX0 - SX * TrackSectorTexels],
					&Track[(Y - Texel0.Y) * TrackTexels + WX0 - Texel0.X], (WX1 - WX0) * sizeof(FFloat16Color));
			}
		}
	}
	bTrackWindowMarked = true;
}

void AEIGroundMarks::UploadTrack(int32 X0, int32 Y0, int32 X1, int32 Y1)
{
	if (!TrackTexture || X1 <= X0 || Y1 <= Y0)
	{
		return;
	}
	// The region's rows copied now (the render thread reads them later).
	const int32 W = X1 - X0, H = Y1 - Y0;
	uint8* Copy = static_cast<uint8*>(FMemory::Malloc(size_t(W) * H * sizeof(FFloat16Color)));
	for (int32 Y = 0; Y < H; ++Y)
	{
		FMemory::Memcpy(Copy + size_t(Y) * W * sizeof(FFloat16Color), &Track[(Y0 + Y) * TrackTexels + X0], W * sizeof(FFloat16Color));
	}
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(X0, Y0, 0, 0, W, H);
	TrackTexture->UpdateTextureRegions(0, 1, Region, W * sizeof(FFloat16Color), sizeof(FFloat16Color), Copy,
		[](uint8* Data, const FUpdateTextureRegion2D* R)
		{
			FMemory::Free(Data);
			delete R;
		});
}

int32 AEIGroundMarks::SnowGroundAt(float X, float Y) const
{
	const AEIMapActor* M = Map.Get();
	const ei::Terrain* T = M ? M->TerrainData() : nullptr;
	if (!T) return -1;
	// Soles, walkers and the track window remain in world EI metres. Only
	// the terrain read is board-local, exactly as HeightAtEI/InstallSoftTiles.
	const auto Local = M->TerrainLocalEI(X, Y);
	const int64 W = int64(T->sectorsX) * ei::Terrain::SECTOR, H = int64(T->sectorsY) * ei::Terrain::SECTOR;
	if (!std::isfinite(Local.X) || !std::isfinite(Local.Y) || Local.X < 0 || Local.Y < 0 || Local.X >= W || Local.Y >= H) return -1;
	const size_t Cell = size_t(std::floor(Local.Y)) * size_t(W) + size_t(std::floor(Local.X));
	return Cell < T->ground.size() ? T->ground[Cell] : -1;
}

int32 AEIGroundMarks::MarkGroundAt(float X, float Y) const
{
	const AEIMapActor* M = Map.Get();
	const ei::Terrain* T = M ? M->TerrainData() : nullptr;
	if (!T) return -1;
	const auto Local = M->TerrainLocalEI(X, Y);
	if (!std::isfinite(Local.X) || !std::isfinite(Local.Y)) return 8;
	// Keep mark_ground's rounded cell and liquid override, including its
	// unnamed row8 off-map. Never clamp a foreign board onto this terrain.
	const double CX = std::round(Local.X), CY = std::round(Local.Y);
	const int64 W = int64(T->sectorsX) * ei::Terrain::SECTOR, H = int64(T->sectorsY) * ei::Terrain::SECTOR;
	if (CX < 0 || CY < 0 || CX >= W || CY >= H) return 8;
	const size_t Cell = size_t(CY) * size_t(W) + size_t(CX);
	if (Cell >= T->ground.size() || Cell >= T->liquidGround.size() || (!T->water.empty() && Cell >= T->water.size())) return 8;
	return T->markGround(float(Local.X), float(Local.Y));
}

uint32 AEIGroundMarks::MarkRandom()
{
	if (!bMarkStreamSeeded)
	{
		MarkStream.Initialize(int32(FPlatformTime::Cycles() ^ GetUniqueID()));
		bMarkStreamSeeded = true;
	}
	return MarkStream.GetUnsignedInt();
}

bool AEIGroundMarks::SnowAllowed(float X, float Y, float Height) const
{
	const int32 Ground = SnowGroundAt(X, Y);
	if (Ground < 0) return false;
	const AEIMapActor* M = Map.Get();
	const auto Local = M->TerrainLocalEI(X, Y);
	const float Water = M->TerrainData()->waterAt(float(Local.X), float(Local.Y));
	return ei::surface::stepAllowed(Ground, M->HeightAtEI(X, Y), Height, std::isfinite(Water) ? Water : -1e9f);
}

namespace
{
// AUD-d3073e4: a mark's dense snow tiles are installed only where the track window (the 64 m the texture holds round
// the camera) receives its texels; beyond it a step would sink the land with no track to draw. Clips the rectangle
// (EI metres) to the window; false when nothing is left.
bool ClipToTrackWindow(const FIntPoint& Origin, float& X0, float& Y0, float& X1, float& Y1)
{
	const float Span = float(AEIGroundMarks::TrackTexels) / float(AEIGroundMarks::TrackPerMetre);
	X0 = FMath::Max(X0, float(Origin.X));
	Y0 = FMath::Max(Y0, float(Origin.Y));
	X1 = FMath::Min(X1, float(Origin.X) + Span);
	Y1 = FMath::Min(Y1, float(Origin.Y) + Span);
	return X0 < X1 && Y0 < Y1;
}
}

void AEIGroundMarks::StampSnow(const ei::marks::Sole& Sole, int32 Walking)
{
	AEIMapActor* M = Map.Get();
	const ei::Terrain* T = M ? M->TerrainData() : nullptr;
	if (!TrackTexture || !T || TrackOrigin.X == MIN_int32)
	{
		return;
	}
	// add_travel from the same contact (ground_marks.gd passes the sole as the
	// centre); samples between soles lie on the terrain.
	ei::surface::Walker& Walker = Walkers.FindOrAdd(Walking);
	const ei::surface::TrailSegment Seg = ei::surface::linkTravel(Walker, {Sole.x, Sole.y},
		ei::surface::clampStepExtent({Sole.w, Sole.h}), TrackClock, [this, &Sole](ei::Vec2 P)
		{
			const AEIMapActor* On = Map.Get();
			return SnowAllowed(P.x, P.y, P.x == Sole.x && P.y == Sole.y ? Sole.height : On->HeightAtEI(P.x, P.y));
		});
	if (!Walker.valid)
	{
		Walkers.Remove(Walking);
		return;
	}
	const int G = SnowGroundAt(Sole.x, Sole.y);
	if (G < 0) { Walkers.Remove(Walking); return; }
	if (Seg.valid)
	{
		StampTrail(Seg, ei::surface::looseProfile(G).compression);
	}
	// add_step / paint: the clamped sole, its pressure, r = |rotated local / extent|.
	const ei::Vec2 Extent = ei::surface::clampStepExtent({Sole.w, Sole.h});
	const float Pressure = ei::surface::stepPressure(Extent);
	const float Compression = ei::surface::looseProfile(G).compression;
	const float Reach = 1.8f * FMath::Max(Extent.x, Extent.y);
	// soft_ground_deform: the mark's tiles take the dense patch, inside the track window.
	float IX0 = Sole.x - Reach, IY0 = Sole.y - Reach, IX1 = Sole.x + Reach, IY1 = Sole.y + Reach;
	if (ClipToTrackWindow(TrackOrigin, IX0, IY0, IX1, IY1))
	{
		M->InstallSoftTiles(IX0, IY0, IX1, IY1);
	}
	const int32 X0 = FMath::Max(0, FMath::FloorToInt((Sole.x - Reach - TrackOrigin.X) * TrackPerMetre));
	const int32 Y0 = FMath::Max(0, FMath::FloorToInt((Sole.y - Reach - TrackOrigin.Y) * TrackPerMetre));
	const int32 X1 = FMath::Min(TrackTexels, FMath::CeilToInt((Sole.x + Reach - TrackOrigin.X) * TrackPerMetre) + 1);
	const int32 Y1 = FMath::Min(TrackTexels, FMath::CeilToInt((Sole.y + Reach - TrackOrigin.Y) * TrackPerMetre) + 1);
	const float C = FMath::Cos(Sole.angle), S = FMath::Sin(Sole.angle);
	for (int32 Y = Y0; Y < Y1; ++Y)
	{
		for (int32 X = X0; X < X1; ++X)
		{
			const float PX = TrackOrigin.X + (X + 0.5f) / TrackPerMetre - Sole.x, PY = TrackOrigin.Y + (Y + 0.5f) / TrackPerMetre - Sole.y;
			const float LX = PX * C + PY * S, LY = -PX * S + PY * C;
			const float R = FMath::Sqrt(FMath::Square(LX / Extent.x) + FMath::Square(LY / Extent.y));
			const ei::surface::Stamp Stamp = ei::surface::footStamp(R, Pressure);
			if (Stamp.depression <= 0.0f && Stamp.rim <= 0.0f)
			{
				continue;
			}
			FFloat16Color& Texel = Track[Y * TrackTexels + X];
			const FLinearColor Old = Texel.GetFloats();
			const ei::surface::TrackTexel New = ei::surface::applyStamp({Old.R, Old.G, Old.B, Old.A}, Stamp, TrackClock);
			// A carries the ground's compression (the shader's soft_height scale).
			Texel = FFloat16Color(FLinearColor(New.r, New.g, New.b, FMath::Max(Old.A, Compression)));
		}
	}
	StoreTrack(X0, Y0, X1, Y1);
	UploadTrack(X0, Y0, X1, Y1);
	++SnowStamps;
}

void AEIGroundMarks::StampTrail(const ei::surface::TrailSegment& Seg, float Compression)
{
	const float Radius = Seg.width * ei::surface::TrailSupport;
	float IX0 = FMath::Min(Seg.from.x, Seg.to.x) - Radius, IY0 = FMath::Min(Seg.from.y, Seg.to.y) - Radius;
	float IX1 = FMath::Max(Seg.from.x, Seg.to.x) + Radius, IY1 = FMath::Max(Seg.from.y, Seg.to.y) + Radius;
	if (AEIMapActor* M = Map.Get(); M && ClipToTrackWindow(TrackOrigin, IX0, IY0, IX1, IY1))
	{
		M->InstallSoftTiles(IX0, IY0, IX1, IY1);
	}
	const int32 X0 = FMath::Max(0, FMath::FloorToInt((FMath::Min(Seg.from.x, Seg.to.x) - Radius - TrackOrigin.X) * TrackPerMetre));
	const int32 Y0 = FMath::Max(0, FMath::FloorToInt((FMath::Min(Seg.from.y, Seg.to.y) - Radius - TrackOrigin.Y) * TrackPerMetre));
	const int32 X1 = FMath::Min(TrackTexels, FMath::CeilToInt((FMath::Max(Seg.from.x, Seg.to.x) + Radius - TrackOrigin.X) * TrackPerMetre) + 1);
	const int32 Y1 = FMath::Min(TrackTexels, FMath::CeilToInt((FMath::Max(Seg.from.y, Seg.to.y) + Radius - TrackOrigin.Y) * TrackPerMetre) + 1);
	const FVector2f From(Seg.from.x, Seg.from.y), Along(Seg.to.x - Seg.from.x, Seg.to.y - Seg.from.y);
	const float LengthSq = FMath::Max(Along.SquaredLength(), 1e-6f);
	for (int32 Y = Y0; Y < Y1; ++Y)
	{
		for (int32 X = X0; X < X1; ++X)
		{
			const FVector2f P(TrackOrigin.X + (X + 0.5f) / TrackPerMetre, TrackOrigin.Y + (Y + 0.5f) / TrackPerMetre);
			const FVector2f Nearest = From + Along * FMath::Clamp(FVector2f::DotProduct(P - From, Along) / LengthSq, 0.0f, 1.0f);
			float R = FVector2f::Distance(P, Nearest) / Seg.width;
			if (R > ei::surface::TrailSupport)
			{
				continue;
			}
			// World-anchored shoulder noise: the engine's Perlin noise stands in
			// for the remake's FastNoiseLite simplex taps (same frequency, offsets).
			const float Q = ei::surface::EdgeNoiseFrequency * ei::surface::PerlinEdgeFrequencyScale;
			const float N1 = ei::surface::PerlinEdgeGain * FMath::PerlinNoise2D(FVector2D(P.X * Q, P.Y * Q));
			const float N2 = ei::surface::PerlinEdgeGain * FMath::PerlinNoise2D(FVector2D((P.X * 3.7f + 43.0f) * Q, (P.Y * 3.7f - 17.0f) * Q));
			R /= 1.0f + ei::surface::trailRoughness(N1, N2);
			const ei::surface::Stamp Stamp = ei::surface::trailStamp(R, Seg.pressure);
			if (Stamp.depression <= 0.0f && Stamp.rim <= 0.0f)
			{
				continue;
			}
			FFloat16Color& Texel = Track[Y * TrackTexels + X];
			const FLinearColor Old = Texel.GetFloats();
			const ei::surface::TrackTexel New = ei::surface::applyStamp({Old.R, Old.G, Old.B, Old.A}, Stamp, TrackClock);
			Texel = FFloat16Color(FLinearColor(New.r, New.g, New.b, FMath::Max(Old.A, Compression)));
		}
	}
	StoreTrack(X0, Y0, X1, Y1);
	UploadTrack(X0, Y0, X1, Y1);
	++SnowTrails;
}

bool AEIGroundMarks::AddBlood(float X, float Y, float R0, float R1, int32 Code, bool bSplash)
{
	const AEIMapActor* M = Map.Get();
	const ei::Terrain* T = M ? M->TerrainData() : nullptr;
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(DecalPath);
	if (!T || !Base || !BloodTexture)
	{
		return false;
	}
	const int32 Ground = MarkGroundAt(X, Y);
	if (Ground < 0 || Ground >= int32(BloodRows.size()) || !BloodRows[size_t(Ground)].valid())
	{
		return false;
	}
	FMark Mark;
	Mark.Mark = ei::marks::blood(BloodRows[size_t(Ground)], X, Y, R0, R1, Code, bSplash, MarkRandom(), MarkRandom());
	const std::array<float, 3> Cell = ei::marks::bloodCell(Code);
	if (!MakeDecal(Mark, BloodTexture, FLinearColor(Cell[0], Cell[1], Cell[2], Cell[2])))
	{
		return false;
	}
	KeepBlood(Mark);
	return true;
}

void AEIGroundMarks::KeepBlood(FMark& Mark)
{
	Blood.Add(Mark);
	while (Blood.Num() > MaxBlood)
	{
		if (Blood[0].bPool) ++PoolRevision;
		Blood[0].Decal->DestroyComponent();
		Blood.RemoveAt(0);
	}
}

bool AEIGroundMarks::AddPool(const ei::marks::PoolRecord& Recipe)
{
	FMark Mark;
	if (!MakePool(Mark, Recipe)) return false;
	Mark.PoolId = ++LastPoolId;
	++PoolRevision;
	KeepBlood(Mark);
	return true;
}

bool AEIGroundMarks::MakePool(FMark& Mark, const ei::marks::PoolRecord& Recipe)
{
	if (!ei::marks::validPool(Recipe))
	{
		return false;
	}
	Mark.Mark = ei::marks::restorePool(Recipe);
	Mark.bPool = true;
	Mark.Recipe = Recipe;
	Mark.Recipe.age = 0;
	const std::array<float, 3> Cell = ei::marks::bloodCell(Recipe.code);
	if (!MakeDecal(Mark, BloodTexture, FLinearColor(Cell[0], Cell[1], Cell[2], Cell[2])))
	{
		return false;
	}
	Mark.Decal->SetVisibility(EIOptions::Get("marks") != 0);  // ground_marks.gd: the option applies to the shown mark
	return true;
}

ei::marks::PoolRecord AEIGroundMarks::AgedPool(const FMark& Mark)
{
	auto Recipe = Mark.Recipe;
	Recipe.age = Recipe.life - Mark.Mark.life;
	return Recipe;
}

void AEIGroundMarks::CapturePoolLedger(TArray<ei::marks::PoolLedgerRow>& Out) const
{
	Out.Reset();
	if (!Map.IsValid()) return;
	const FVector2D Size = Map->SizeEI();
	for (const FMark& Mark : Blood)
	{
		if (!Mark.bPool) continue;
		const auto Recipe = AgedPool(Mark);
		if (ei::marks::validPoolSite(Recipe, Size.X, Size.Y)) Out.Add({Mark.PoolId, Recipe});
	}
}

bool AEIGroundMarks::ApplyPoolLedger(TConstArrayView<ei::marks::PoolLedgerRow> Rows)
{
	if (!bReplicaPools) return false;

	// Prepare the new decals before touching the currently displayed pool set.
	TArray<FMark> Added;
	TSet<int64> Retained;
	for (const auto& Row : Rows)
	{
		Retained.Add(Row.id);
		if (ReplicaPools.ContainsByPredicate([&](const FMark& M){ return M.PoolId == Row.id; })) continue;
		FMark Mark;
		if (!MakePool(Mark, Row.pool))
		{
			for (const FMark& Made : Added) Made.Decal->DestroyComponent();
			return false;
		}
		Mark.PoolId = Row.id;
		Added.Add(MoveTemp(Mark));
	}

	ReplicaPools.RemoveAll([&](const FMark& M)
	{
		if (Retained.Contains(M.PoolId)) return false;
		M.Decal->DestroyComponent();
		return true;
	});
	for (FMark& Mark : ReplicaPools)
	{
		const auto* Row = Rows.FindByPredicate([&](const auto& Entry){ return Entry.id == Mark.PoolId; });
		check(Row);
		Mark.Mark = ei::marks::restorePool(Row->pool);
		Place(Mark);
	}
	ReplicaPools.Append(MoveTemp(Added));
	RefreshMarkVisibility();
	return true;
}

void AEIGroundMarks::SavePools(TArray<FEISavedPool>& Out) const
{
	Out.Reset();
	for (const FMark& M : (bReplicaPools ? ReplicaPools : Blood))
	{
		if (!M.bPool)
		{
			continue;
		}
		const auto R = AgedPool(M);
		FEISavedPool& S = Out.AddDefaulted_GetRef();
		S.X = R.x;
		S.Y = R.y;
		S.R = R.r;
		S.Life = R.life;
		S.Fade = R.fade;
		S.Alpha = R.alpha;
		S.Code = R.code;
		S.Turn = R.turn;
		S.Angle = R.angle;
		S.Age = R.age;
	}
}

int32 AEIGroundMarks::RestorePools(const TArray<FEISavedPool>& In)
{
	int32 N = 0;
	for (const FEISavedPool& S : In)
	{
		ei::marks::PoolRecord R;
		R.x = S.X;
		R.y = S.Y;
		R.r = S.R;
		R.life = S.Life;
		R.fade = S.Fade;
		R.alpha = S.Alpha;
		R.code = S.Code;
		R.turn = S.Turn;
		R.angle = S.Angle;
		R.age = S.Age;
		N += AddPool(R) ? 1 : 0;
	}
	return N;
}

bool AEIGroundMarks::MakeDecal(FMark& M, UTexture2D* Texture, const FLinearColor& Cell)
{
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(DecalPath);
	if (!Base || !Texture)
	{
		return false;
	}
	M.Material = UMaterialInstanceDynamic::Create(Base, this);
	M.Material->SetTextureParameterValue(TEXT("Tex"), Texture);
	M.Material->SetVectorParameterValue(TEXT("Cell"), Cell);
	M.Material->SetScalarParameterValue(TEXT("Turn"), float(M.Mark.turn));
	UDecalComponent* D = NewObject<UDecalComponent>(this);
	D->SetDecalMaterial(M.Material);
	D->SetupAttachment(RootComponent);
	// The remake fades marks beyond 70 m; the engine fades by screen size.
	D->SetFadeScreenSize(0.002f);
	D->RegisterComponent();
	M.Decal = D;
	Place(M);
	return true;
}

UTexture2D* AEIGroundMarks::FootTexture(int32 Bloody)
{
	const FString Name = Bloody < 0 ? FString(TEXT("footprints")) : FString::Printf(TEXT("footprints%d"), Bloody + 1);
	if (TObjectPtr<UTexture2D>* Found = FootTextures.Find(Name))
	{
		return *Found;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UTexture2D* T = Data && Data->IsOpen() ? EIUnreal::MakeTexture(Data->Game().loadImage(TCHAR_TO_UTF8(*Name)), true, true) : nullptr;
	FootTextures.Add(Name, T);
	return T;
}

void AEIGroundMarks::SeatEyes(TArray<FEye>& Out) const
{
	Out.Reset();
	// The Arena's boards have no party sight and keep the old rule.
	if (!GetWorld() || EIArenaHooks::IsArena(this)) return;
	// CL-660: every seat's living party bodies, the host's units and a guest's replicas alike, by their sight reach
	// (the host's fog, on the replica's record); before, a guest had none and kept only the prints of seen units.
	EIUnitView::ForEachPresentation(*GetWorld(), [&Out](const EIUnitView::Presentation& U)
	{
		if (!U.PlayerUnit || !U.Alive || U.Sight <= 0.f || (U.Actor->IsHidden() && !U.FogHidden)) return;
		Out.Add({float(U.Feet.X / 100.0), float(-U.Feet.Y / 100.0), U.Sight});
	});
}

void AEIGroundMarks::RevealPrints(const TArray<FEye>& Eyes)
{
	for (FMark& M : Foot)
	{
		if (!M.bHiddenPrint) continue;
		for (const FEye& E : Eyes)
		{
			if (ei::marks::printRevealed(M.Mark.x - E.X, M.Mark.y - E.Y, M.RevealScale, E.Range))
			{
				M.bHiddenPrint = false;
				++HiddenPrintsRevealed;
				break;
			}
		}
	}
}

int32 AEIGroundMarks::AddFootprint(const ei::marks::Sole& Sole, int32 Code, int32 Bloody, bool bMakeHidden, float RevealScale)
{
	std::vector<const ei::marks::Mark*> Under;
	Under.reserve(size_t(Blood.Num()+ReplicaPools.Num()));
	for (const FMark& B : Blood)
	{
		Under.push_back(&B.Mark);
	}
	for (const FMark& B : ReplicaPools) Under.push_back(&B.Mark);
	const int32 Found = ei::marks::poolUnder(Under, Sole.x, Sole.y, Sole.w, Sole.h);
	if (Found >= 0)
	{
		Bloody = Found;
	}
	const int32 Ground = MarkGroundAt(Sole.x, Sole.y);
	const std::vector<ei::marks::PrintRow>& Rows = Bloody < 0 ? FootRows : BloodRows;
	if (Ground >= 0 && Ground < int32(Rows.size()) && Rows[size_t(Ground)].valid())
	{
		FMark Mark;
		Mark.Mark = ei::marks::footprint(Rows[size_t(Ground)], Sole.x, Sole.y, Sole.w, Sole.h, Sole.angle, Code, Bloody);
		const std::array<float, 4> Cell = ei::marks::footCell(Code);
		Mark.bHiddenPrint = bMakeHidden;
		Mark.RevealScale = RevealScale;
		if (MakeDecal(Mark, FootTexture(Bloody), FLinearColor(Cell[0], Cell[1], Cell[2], Cell[3])))
		{
			if (bMakeHidden)
			{
				Mark.Decal->SetVisibility(false);
				++HiddenPrintsMade;
			}
			Foot.Add(Mark);
			++Footprints;
			LastFootprint = FVector(Sole.x, Sole.y, Sole.height);
			BloodyFootprints += Bloody >= 0 ? 1 : 0;
			while (Foot.Num() > MaxFoot)
			{
				Foot[0].Decal->DestroyComponent();
				Foot.RemoveAt(0);
			}
		}
	}
	return Found;
}

bool AEIGroundMarks::SoleContact(const EIUnitView::Presentation& Unit, const FString& Part, ei::marks::Sole& OutSole, bool& bGrounded)
{
	bGrounded = false;
	std::vector<ei::Vec3> Points;
	FVector2D Forward;
	float Bottom = 0.0f;
	if (!Unit.Figure->PartVertices(Part, Points, Forward, Bottom))
	{
		if (Steps<=4 && FParse::Param(FCommandLine::Get(),TEXT("EICoopVisualTrace"))) UE_LOG(LogTemp,Display,TEXT("Ground contact missing part=%s actor=%s"),*Part,*Unit.Actor->GetClass()->GetName());
		return false;
	}
	// _sole_contact: the foot's box near the ground, its sole on it.
	const AEIMapActor* OnMap = Map.Get();
	FVector Pivot;
	Unit.PartPoint(*Part, Pivot);
	if (Steps<=4 && FParse::Param(FCommandLine::Get(),TEXT("EICoopVisualTrace"))) UE_LOG(LogTemp,Display,TEXT("Ground contact actor=%s part=%s feetZ=%.3f bottom=%.3f floor=%.3f style=%d rows=%d"),*Unit.Actor->GetClass()->GetName(),*Part,Unit.Feet.Z/100,Bottom,OnMap?OnMap->HeightAtEI(float(Pivot.X/100),float(-Pivot.Y/100)):-999.f,Unit.Ground.footprintType,int32(FootRows.size()));
	if (!OnMap || Bottom > OnMap->HeightAtEI(float(Pivot.X / 100.0), float(-Pivot.Y / 100.0)) + 0.09f)
	{
		return true;
	}
	OutSole = ei::marks::sole(Points, float(Forward.X), float(Forward.Y));
	bGrounded = OutSole.valid && OutSole.height <= OnMap->HeightAtEI(OutSole.x, OutSole.y) + 0.075f;
	return true;
}

void AEIGroundMarks::ClearDeformContacts(AActor* Unit, FStep& S)
{
	for (int32 I = 0; I < S.FootParts.Num(); ++I)
	{
		Walkers.Remove(int32(HashCombine(Unit->GetUniqueID(), uint32(I + 1))));
		if (S.FootGrounded.IsValidIndex(I)) S.FootGrounded[I] = false;
	}
}

void AEIGroundMarks::SweepStepStates()
{
	for (auto It = StepStates.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			// The unit is gone: its feet's walker entries go with its state (they were left behind before).
			for (int32 I = 0; I < It.Value().FootParts.Num(); ++I)
			{
				Walkers.Remove(int32(HashCombine(It.Value().UnitId, uint32(I + 1))));
			}
			It.RemoveCurrent();
		}
	}
}

void AEIGroundMarks::DeformFeet(const EIUnitView::Presentation& Unit, FStep& S)
{
	// ground_marks.gd _deform_feet, on every drawn frame of a walk or run. A foot's own contacts link into
	// its own trail, so a run's strides join up; only the footfalls of a clip's step frames left broken dots.
	if (!TrackTexture || Unit.Ground.legSegment <= 0)
	{
		return;
	}
	const AEIMapActor* OnMap = Map.Get();
	const FVector Root = Unit.Feet;
	if (!OnMap || Root.Z / 100.0 > OnMap->HeightAtEI(float(Root.X / 100.0), float(-Root.Y / 100.0)) + 0.2f)
	{
		ClearDeformContacts(Unit.Actor, S);
		return;
	}
	if (S.FootParts.IsEmpty())
	{
		// Terminal hind feet, front paws (shorter chains on quadrupeds), and each of a spider's legs.
		TArray<FString> Prefixes = {TEXT("ll"), TEXT("rl"), TEXT("lh"), TEXT("rh")};
		for (int32 Pair = 1; Pair < 9; ++Pair)
		{
			Prefixes.Add(FString::Printf(TEXT("leg%d_l"), Pair));
			Prefixes.Add(FString::Printf(TEXT("leg%d_r"), Pair));
		}
		for (const FString& Prefix : Prefixes)
		{
			for (int32 Segment = 8; Segment > 0; --Segment)
			{
				const FString Part = Prefix + FString::FromInt(Segment);
				FVector Pivot;
				if (Unit.PartPoint(*Part, Pivot))
				{
					S.FootParts.Add(Part);
					break;
				}
			}
		}
		S.FootAt.Init(FVector2f::ZeroVector, S.FootParts.Num());
		S.FootGrounded.Init(false, S.FootParts.Num());
	}
	for (int32 I = 0; I < S.FootParts.Num(); ++I)
	{
		ei::marks::Sole Sole;
		bool bGrounded = false;
		if (!SoleContact(Unit, S.FootParts[I], Sole, bGrounded) || !bGrounded)
		{
			S.FootGrounded[I] = false;
			continue;
		}
		const FVector2f At(Sole.x, Sole.y);
		if (S.FootGrounded[I] && FVector2f::DistSquared(At, S.FootAt[I]) < 0.0036f)
		{
			continue;
		}
		StampSnow(Sole, int32(HashCombine(Unit.Actor->GetUniqueID(), uint32(I + 1))));
		S.FootAt[I] = At;
		S.FootGrounded[I] = true;
	}
}

bool AEIGroundMarks::PlantStep(const EIUnitView::Presentation& Unit, const FString& Part, bool bLeft, FStep& S)
{
	ei::marks::Sole Sole;
	bool bGrounded = false;
	if (!SoleContact(Unit, Part, Sole, bGrounded))
	{
		return false;
	}
	const int32 Type = Unit.Ground.footprintType;
	if (Type < 0)
	{
		return true;
	}
	if (!bGrounded)
	{
		++Airborne;
		return true;
	}
	// GitHub #166: the print is the foot's own size (the original's part half-extents), not its lowest 3.5 cm.
	{
		std::vector<ei::Vec3> Posed, Rest;
		FVector2D Forward;
		float Bottom = 0.0f;
		FVector Scale = FVector::OneVector;
		if (Unit.Figure->PartVertices(Part, Posed, Forward, Bottom) && Unit.Figure->PartRest(Part, Rest, Scale))
		{
			Sole = ei::marks::print(Sole, Posed, Rest, float(Scale.X), float(Scale.Y));
		}
	}
	// The mesh fixes the footprint's position and size. Its local axis can point backwards
	// (ToadTutor's rear feet). Like the original step, turn the print along the walker.
	const FVector F = Unit.Actor->GetActorForwardVector().GetSafeNormal2D();
	ei::marks::facePrint(Sole, float(F.X), float(-F.Y));
	// A repeated marker on the same planted foot neither paints a second layer nor dries it again.
	const ei::Vec2* Last = S.LastPlant.Find(Part);
	if (!ei::marks::newFootContact(Last, Sole))
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("EICoopVisualTrace")))
			UE_LOG(LogTemp, Display, TEXT("Ground contact held %s/%s at %.3f,%.3f after %.3f,%.3f (half extents %.3f,%.3f)"),
				*Unit.Prototype(), *Part, Sole.x, Sole.y, Last->x, Last->y, Sole.w, Sole.h);
		return true;
	}
	S.LastPlant.Add(Part, ei::Vec2{Sole.x, Sole.y});
	// Option footprints (GroundMarks.prepare_footprints): off, no prints; the feet still dry.
	const int32 PrintsBefore = Footprints;
	const int32 Found = EIOptions::Get("footprints") != 0 ? AddFootprint(Sole, (int32(bLeft) << 16) | Type, S.Feet.bloody, bPlantHidden, PlantScale) : -1;
	if (Footprints > PrintsBefore)
	{
		FootLengthMin = FMath::Min(FootLengthMin, Sole.h);
		FootLengthMax = FMath::Max(FootLengthMax, Sole.h);
		FootLog.FindOrAdd(Unit.Prototype() + FString::Printf(TEXT("#%u/"), Unit.Actor->GetUniqueID()) + Part).Add(FMath::RoundToInt(Sole.h * 1000.0f));
		// Where the print's toe (its cell's top, ground_marks.gd) points against where the unit faces, in EI.
		const float TopDot = FMath::Sin(Sole.angle) * float(F.X) - FMath::Cos(Sole.angle) * float(-F.Y);
		FootTopDot += TopDot;
		FVector2f& ByWalker = FootTopByWalker.FindOrAdd(Unit.Prototype() + FString::Printf(TEXT("#%u/"), Unit.Actor->GetUniqueID()) + Part);
		ByWalker += FVector2f(TopDot, 1.0f);
		++FootTopSamples;
		if (Foot.Num() > 0 && Foot.Last().Decal)
		{
			// DeferredDecal.usf: UV = (local Z, local Y) * 0.5 + 0.5, so the cell's top edge is local -Y, its right local +Z.
			const FTransform T = Foot.Last().Decal->GetTransformIncludingDecalSize();
			const FVector Toe = (T.TransformPosition(FVector(0.0, -1.0, 0.0)) - T.GetLocation()).GetSafeNormal2D();
			const FVector Right = (T.TransformPosition(FVector(0.0, 0.0, 1.0)) - T.GetLocation()).GetSafeNormal2D();
			const FVector Fwd = F.GetSafeNormal2D();
			FootToeRenderDot += float(FVector::DotProduct(Toe, Fwd));
			FootRightRenderDot += float(FVector::DotProduct(Right, FVector(-Fwd.Y, Fwd.X, 0.0)));  // Unreal's right of forward
		}
	}
	ei::marks::afterStep(S.Feet, Found, MarkRandom());
	return true;
}

void AEIGroundMarks::Step(const EIUnitView::Presentation& Unit, int32 Index, FStep& S)
{
	const int32 Leg = Unit.Ground.legSegment;
	if (Leg <= 0 || Leg >= 9)
	{
		return;
	}
	++Steps;
	const bool bLeft = ei::marks::stepLeft(Index, Unit.Ground.firstStepRight);
	if (PlantStep(Unit, FString::Printf(TEXT("%cl%d"), bLeft ? TEXT('l') : TEXT('r'), Leg), bLeft, S))
	{
		return;
	}
	// Multi-legged figures (spiders) name their terminal segments leg1_l4,
	// leg2_r4...: a step plants alternating tripods.
	for (int32 Pair = 1; Pair < 9; ++Pair)
	{
		const bool bSide = (Pair & 1) ? bLeft : !bLeft;
		PlantStep(Unit, FString::Printf(TEXT("leg%d_%c%d"), Pair, bSide ? TEXT('l') : TEXT('r'), Leg), bSide, S);
	}
}

UDecalComponent* AEIGroundMarks::AddContactShadow(const EIUnitView::Presentation& Unit)
{
	if (!BlobMaterial)
	{
		UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(DecalPath);
		if (!Base)
		{
			return nullptr;
		}
		// The radial gradient (1 -> 0.55 at 45 % -> 0) in black.
		constexpr int32 N = 64;
		BlobTexture = UTexture2D::CreateTransient(N, N, PF_B8G8R8A8);
		BlobTexture->SRGB = false;
		FTexture2DMipMap& Mip = BlobTexture->GetPlatformData()->Mips[0];
		FColor* Px = static_cast<FColor*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
		for (int32 Y = 0; Y < N; ++Y)
		{
			for (int32 X = 0; X < N; ++X)
			{
				const float D = FVector2f((X + 0.5f) / N - 0.5f, (Y + 0.5f) / N - 0.5f).Size() * 2.0f;
				Px[Y * N + X] = FColor(0, 0, 0, uint8(FMath::RoundToInt(ei::gfx::contactFalloff(D) * 255.0f)));
			}
		}
		Mip.BulkData.Unlock();
		BlobTexture->UpdateResource();
		BlobMaterial = UMaterialInstanceDynamic::Create(Base, this);
		BlobMaterial->SetTextureParameterValue(TEXT("Tex"), BlobTexture);
		BlobMaterial->SetVectorParameterValue(TEXT("Cell"), FLinearColor(0.0f, 0.0f, 1.0f, 1.0f));
		BlobMaterial->SetScalarParameterValue(TEXT("Opacity"), ei::gfx::ContactAlpha);
	}
	const float Size = ei::gfx::contactSize(Unit.Radius / 100.0f) * 100.0f;
	UDecalComponent* D = NewObject<UDecalComponent>(Unit.Actor);
	D->SetDecalMaterial(BlobMaterial);
	D->SetupAttachment(Unit.Actor->GetRootComponent());
	D->DecalSize = FVector(100.0f, Size * 0.5f, Size * 0.5f);
	D->SetRelativeLocation(Unit.Actor->GetActorTransform().InverseTransformPosition(Unit.Feet));
	D->SetRelativeRotation(FRotator(-90.0f, 0.0f, 0.0f));
	D->SetFadeScreenSize(0.002f);
	D->RegisterComponent();
	++ContactShadows;
    return D;
}

void AEIGroundMarks::RefreshMarkVisibility()
{
	// Either seat's pools (a guest's replica pools, the host's own) and the splashes follow Show blood: they are kept
	// while it is off. AUD-0f2e908: the splashes and prints stayed shown after their option was turned off.
	const auto Apply = [](const TArray<FMark>& List, bool bShow)
	{
		for (const FMark& M : List)
		{
			const bool bShown = bShow && !M.bHiddenPrint;  // a hidden print waits for the party's sight (PAR-719e62a)
			if (M.Decal && M.Decal->IsVisible() != bShown) M.Decal->SetVisibility(bShown);
		}
	};
	if (!Blood.IsEmpty() || !ReplicaPools.IsEmpty())
	{
		const bool bBlood = EIOptions::Get("marks") != 0;
		Apply(Blood, bBlood);
		Apply(ReplicaPools, bBlood);
	}
	if (!Foot.IsEmpty()) Apply(Foot, EIOptions::Get("footprints") != 0);
}

void AEIGroundMarks::RefreshGraphics()
{
 RefreshMarkVisibility();
 const bool Allowed=EIGraphicsSettings::AllowContactShadows(GetWorld())&&EIArenaHooks::IsArena(this);
 for(auto& Entry:StepStates)if(auto* Blob=Entry.Value.ContactBlob.Get())if(Blob->IsVisible()!=Allowed)Blob->SetVisibility(Allowed);
}
int32 AEIGroundMarks::ContactShadowCount(bool VisibleOnly) const
{
 int32 Count=0;
 for(const auto& Entry:StepStates)if(const auto* Blob=Entry.Value.ContactBlob.Get())if(!VisibleOnly || (Blob->IsVisible() && !Blob->bHiddenInGame && Blob->GetOwner() && !Blob->GetOwner()->IsHidden()))++Count;
 return Count;
}

int32 AEIGroundMarks::VisibleSurfaceMarkCount() const
{
 int32 Count=0;
 for(const auto* Collection:{&Blood,&Foot,&Fire,&ReplicaPools})for(const auto& Mark:*Collection)if(Mark.Decal && Mark.Decal->IsVisible() && !Mark.Decal->bHiddenInGame)++Count;
 return Count;
}

namespace
{
struct FEIBoardUnits
{
	TWeakObjectPtr<UWorld> World;
	uint64 Frame = TNumericLimits<uint64>::Max();
	TMap<const AEIMapActor*, TArray<TWeakObjectPtr<AActor>>> ByBoard;
};
FEIBoardUnits& BoardUnits()
{
	static FEIBoardUnits Units;
	return Units;
}
}  // namespace

int32 AEIGroundMarks::BoardSortReads = 0;

void AEIGroundMarks::ForEachOnBoard(UWorld& World, uint64 Frame, const AEIMapActor* Board,
	TFunctionRef<const AEIMapActor*(const EIUnitView::Presentation&)> BoardOf,
	TFunctionRef<void(const EIUnitView::Presentation&)> Visit)
{
	FEIBoardUnits& Units = BoardUnits();
	if (Units.World.Get() != &World || Units.Frame != Frame)
	{
		Units.World = &World;
		Units.Frame = Frame;
		Units.ByBoard.Reset();
		EIUnitView::ForEachPresentation(World, [&Units, &BoardOf](const EIUnitView::Presentation& U)
		{
			++BoardSortReads;
			Units.ByBoard.FindOrAdd(BoardOf(U)).Add(U.Actor);
		});
	}
	const TArray<TWeakObjectPtr<AActor>>* Own = Units.ByBoard.Find(Board);
	if (!Own) return;
	EIUnitView::Presentation U;
	for (const TWeakObjectPtr<AActor>& Actor : *Own)
		if (EIUnitView::ReadPresentation(Actor.Get(), U)) Visit(U);  // read again: the frame's own pose
}

void AEIGroundMarks::ScanSteps()
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen())
	{
		return;
	}
    // Godot's zones and menu show no blob on the land, option on or off (bz18h at dusk: under the feet 112 58 26 either way),
    // where a black 0.55 stood under every figure here. The arena draws its own (arena_pve_field.gd).
    const bool ContactAllowed=EIGraphicsSettings::AllowContactShadows(GetWorld())&&EIArenaHooks::IsArena(this);
	TArray<FEye> Eyes;
	SeatEyes(Eyes);
	const auto Visit = [this, Data, ContactAllowed, &Eyes](const EIUnitView::Presentation& U)
	{
		// A hidden actor leaves no steps or blob on either seat; a fogged one keeps walking under the fog, and its steps
		// are scanned for the hidden prints (CL-660: FogFadeStep hides a faded body, so before, only its fade made any).
		if (U.Actor->IsHidden() && !U.FogHidden)
		{
			if (FStep* Old = StepStates.Find(U.Actor))
			{
				ClearDeformContacts(U.Actor, *Old);
				if (auto* Blob = Old->ContactBlob.Get()) Blob->SetVisibility(false);
			}
			return;
		}
		FStep& S = StepStates.FindOrAdd(U.Actor);
		S.UnitId = U.Actor->GetUniqueID();
        if(ContactAllowed && !S.ContactBlob.IsValid())S.ContactBlob=AddContactShadow(U);
        if(auto* Blob=S.ContactBlob.Get())if(Blob->IsVisible()!=ContactAllowed)Blob->SetVisibility(ContactAllowed);
		if (!U.Alive || !U.Figure)
		{
			// A dead unit's feet leave the snow (AUD-8785dda: their walker entries stayed).
			ClearDeformContacts(U.Actor, S);
			return;
		}
		FString Clip = U.Figure->CurrentClip();
		float Cur = U.Figure->ClipFrame();
		bool bReverse = false;
		const bool bDirectStride = U.Figure->DirectStepClock(Clip, Cur, bReverse);
		const bool bClipChanged = Clip != S.Clip;
		if (bClipChanged || bDirectStride != S.bDirectStride)
		{
			// Switching between clocks can jump to an unrelated phase. A new clip is scanned from where it started:
			// a gait change keeps the cycle's phase and a replica resumes mid-clip, and from 0 their first scan
			// crossed steps that never played (GitHub #240: extra prints at every walk/run switch in a turn).
			S.Frame = bDirectStride || !bClipChanged ? Cur : U.Figure->ClipStartFrame();
			S.Clip = Clip;
			S.bDirectStride = bDirectStride;
			if (bClipChanged && !bDirectStride)
			{
				++ClipSwitches;
				PhaseKeptSwitches += U.Figure->ClipStartFrame() > 0.0f ? 1 : 0;
				S.bJustSwitched = true;
			}
		}
		const float Prev = S.Frame;
		if (Cur == Prev || Clip.IsEmpty())
		{
			return;
		}
		S.Frame = Cur;
		const bool bAfterSwitch = S.bJustSwitched;
		S.bJustSwitched = false;
		// _step_frames: no prints while hidden or crawling, none from a
		// clip-flags record (action 2: its frame is the step shake). The
		// remake's unit is visible only in the party's sight (UnitFog) and
		// steps off-screen poses rarely; here a unit the renderer has not
		// drawn lately leaves none, so the wildlife across the map does not
		// push the prints in view out of the cap.
		const ei::anim::AdbClip* Rec = Data->AdbRecord(U.Figure->Template(), Clip);
		// PAR-719e62a: a walker the client knows (within an eye's relevance radius) leaves prints; an unseen one's are
		// hidden until the party's sight reaches them (ei::marks::stepPrint). Crawling leaves none (as before).
		bool bRelevant = false;
		for (const FEye& E : Eyes)
		{
			const float DX = float(U.Feet.X / 100.0) - E.X, DY = float(-U.Feet.Y / 100.0) - E.Y;
			bRelevant |= FMath::Sqrt(DX * DX + DY * DY) <= ei::fog::relevance(E.Range);
		}
		// A body hidden in the fog is scanned only within a relevance radius, for its hidden prints (CL-660).
		if (U.FogHidden && !bRelevant)
		{
			ClearDeformContacts(U.Actor, S);
			return;
		}
		// _step_shake at a clip-flags record's frame, before the print tests.
		if (Rec && Rec->action() == 2)
		{
			ClipFlagsShake(U, Rec->hitFrame, Prev, Cur);
			return;
		}
		const ei::marks::StepPrint Print = U.Stance == 2 ? ei::marks::StepPrint::None
			: ei::marks::stepPrint(U.Visible, U.Actor->WasRecentlyRendered(0.25f), bRelevant, !Eyes.IsEmpty());
		if (Print == ei::marks::StepPrint::None)
		{
			ClearDeformContacts(U.Actor, S);
			++Unseen;
			return;
		}
		bPlantHidden = Print == ei::marks::StepPrint::Hidden;
		PlantScale = U.Conspicuity;  // the walker's visibility, a unit's and a replica's by one rule (CL-660)
		if (!Rec)
		{
			ClearDeformContacts(U.Actor, S);
			return;
		}
		if (S.FootTemplate != U.Figure->Template())
		{
			ClearDeformContacts(U.Actor, S);
			S.FootTemplate = U.Figure->Template();
			S.FootParts.Reset();
			S.LastPlant.Reset();
		}
		const bool bWalking = ei::marks::walkingStep(Rec->action(), U.Moving);
		if (bWalking)
		{
			// An unseen walker's snow keeps no trace in sight (CL-660: a fog-hidden body is now scanned).
			if (bPlantHidden) ClearDeformContacts(U.Actor, S);
			else DeformFeet(U, S);
		}
		else
		{
			ClearDeformContacts(U.Actor, S);
		}
		const int32 Index = ei::marks::stepCrossed(Rec->steps, Prev, Cur, bReverse);
		if (Index >= 0)
		{
			++StepClips.FindOrAdd(U.Figure->Template() + TEXT("/") + Clip);
			// A step at a frame before the clip started never played (the scan used to start a new clip at 0).
			const float Start = U.Figure->ClipStartFrame(), StepFrame = float(Rec->steps[size_t(Index)] - 1);
			SwitchSteps += bAfterSwitch ? 1 : 0;
			UnplayedSteps += bAfterSwitch && Cur >= Start && StepFrame < Start ? 1 : 0;
			StepShake(U);
			if (bWalking) Step(U, Index, S);
		}
	};
	if (EIArenaHooks::IsArena(this))
	{
		// Each board's marks visit their own board's units, sorted once a frame for all of them.
		ForEachOnBoard(*GetWorld(), GFrameCounter, Map.Get(), [](const EIUnitView::Presentation& U) -> const AEIMapActor*
		{
			const auto* Native = Cast<AEIUnit>(U.Actor);
			return Native ? EIArenaHooks::MapFor(Native) : EIArenaHooks::MapAt(U.Actor, float(U.Feet.X/100), float(-U.Feet.Y/100));
		}, Visit);
	}
	else
	{
		EIUnitView::ForEachPresentation(*GetWorld(), Visit);
	}
}

void AEIGroundMarks::ClipFlagsShake(const EIUnitView::Presentation& Unit, int32 HitFrame, float Prev, float Cur)
{
	if (HitFrame >= 0 && ei::marks::passed(Prev, Cur, float(HitFrame)) && !UEIBriefingSubsystem::IsVillage(this))
	{
		StepShake(Unit);
	}
}

void AEIGroundMarks::StepShake(const EIUnitView::Presentation& Unit)
{
	// _step_shake: a prototype with detonation > 0 shakes the camera at each
	// step: (unit position, 5, detonation, 0.25).
	if (Unit.Ground.detonation > 0.0f)
	{
		const FVector P = Unit.Feet;
		StepShakes += UEICameraShakeModifier::ShakeAt(this, float(P.X / 100.0), float(-P.Y / 100.0), 5.0f, Unit.Ground.detonation, 0.25f) ? 1 : 0;
	}
}

void AEIGroundMarks::AddScorch(float X, float Y, float A, float B, float Angle, float Strength)
{
	const int32 Ground = MarkGroundAt(X, Y);
	if (Ground < 0 || Ground >= int32(FireRows.size()))
	{
		return;
	}
	// CL-551: the cell from the blast's place (ei::burn::scorchCell), the same on every seat; it was this seat's draw.
	const int32 R = ei::burn::scorchCell(X, Y);
	FMark Mark;
	if (!ei::marks::scorch(FireRows[size_t(Ground)], X, Y, A, B, Angle, Strength, R, Mark.Mark))
	{
		return;
	}
	if (!FireTexture)
	{
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		FireTexture = Data && Data->IsOpen() ? EIUnreal::MakeTexture(Data->Game().loadImage("fireprints"), true, true) : nullptr;
	}
	const std::array<float, 4> Cell = ei::marks::scorchCell(R);
	if (MakeDecal(Mark, FireTexture, FLinearColor(Cell[0], Cell[1], Cell[2], Cell[3])))
	{
		Fire.Add(Mark);
		++Scorches;
		while (Fire.Num() > ei::marks::MaxFire)
		{
			Fire[0].Decal->DestroyComponent();
			Fire.RemoveAt(0);
		}
	}
}

void AEIGroundMarks::Place(FMark& M)
{
	const ei::marks::Mark& K = M.Mark;
	const AEIMapActor* OnMap = Map.Get();
	// CL-529: on the authored floor over the land (ground_marks.gd _place: world.ground_at, terrain then BASE planes);
	// the floors take the decal (AEIMapActor), so a mark on a bridge lies on its deck, not on the land under it.
	const float Ground = OnMap ? OnMap->StandableHeightAtEI(K.x, K.y) : 0.0f;
	// AUD-4453371: a mark that has not moved, turned, grown or changed its ground keeps its decal as it is; only its
	// opacity follows its age. Before, every mark's render state was rebuilt on every logic tick.
	const float Key[6] = {K.x, K.y, Ground, K.angle, K.a, K.b};
	if (FMemory::Memcmp(Key, M.Placed, sizeof(Key)) != 0)
	{
		FMemory::Memcpy(M.Placed, Key, sizeof(Key));
		++DecalPlacements;
		// The decal projects along its X axis (pitch -90: straight down). DeferredDecal.usf maps UV = (local Z, local Y) *
		// 0.5 + 0.5, so the cell's top edge (V = 0) is the decal's local -Y and its right edge local +Z. GitHub #242: the
		// cell top (a print's toe) lies along (sin, -cos)(angle) in EI, its right along -(cos, sin)(angle): yaw 180 - angle.
		// Yaw -angle laid every cell turned by a half turn (the toe backwards).
		M.Decal->SetWorldLocationAndRotation(FVector(K.x * 100.0f, -K.y * 100.0f, Ground * 100.0f),
			FRotator(-90.0f, 180.0f - FMath::RadiansToDegrees(K.angle), 0.0f));
		M.Decal->DecalSize = FVector(DepthCm, FMath::Max(K.b, 0.01f) * 100.0f, FMath::Max(K.a, 0.01f) * 100.0f);
		M.Decal->MarkRenderStateDirty();
	}
	const float Opacity = ei::marks::opacity(K);
	if (Opacity != M.Shown)
	{
		M.Shown = Opacity;
		M.Material->SetScalarParameterValue(TEXT("Opacity"), Opacity);
	}
}

void AEIGroundMarks::Hit(AEIUnit* Unit, int32 Part, float LostFraction)
{
	if (!EIArenaHooks::MarkLocal(Unit)) return;  // an online autochess guest shows the host's mark instead
	EIArenaHooks::Mark(Unit, 1, Part, LostFraction);
	if (Unit)
	{
		HitPart(Unit->Figure, Unit->Stats.BloodType, Part, LostFraction, Unit->BodyRadius() / 100.0f);  // the view's radius, a guest's too
	}
}

void AEIGroundMarks::HitPart(const UEIFigureComponent* Figure, int32 Type, int32 Part, float LostFraction, float CapsuleRadiusM)
{
	// Option marks ("Show blood"): off, no blood marks (GroundMarks.add_blood).
	if (!Figure || LostFraction <= 0.0001f || Type < 1 || Type > 4 || EIOptions::Get("marks") == 0)
	{
		return;
	}
	FVector At;
	FVector2D Ext;
	float Radius = 0.0f;
	if (!Figure->PartPoint(HitParts[FMath::Clamp(Part, 0, 5)], At, Radius, &Ext))
	{
		return;
	}
	const float R = ei::marks::hitRadius(float(Ext.X), float(Ext.Y));
	const float X = float(At.X / 100.0) + ei::marks::hitJitter(CapsuleRadiusM, MarkRandom());
	const float Y = float(-At.Y / 100.0) + ei::marks::hitJitter(CapsuleRadiusM, MarkRandom());
	if (AddBlood(X, Y, R, R * 3.0f, int32(MarkRandom() % 2u) | ((Type - 1) << 16), true))
	{
		++Splatters;
	}
}

void AEIGroundMarks::Pool(AEIUnit* Unit)
{
	if (!EIArenaHooks::MarkLocal(Unit)) return;
	EIArenaHooks::Mark(Unit, 2, 0, 0.0f);
	const int32 Type = Unit ? Unit->Stats.BloodType : 0;
	// The recipe is made whatever Show blood says (corpse_pools.gd); the option only hides its mark, so a save made
	// while blood is off keeps the pool and turning it on shows it (AUD-a7b5c32: no pool was made at all).
	if (!Unit || Type < 1 || Type > 4)
	{
		return;
	}
	FVector At;
	FVector2D Ext;
	float R;
	if (Unit->PartPoint(TEXT("bd"), At, &Ext))
	{
		R = float(Ext.X + Ext.Y) * 0.5f;
	}
	else
	{
		At = Unit->GetActorLocation();
		R = Unit->GetCapsuleComponent()->GetScaledCapsuleRadius() / 100.0f * 0.75f;
	}
	// pool_record: the recipe a save keeps; the mark is rebuilt from it.
	const float X = float(At.X / 100.0), Y = float(-At.Y / 100.0);
	const int32 Ground = MarkGroundAt(X, Y);
	if (Ground < 0 || Ground >= int32(BloodRows.size()) || !BloodRows[size_t(Ground)].valid())
	{
		return;
	}
	const int32 Code = int32(MarkRandom() % 2u + 2u) | ((Type - 1) << 16);
	if (AddPool(ei::marks::poolRecord(BloodRows[size_t(Ground)], X, Y, R, Code, MarkRandom(), MarkRandom())))
	{
		++Pools;
	}
}

void AEIGroundMarks::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	TrackClock += DeltaSeconds;
	if (TrackTexture)
	{
		const APlayerController* PC = GetWorld()->GetFirstPlayerController();
		const APawn* Focus = PC ? PC->GetPawn() : nullptr;
		if (Focus)
		{
			RecentreTrack(Focus->GetActorLocation());
		}
		if (AEIMapActor* M = Map.Get())
		{
			if (UMaterialInstanceDynamic* Land = M->GetTerrainMaterial())
			{
				Land->SetScalarParameterValue(TEXT("SnowTrackNow"), TrackClock);
			}
		}
	}
	// The step frames follow the drawn pose, every frame; the party's sight shows the hidden prints it reaches.
	ScanSteps();
	if (!Foot.IsEmpty())
	{
		TArray<FEye> Eyes;
		SeatEyes(Eyes);
		RevealPrints(Eyes);
	}
	RefreshMarkVisibility();
	Accumulator += DeltaSeconds;
	int32 N = 0;
	while (Accumulator >= TickSeconds && N < 8)
	{
		Accumulator -= TickSeconds;
		++N;
		for (TArray<FMark>* List : {&Blood, &Foot, &Fire, &ReplicaPools})
		{
			for (int32 I = 0; I < List->Num();)
			{
				FMark& M = (*List)[I];
				if (ei::marks::update(M.Mark) <= 0)
				{
					if (M.bPool && List == &Blood) ++PoolRevision;
					M.Decal->DestroyComponent();
					List->RemoveAt(I);
					++Expired;
					continue;
				}
				Place(M);
				++I;
			}
		}
		if (++SweepTicks >= 40)
		{
			SweepTicks = 0;
			SweepStepStates();
		}
	}
	if (Accumulator >= TickSeconds)
	{
		Accumulator = FMath::Fmod(Accumulator, TickSeconds);
	}
}
