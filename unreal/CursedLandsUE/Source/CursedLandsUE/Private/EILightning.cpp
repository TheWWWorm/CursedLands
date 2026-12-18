#include "EILightning.h"
#include "EIMods.h"
#include "EIUnitView.h"
#include "EIArenaHooks.h"

#include "Camera/PlayerCameraManager.h"
#include "EIGameData.h"
#include "EIUnitFog.h"
#include "EIUnrealConvert.h"
#include "EIViewTangents.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "ProceduralMeshComponent.h"

namespace
{
const TCHAR* LightningPath = TEXT("/Game/EI/M_EILightning.M_EILightning");
}  // namespace

AEILightning::AEILightning()
	: Stream(0x55aa1234)
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;  // after the camera has moved
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

AEILightning* AEILightning::Get(UWorld* World)
{
	if (!World)
	{
		return nullptr;
	}
	for (TActorIterator<AEILightning> It(World); It; ++It)
	{
		return *It;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEILightning* L = World->SpawnActor<AEILightning>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (!L)
	{
		return nullptr;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
	if (Data && Data->IsOpen())
	{
		// _load_tables: gfx.res lightning.dat, 32 x 400 float32 noise rows.
		const ei::GameData& G = Data->Game();
		if (const std::unique_ptr<ei::ResArchive> Gfx = ei::ResArchive::open(G.findFile("res/gfx.res")))
		{
			EIMods::Overlay("gfx.res", *Gfx);  // GH-308: a mod's lightning.dat
			const ei::Bytes Raw = Gfx->read(ei::lightning::TablesEntry);
			L->Tables = ei::lightning::decodeTables(Raw);
			L->bTables = !Raw.empty();
		}
		UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(LightningPath);
		// Sections 0 / 1: the strips; 2 / 3: the end glows (smtglight / demonlight).
		for (int32 K = 0; K < 4; ++K)
		{
			const bool bDemon = (K & 1) != 0;
			UMaterialInstanceDynamic* M = Base ? UMaterialInstanceDynamic::Create(Base, L) : nullptr;
			const char* Name = K < 2 ? ei::lightning::stripTexture(bDemon) : ei::lightning::glowTexture(bDemon);
			if (UTexture2D* Tex = EIUnreal::MakeTexture(G.loadImage(Name), true, true))
			{
				if (M)
				{
					M->SetTextureParameterValue(TEXT("Tex"), Tex);
				}
				L->Textures.Add(Tex);
			}
			L->Materials.Add(M);
		}
	}
	L->Mesh = NewObject<UProceduralMeshComponent>(L);
	L->Mesh->SetupAttachment(L->RootComponent);
	L->Mesh->SetCastShadow(false);
	L->Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	L->Mesh->bReceivesDecals = false;
	L->Mesh->RegisterComponent();
	return L;
}

int32 AEILightning::Add(const ei::Vec3& A, const ei::Vec3& B, double Param, float Secs, bool bDemon, bool bSpell)
{
	if (!EIArenaHooks::BoltLocal(this, A))
	{
		return 0;  // an online autochess guest shows the host's bolt instead
	}
	ei::lightning::Lightning L = ei::lightning::create(A, B, Param, [this] { return Stream.GetUnsignedInt(); }, WorldTick, Secs);
	L.demon = bDemon;
	Bolts.Add(NextId, MoveTemp(L));
	if (bSpell) SpellBolts.Add(NextId);
	++Created;
	EIArenaHooks::BoltAdded(this, NextId, A, B, Param, Secs, bDemon);
	return NextId++;
}

void AEILightning::SetCastBolt(int32 Handle, int32 Id)
{
	int32 Old;
	if (CastBolts.RemoveAndCopyValue(Handle, Old)) Remove(Old);
	if (Id && Has(Id)) CastBolts.Add(Handle, Id);
}

void AEILightning::Remove(int32 Id)
{
	SpellBolts.Remove(Id);
	Follows.Remove(Id);
	if (Bolts.Remove(Id)) EIArenaHooks::BoltRemoved(this, Id);
}

bool AEILightning::FogHides(int32 Id) const
{
	const ei::lightning::Lightning* L = SpellBolts.Contains(Id) ? Bolts.Find(Id) : nullptr;
	if (!L) return false;
	const UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(this);
	const ei::Vec3 Mid{(L->a.x + L->b.x) * 0.5f, (L->a.y + L->b.y) * 0.5f, (L->a.z + L->b.z) * 0.5f};
	return Fog && !Fog->PointSeen(EIUnreal::PosD(Mid));
}

void AEILightning::Follow(int32 Id, const AActor* From, const AActor* To)
{
	if (Bolts.Contains(Id) && (From || To)) Follows.Add(Id, {From, To});
}

void AEILightning::TickBolts()
{
	++WorldTick;
	for (auto It = Bolts.CreateIterator(); It; ++It)
	{
		if (ei::lightning::removable(It.Value(), WorldTick))
		{
			SpellBolts.Remove(It.Key());
			Follows.Remove(It.Key());
			It.RemoveCurrent();
			continue;
		}
		if (const FFollow* F = Follows.Find(It.Key()))
		{
			FVector P;
			if (const AActor* From = F->From.Get(); From && EIUnitView::CastPoint(From, P)) It.Value().a = EIUnreal::ToEI(P);
			if (const AActor* To = F->To.Get(); To && EIUnitView::BonePoint(To, 0, P)) It.Value().b = EIUnreal::ToEI(P);
		}
		ei::lightning::updateTick(It.Value(), [this] { return Stream.GetUnsignedInt(); });
	}
}

void AEILightning::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Accumulator += DeltaSeconds;
	int32 N = 0;
	while (Accumulator >= TickSeconds && N < 8)
	{
		Accumulator -= TickSeconds;
		++N;
		TickBolts();
	}
	if (Accumulator >= TickSeconds)
	{
		Accumulator = FMath::Fmod(Accumulator, TickSeconds);
	}
	Draw(Accumulator / TickSeconds);
	// Every bolt has had its frame (Draw leaves out fogged bolts and draws nothing without a camera: those still
	// count, so that no bolt outlives its time).
	for (auto& B : Bolts) B.Value.shown = true;
}

void AEILightning::RibbonEdges(const FVector& Eye, const FRotator& Rotation, double TanX, double TanY, const FVector2D& Viewport,
	const TArray<FVector>& Points, double Width, TArray<FVector>& OutEdges, bool bOrtho)
{
	const int32 Count = Points.Num();
	OutEdges.Reset(Count * 2);
	const FVector Forward = Rotation.Vector(), Right = Rotation.RotateVector(FVector::RightVector), Up = Rotation.RotateVector(FVector::UpVector);
	const double HalfW = Viewport.X * 0.5, HalfH = Viewport.Y * 0.5;
	const auto WorldSide = [&](int32 I) {
		return FVector::CrossProduct(Points[FMath::Min(I + 1, Count - 1)] - Points[FMath::Max(I - 1, 0)], Eye - Points[I]).GetSafeNormal();
	};
	std::vector<ei::lightning::ScreenPoint> Screen;
	Screen.reserve(size_t(Count));
	bool bFront = TanX > 0.0 && TanY > 0.0 && HalfW > 0.0 && HalfH > 0.0;
	for (int32 I = 0; I < Count && bFront; ++I)
	{
		const FVector D = Points[I] - Eye;
		const double Depth = FVector::DotProduct(D, Forward);  // cm
		if (Depth < 1.0)
		{
			bFront = false;
			break;
		}
		// An orthographic view's extents do not grow with the depth (CL-550).
		const double Spread = bOrtho ? 1.0 : Depth;
		const double X = HalfW * (1.0 + FVector::DotProduct(D, Right) / (Spread * TanX));
		const double Y = HalfH * (1.0 - FVector::DotProduct(D, Up) / (Spread * TanY));
		Screen.push_back({float(X), float(Y), float(Depth), float(ei::lightning::rhw(Depth / EIUnreal::Scale))});
	}
	if (!bFront)
	{
		// The strip's fixed pixel width as world units (the view depth cancels). An orthographic view's TanX is its half
		// width in cm: the pixel width of a strip 1 m deep.
		const double Half = bOrtho ? ei::lightning::halfWidthPixels(Width, 1.0) * 2.0 * TanX / Viewport.X
			: ei::lightning::halfWidthWorld(Width, TanX, Viewport.X) * EIUnreal::Scale;
		for (int32 I = 0; I < Count; ++I)
		{
			const FVector Side = WorldSide(I) * Half;
			OutEdges.Add(Points[I] - Side);
			OutEdges.Add(Points[I] + Side);
		}
		return;
	}
	const std::vector<ei::lightning::ScreenPoint> Strip = ei::lightning::projectedStrip(Screen, Width);
	const auto Lift = [&](const ei::lightning::ScreenPoint& P, double Depth) {
		const double Spread = bOrtho ? 1.0 : Depth;
		return Eye + Forward * Depth + Right * ((double(P.x) / HalfW - 1.0) * TanX * Spread) + Up * ((1.0 - double(P.y) / HalfH) * TanY * Spread);
	};
	for (int32 I = 0; I < Count; ++I)
	{
		const double Depth = Screen[size_t(I)].z;
		const FVector A = Lift(Strip[size_t(I) * 2], Depth), B = Lift(Strip[size_t(I) * 2 + 1], Depth);
		// The world-space side's order, which the triangle list's winding was made for.
		const bool bSwap = FVector::DotProduct(A - B, WorldSide(I)) > 0.0;
		OutEdges.Add(bSwap ? B : A);
		OutEdges.Add(bSwap ? A : B);
	}
}

void AEILightning::Draw(float Frac)
{
	if (!Mesh)
	{
		return;
	}
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager.Get() : nullptr;
	if (!bMeshEmpty)
	{
		Mesh->ClearAllMeshSections();
		bMeshEmpty = true;
		++MeshClears;
	}
	if (Bolts.IsEmpty() || !Cam || !bTables)
	{
		return;
	}
	FVector2D Viewport(1280.0, 720.0);
	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->GetViewportSize(Viewport);
	}
	// The tangents the renderer projects with (AUD-ff2106b), for the ribbons' pixel width.
	double TanX = 1.0, TanY = 1.0;
	EIViewTangents::ForPlayer(PC, Cam->GetCameraCacheView(), TanX, TanY);
	const bool bOrtho = Cam->GetCameraCacheView().ProjectionMode == ECameraProjectionMode::Orthographic;
	const FVector Eye = Cam->GetCameraLocation();
	const FRotator EyeRotation = Cam->GetCameraRotation();
	TArray<FVector> Points, Edges;
	struct FSection
	{
		TArray<FVector> Positions, Normals;
		TArray<FVector2D> UV;
		TArray<FLinearColor> Colours;
		TArray<int32> Triangles;
	};
	FSection Sections[4];
	const FVector Right = Cam->GetCameraRotation().RotateVector(FVector::RightVector);
	const FVector Up = Cam->GetCameraRotation().RotateVector(FVector::UpVector);
	const ei::Vec3 EyeEI{float(Eye.X / EIUnreal::Scale), float(-Eye.Y / EIUnreal::Scale), float(Eye.Z / EIUnreal::Scale)};
	int32 Ribbons = 0, Glows = 0;
	for (const TPair<int32, ei::lightning::Lightning>& P : Bolts)
	{
		FSection& S = Sections[P.Value.demon ? 1 : 0];
		// The ribbons still draw their random numbers, so a hidden bolt leaves the others' shapes as they were.
		const bool bFogged = FogHides(P.Key);
		FogHidden += bFogged;
		for (const ei::lightning::Ribbon& R : ei::lightning::ribbons(P.Value, Frac, Tables, [this] { return Stream.GetUnsignedInt(); }))
		{
			const int32 Count = int32(R.points.size());
			if (Count < 2 || bFogged)
			{
				continue;
			}
			++Ribbons;
			Points.Reset(Count);
			for (int32 I = 0; I < Count; ++I) Points.Add(EIUnreal::PosD(R.points[I].position));
			RibbonEdges(Eye, EyeRotation, TanX, TanY, Viewport, Points, R.width, Edges, bOrtho);
			const int32 Base = S.Positions.Num();
			for (int32 I = 0; I < Count; ++I)
			{
				const FVector Normal = (Eye - Points[I]).GetSafeNormal();
				const FLinearColor C(1.0f, 1.0f, 1.0f, R.points[I].alpha);
				S.Positions.Add(Edges[I * 2]);
				S.Positions.Add(Edges[I * 2 + 1]);
				S.Normals.Add(Normal);
				S.Normals.Add(Normal);
				S.UV.Add(FVector2D(R.points[I].tu, R.tv0));
				S.UV.Add(FVector2D(R.points[I].tu, R.tv1));
				S.Colours.Add(C);
				S.Colours.Add(C);
				if (I > 0)
				{
					const int32 V = Base + I * 2;
					S.Triangles.Append({V - 2, V - 1, V, V, V - 1, V + 1});
				}
			}
		}
		// The end glows (param >= 0): eight camera-facing slices per end, stepping
		// towards the eye, cycling the 4 x 4 atlas two cells per slice.
		FSection& G = Sections[P.Value.demon ? 3 : 2];
		for (const ei::lightning::GlowSlice& Slice : ei::lightning::glows(P.Value, EyeEI, WorldTick))
		{
			if (bFogged) break;
			const FVector C = EIUnreal::PosD(Slice.centre);
			const FVector R = Right * (Slice.halfSize * EIUnreal::Scale), U = Up * (Slice.halfSize * EIUnreal::Scale);
			const FVector Normal = (Eye - C).GetSafeNormal();
			const FLinearColor Colour(1.0f, 1.0f, 1.0f, Slice.alpha);
			const int32 V = G.Positions.Num();
			G.Positions.Append({C - R + U, C + R + U, C - R - U, C + R - U});
			G.UV.Append({FVector2D(Slice.uv[0], Slice.uv[1]), FVector2D(Slice.uv[2], Slice.uv[1]),
				FVector2D(Slice.uv[0], Slice.uv[3]), FVector2D(Slice.uv[2], Slice.uv[3])});
			for (int32 K = 0; K < 4; ++K)
			{
				G.Normals.Add(Normal);
				G.Colours.Add(Colour);
			}
			G.Triangles.Append({V, V + 1, V + 2, V + 2, V + 1, V + 3});
			++Glows;
		}
	}
	for (int32 K = 0; K < 4; ++K)
	{
		if (!Sections[K].Triangles.IsEmpty())
		{
			Mesh->CreateMeshSection_LinearColor(K, Sections[K].Positions, Sections[K].Triangles, Sections[K].Normals, Sections[K].UV,
				Sections[K].Colours, TArray<FProcMeshTangent>(), false);
			bMeshEmpty = false;
			if (Materials.IsValidIndex(K) && Materials[K])
			{
				Mesh->SetMaterial(K, Materials[K]);
			}
		}
	}
	++FramesDrawn;
	MaxRibbons = FMath::Max(MaxRibbons, Ribbons);
	MaxGlows = FMath::Max(MaxGlows, Glows);
}
