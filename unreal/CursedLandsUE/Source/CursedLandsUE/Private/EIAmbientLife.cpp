#include "EIAmbientLife.h"
#include "EIUnitView.h"
#include "EICameraPawn.h"
#include "EIHUD.h"
#include "EIFormats_audio.h"
#include "EIGraphicsSettings.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "EIViewTangents.h"
#include "EICoopReplica.h"
#include "Components/StaticMeshComponent.h"
#include "EIDaylightSubsystem.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIRainSnow.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "ProceduralMeshComponent.h"
#include "EIFormats_ambient_mesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "TextureResource.h"

THIRD_PARTY_INCLUDES_START
#include "EIFormats_mist.h"
#include "EIFormats_water.h"
THIRD_PARTY_INCLUDES_END

#include <algorithm>
#include <cmath>

AEIAmbientLife::AEIAmbientLife()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

bool AEIAmbientLife::ParticlesWanted(const std::string& Context, bool bMaterial)
{
	return bMaterial && Context != "unknown" && !FParse::Param(FCommandLine::Get(), TEXT("EINoAmbientParticles")) && EIGraphicsSettings::On("gfx_ambient_particles");
}

bool AEIAmbientLife::WildlifeWanted(const std::string& Context)
{
	return Context != "unknown" && !FParse::Param(FCommandLine::Get(), TEXT("EINoAmbientWildlife")) && EIGraphicsSettings::On("gfx_ambient_wildlife");
}

void AEIAmbientLife::RefreshGraphics()
{
	if (!Map.IsValid())
	{
		return;
	}
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIAmbientParticles.M_EIAmbientParticles"));
	if (ParticlesWanted(ContextName, Base != nullptr) == bParticles && WildlifeWanted(ContextName) == bWildlife)
	{
		return;
	}
	Clear();
	Setup(Map.Get(), SetupMapName);
}

void AEIAmbientLife::Clear()
{
	// ambient_life.gd clear: the residents, flock, cooldowns, admitted particles and their mesh go.
	for (auto& [Id, C] : Shown)
	{
		TArray<USceneComponent*> Parts;
		C.Holder->GetChildrenComponents(true, Parts);
		for (USceneComponent* P : Parts)
		{
			P->DestroyComponent();
		}
		C.Holder->DestroyComponent();
	}
	Shown.Empty();
	Life.clear();
	Shoal.clear();
	if (FishComponent)
	{
		RemoveInstanceComponent(FishComponent);
		FishComponent->DestroyComponent();
	}
	FishComponent = nullptr;
	FishVertices = -1;
	FishShown = 0;
	LifeThreats.clear();
	Admission = ei::ambient::Admission();
	Probed.Empty();
	for (auto& [Kind, Spare] : Spares)
	{
		if (!IsValid(Spare)) continue;
		TArray<USceneComponent*> Parts;
		Spare->GetChildrenComponents(true, Parts);
		for (USceneComponent* P : Parts)
		{
			P->DestroyComponent();
		}
		Spare->DestroyComponent();
	}
	Spares.Empty();
	if (Component)
	{
		RemoveInstanceComponent(Component);
		Component->DestroyComponent();
	}
	Component = nullptr;
	Material = nullptr;
	ThreatTexture = nullptr;
	ShownThreats.Reset();
	ParticleBuffer.Reset();
	Land.reset();
	Surface.reset();
	bParticles = bWildlife = false;
	Particles = CellsBuilt = Threats = 0;
	std::fill(std::begin(Kinds), std::end(Kinds), 0);
}

void AEIAmbientLife::RefreshWater()
{
	const AEIMapActor* M = Map.Get();
	const ei::Terrain* T = M ? M->TerrainData() : nullptr;
	if (!T || !Land || T->water.empty())
	{
		return;
	}
	std::vector<float> Levels(64, 0.0f);
	for (int32 I = 0; I < 64; ++I) Levels[size_t(I)] = M->WaterOffset(I);
	Surface = std::make_unique<ei::falls::Surface>(*T, Lava, Levels);
	Admission.invalidate({0.0f, 0.0f}, {float(T->sectorsX * 32), float(T->sectorsY * 32)});
	++WaterRefreshes;
}

void AEIAmbientLife::Setup(AEIMapActor* InMap, const FString& MapName)
{
	Map = InMap;
	SetupMapName = MapName;
	const ei::Terrain* T = InMap ? InMap->TerrainData() : nullptr;
	const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this);
	// Cover.region (the zone's allod, Dead City, caves), then Habitats.region_of.
	BiomeName = D ? ei::mist::region(D->Zone.allod, TCHAR_TO_UTF8(*MapName), D->bCave) : std::string("unknown");
	ContextName = ei::ambient::regionOf(BiomeName);
	Biome = UTF8_TO_TCHAR(BiomeName.c_str());
	Context = UTF8_TO_TCHAR(ContextName.c_str());
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIAmbientParticles.M_EIAmbientParticles"));
	bParticles = ParticlesWanted(ContextName, Base != nullptr);
	bWildlife = WildlifeWanted(ContextName);
	if (!T || (!bParticles && !bWildlife))
	{
		SetActorTickEnabled(false);
		return;
	}
	SetActorTickEnabled(true);
	Seed = ei::wind::mapSeed(TCHAR_TO_UTF8(*MapName.ToLower()));
	Lava = ei::water::lavaMaterials(*T);
	Land = std::make_unique<ei::grass::Field>(*T);
	if (!T->water.empty())
	{
		// The levels now: a save restored at a scripted level is set up at that level (AUD-c55f68f).
		std::vector<float> Levels(64, 0.0f);
		for (int32 I = 0; I < 64; ++I) Levels[size_t(I)] = InMap->WaterOffset(I);
		Surface = std::make_unique<ei::falls::Surface>(*T, Lava, Levels);
	}
	if (!bParticles)
	{
		return;
	}
	InitializeParticles(Base);
}

void AEIAmbientLife::InitializeParticles(UMaterialInterface* Base)
{
	Material = UMaterialInstanceDynamic::Create(Base, this);
	ThreatTexture = UTexture2D::CreateTransient(ei::ambient::MaxThreats, 1, PF_A32B32G32R32F);
	ShownThreats.Reset();
	if (ThreatTexture)
	{
		ThreatTexture->SRGB = false;
		ThreatTexture->Filter = TF_Nearest;
		ThreatTexture->CompressionSettings = TC_HDR;
		ThreatTexture->UpdateResource();
		Material->SetTextureParameterValue(TEXT("Threats"), ThreatTexture);
	}
	Component = NewObject<UProceduralMeshComponent>(this);
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Component->SetCanEverAffectNavigation(false);
	Component->bUseAsyncCooking = false;
	Component->SetVisibleInRayTracing(true);
	Component->SetCastShadow(false);
	Component->bReceivesDecals = false;
	Component->SetupAttachment(RootComponent);
	Component->RegisterComponent();
	AddInstanceComponent(Component);
}

ei::ambient::Ground AEIAmbientLife::GroundAt(ei::Vec2 Q) const
{
	ei::ambient::Ground G;
	const ei::Terrain& T = Land->terrain();
	const int W = T.sectorsX * 32, H = T.sectorsY * 32;
	if (Q.x < 0.0f || Q.y < 0.0f || Q.x >= float(W) || Q.y >= float(H))
	{
		return G;
	}
	const ei::grass::Surface S = Land->sample(Q.x, Q.y);
	if (!S.valid)
	{
		return G;
	}
	const size_t At = size_t(int(Q.y)) * size_t(W) + size_t(int(Q.x));
	G.valid = true;
	G.height = S.height;
	G.normal = S.normal;
	G.type = At < T.ground.size() ? int(T.ground[At]) : 8;
	return G;
}

ei::ambient::Liquid AEIAmbientLife::LiquidAt(ei::Vec2 Q) const
{
	ei::ambient::Liquid L;
	const ei::Terrain& T = Land->terrain();
	const int W = T.sectorsX * 32, H = T.sectorsY * 32;
	if (!Surface || Q.x < 0.0f || Q.y < 0.0f || Q.x >= float(W) || Q.y >= float(H))
	{
		return L;
	}
	const ei::falls::SurfaceHit Hit = Surface->sample(Q);
	if (!Hit.valid)
	{
		return L;
	}
	const size_t At = size_t(int(Q.y)) * size_t(W) + size_t(int(Q.x));
	const ei::TerrainMaterial* Mat = Hit.material < int(T.materials.size()) ? &T.materials[size_t(Hit.material)] : nullptr;
	L.valid = true;
	L.height = Hit.height;
	L.type = Hit.lava || (Mat && Mat->selfIllum > 0.0f) ? 13 : At < T.liquidGround.size() ? int(T.liquidGround[At]) : 255;
	return L;
}

float AEIAmbientLife::WaterDepthAt(ei::Vec2 P) const
{
	// CL-546: water only (lava, type 13, holds no fish), and not the border sea under the map's edge fog.
	const ei::Terrain& T = Land->terrain();
	constexpr float Border = 24.0f;
	if (P.x < Border || P.y < Border || P.x > float(T.sectorsX * 32) - Border || P.y > float(T.sectorsY * 32) - Border) return 0.0f;
	const ei::ambient::Liquid L = LiquidAt(P);
	const ei::ambient::Ground G = GroundAt(P);
	return L.valid && G.valid && L.type != 13 ? L.height - G.height : 0.0f;
}

ei::ambient::Habitat AEIAmbientLife::HabitatAt(ei::Vec2 P, bool bScenery) const
{
	AEIMapActor* M = Map.Get();
	const ei::ambient::GroundAt Ground = [this](ei::Vec2 Q) { return GroundAt(Q); };
	const ei::ambient::LiquidAt Liquid = [this](ei::Vec2 Q) { return LiquidAt(Q); };
	// The floors overhead: the rain cover's highest solid scenery triangle
	// (the remake's add_surface floors are not kept by this port).
	const ei::ambient::FloorAt Floor = [M](ei::Vec2 Q) { return M ? M->CoverAt(Q.x, Q.y) : -INFINITY; };
	return ei::ambient::habitat(Ground, Liquid, Floor, M && bScenery ? &M->AmbientScenery : nullptr, P);
}

void AEIAmbientLife::Rebuild(const ei::Vec2& Centre)
{
	const ei::ambient::HabitatAt At = [this](ei::Vec2 P) { return HabitatAt(P, true); };
	const double Start = FPlatformTime::Seconds();
	if (!Admission.rebuild(Centre, Seed, ContextName, BiomeName, At))
	{
		return;
	}
	++Rebuilds;
	CellsBuilt = Admission.cellsBuilt;
	const std::vector<ei::ambient::Record>& Records = Admission.records();
	Particles = int32(Records.size());
	std::fill(std::begin(Kinds), std::end(Kinds), 0);
	float Scale = 1.0f;
	FParse::Value(FCommandLine::Get(), TEXT("EIAmbientScale="), Scale);
	for(const auto& R:Records)++Kinds[FMath::Clamp(R.kind,0,7)];
	ApplyParticleRecords(Records,Scale);
	BuildMs += (FPlatformTime::Seconds() - Start) * 1000.0;
}

struct FEIAmbientParticleBuffer {
 ei::ambient_mesh::Buffer Data;
 TArray<FVector> Positions,Normals;TArray<FVector2D> Corners,SeedKind,Size;
 TArray<FColor> Colours;TArray<FProcMeshTangent> Tangents;TArray<int32> Indices;
 FEIAmbientParticleBuffer(){
  constexpr int N=ei::ambient_mesh::Vertices;Positions.SetNum(N);Normals.Init(FVector::UpVector,N);Corners.SetNum(N);SeedKind.SetNum(N);Size.SetNum(N);Colours.Init(FColor::White,N);Tangents.Init(FProcMeshTangent(0,-1,0),N);
  Indices.Reserve(ei::ambient_mesh::DrawVertices);for(const auto I:Data.indices)Indices.Add(int32(I));
 }
 void Fill(const std::vector<ei::ambient::Record>& Records,float Scale){
  Data.fill(Records,Scale);FBox ActiveBounds(ForceInit);
  for(int I=0;I<ei::ambient_mesh::Vertices;++I){const auto& V=Data.vertices[std::size_t(I)];Positions[I]=FVector(EIUnreal::Pos(V.anchor));Corners[I]=FVector2D(V.corner.x,V.corner.y);SeedKind[I]=FVector2D(V.seedKind.x,V.seedKind.y);Size[I]=FVector2D(V.size.x,V.size.y);if(I<int(Data.active)*6)ActiveBounds+=Positions[I];}
  if(!ActiveBounds.IsValid)ActiveBounds=FBox(FVector::ZeroVector,FVector::ZeroVector);
  // These vertices are never indexed: preserve the original asymmetric WPO culling bounds.
  Positions[ei::ambient_mesh::DrawVertices]=ActiveBounds.Min-FVector(150,150,50);
  Positions[ei::ambient_mesh::DrawVertices+1]=ActiveBounds.Max+FVector(150,150,400);
 }
};

void AEIAmbientLife::ApplyParticleRecords(const std::vector<ei::ambient::Record>& Records,float Scale)
{
 if(!Component)return;
 if(!ParticleBuffer)ParticleBuffer=MakeShared<FEIAmbientParticleBuffer>();
 auto& B=*ParticleBuffer;B.Fill(Records,Scale);
 if(Component->GetNumSections()==0){Component->CreateMeshSection(0,B.Positions,B.Indices,B.Normals,B.Corners,B.SeedKind,B.Size,TArray<FVector2D>(),B.Colours,B.Tangents,false);Component->SetMaterial(0,Material);++ParticleGeometryCreates;}
 else{Component->UpdateMeshSection(0,B.Positions,B.Normals,B.Corners,B.SeedKind,B.Size,TArray<FVector2D>(),B.Colours,B.Tangents);++ParticleGeometryUpdates;}
 ParticleVerticesRequested+=ei::ambient_mesh::Vertices;
 Component->SetVisibility(B.Data.active>0);
}

void AEIAmbientLife::UpdateThreats(const ei::Vec2& Centre)
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager.Get() : nullptr;
	if (!Cam)
	{
		UpdateThreatsIn(Centre, nullptr, 1.0, 1.0);
		return;
	}
	const FMinimalViewInfo View = Cam->GetCameraCacheView();
	double TanX = 1.0, TanY = 1.0;
	EIViewTangents::ForPlayer(PC, View, TanX, TanY);
	UpdateThreatsIn(Centre, &View, TanX, TanY);
}

void AEIAmbientLife::UpdateThreatsIn(const ei::Vec2& Centre, const FMinimalViewInfo* View, double TanX, double TanY)
{
	// AmbientLife._threats: the nearest 16 shown units near the screen within 55 m, with
	// threat_radius by what they do. The particles keep 5 m from a fighting
	// unit and 1.1 m from others, 0.8 m up.
	// AUD-49cc5c0: a unit off this seat's view does not count (unit.near_screen: its box, a metre over its height,
	// meets the view), and only an attack, cast or hit clip is fighting (a stance cross or a script animation is not).
	struct FNear
	{
		FVector Point;
		float Radius, D2;
		uint32 Id;
	};
	TArray<FNear> Rows;
	// Every seat reads its shown units through one adapter (ONE-ambient): a unit and a guest's replica alike carry
	// their action clip, walking, stance and running clip.
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	EIUnitView::ForEachPresentation(*GetWorld(), [&](const EIUnitView::Presentation& P)
	{
		if (!P.Visible || !P.Alive || P.Actor->IsHidden())
		{
			return;
		}
		const FVector Feet = P.Feet;
		const float X = float(Feet.X / 100.0), Y = float(Feet.Y / 100.0);
		const float DX = X - Centre.x, DY = -Y - Centre.y;
		const float D2 = DX * DX + DY * DY;
		if (D2 > 55.0f * 55.0f)
		{
			return;
		}
		if (View && !EIViewTangents::NearView(*View, TanX, TanY, P.Centre(), P.Radius, P.HalfHeight))
		{
			return;
		}
		const ei::anim::AdbClip* Clip = Data && Data->IsOpen() && P.Figure ? Data->AdbRecord(P.Figure->Template(), P.Figure->CurrentClip()) : nullptr;
		const bool bRunning = Clip && int32(Clip->action()) == ei::unitsound::RUN;
		const bool bFighting = Clip && ei::ambient::fightingAct(int(Clip->action()));
		const float Radius = ei::ambient::threatRadius(bFighting, P.Moving, P.Stance != 0, bRunning);
		Rows.Add({FVector(X, Y, float(Feet.Z / 100.0)), Radius, D2, P.Actor->GetUniqueID()});
	});
	Rows.Sort([](const FNear& A, const FNear& B) { return A.D2 != B.D2 ? A.D2 < B.D2 : A.Id < B.Id; });
	Threats = FMath::Min(Rows.Num(), int32(ei::ambient::MaxThreats));
	LifeThreats.clear();
	for (int32 I = 0; I < Threats; ++I)
	{
		LifeThreats.push_back({{float(Rows[I].Point.X), -float(Rows[I].Point.Y)}, float(Rows[I].Point.Z), Rows[I].Radius});
	}
	if (!ThreatTexture || !Material)
	{
		return;
	}
	TArray<float> Next;
	Next.SetNumZeroed(4 * ei::ambient::MaxThreats);
	for (int32 I = 0; I < Threats; ++I)
	{
		Next[I * 4 + 0] = float(Rows[I].Point.X);
		Next[I * 4 + 1] = float(Rows[I].Point.Y);
		Next[I * 4 + 2] = float(Rows[I].Point.Z) + 0.8f;
		Next[I * 4 + 3] = Rows[I].Radius >= 9.0f ? 5.0f : 1.1f;
	}
	// AUD-989c4fa: a stationary scene keeps its rows; only a change is uploaded (the count with them).
	if (Next == ShownThreats)
	{
		return;
	}
	ShownThreats = Next;
	++ThreatUploads;
	float* Texels = static_cast<float*>(FMemory::Malloc(sizeof(float) * 4 * ei::ambient::MaxThreats));
	FMemory::Memcpy(Texels, Next.GetData(), sizeof(float) * 4 * ei::ambient::MaxThreats);
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, ei::ambient::MaxThreats, 1);
	ThreatTexture->UpdateTextureRegions(0, 1, Region, ei::ambient::MaxThreats * 16, 16, reinterpret_cast<uint8*>(Texels),
		[](uint8* Data, const FUpdateTextureRegion2D* Regions) { FMemory::Free(Data); delete Regions; });
	Material->SetScalarParameterValue(TEXT("ThreatCount"), float(Threats));
}

bool AEIAmbientLife::Available(const std::string& Kind)
{
	// AmbientLife._unavailable: a species whose figure does not build is not tried again.
	const FString Key = UTF8_TO_TCHAR(Kind.c_str());
	if (const bool* Known = Probed.Find(Key))
	{
		return *Known;
	}
	const ei::ambient::Spec* S = ei::ambient::spec(Kind);
	bool bOk = false;
	if (S)
	{
		UEIFigureComponent* Probe = NewObject<UEIFigureComponent>(this);
		Probe->SetupAttachment(RootComponent);
		Probe->RegisterComponent();
		++FigureBuilds;
		bOk = Probe->Setup(UTF8_TO_TCHAR(S->templ), UTF8_TO_TCHAR(S->texture), FVector::ZeroVector, {}) && Probe->Decorate(S->length, FLinearColor::White) > 0.0f;
		if (bOk)
		{
			// AUD-99a7031: kept, hidden, for the species' first resident, which built the same figure again. Hidden in
			// game, not by visibility: Setup and Decorate hide their own parts (the bounding boxes) by visibility.
			Probe->SetHiddenInGame(true, true);
			Spares.Add(Key, Probe);
		}
		else
		{
			TArray<USceneComponent*> Parts;
			Probe->GetChildrenComponents(true, Parts);
			for (USceneComponent* C : Parts)
			{
				C->DestroyComponent();
			}
			Probe->DestroyComponent();
		}
	}
	Probed.Add(Key, bOk);
	return bOk;
}

FVector AEIAmbientLife::CritterPoint(const ei::ambient::Resident& R) const
{
	// A bird in flight or a resident on a floor is off the land: DrawnGroundAtEI keeps its height.
	const AEIMapActor* M = Map.Get();
	const float Z = M ? M->DrawnGroundAtEI(R.point.x, R.point.y, R.point.z) : R.point.z;
	return FVector(R.point.x * 100.0, -R.point.y * 100.0, Z * 100.0);
}

void AEIAmbientLife::SyncCritters()
{
	TSet<int32> Alive;
	for (const ei::ambient::Resident* R : Life.all())
	{
		Alive.Add(R->id);
		FCritter* C = Shown.Find(R->id);
		if (!C)
		{
			const ei::ambient::Spec* S = ei::ambient::spec(R->kind);
			if (!S)
			{
				continue;
			}
			FCritter New;
			New.Holder = NewObject<USceneComponent>(this);
			New.Holder->SetupAttachment(RootComponent);
			New.Holder->RegisterComponent();
			AddInstanceComponent(New.Holder);
			TObjectPtr<UEIFigureComponent> Spare;
			if (Spares.RemoveAndCopyValue(UTF8_TO_TCHAR(R->kind.c_str()), Spare) && IsValid(Spare))
			{
				// The species' probe: the same template and skin, built once (Decorate below sizes and tints it).
				New.Figure = Spare;
				New.Figure->AttachToComponent(New.Holder, FAttachmentTransformRules::KeepRelativeTransform);
				New.Figure->SetRelativeTransform(FTransform::Identity);
				New.Figure->SetHiddenInGame(false, true);
				AddInstanceComponent(New.Figure);
				++ProbesAdopted;
			}
			else
			{
				New.Figure = NewObject<UEIFigureComponent>(this);
				New.Figure->SetupAttachment(New.Holder);
				New.Figure->RegisterComponent();
				AddInstanceComponent(New.Figure);
				++FigureBuilds;
				New.Figure->Setup(UTF8_TO_TCHAR(S->templ), UTF8_TO_TCHAR(S->texture), FVector::ZeroVector, {});
			}
			// The remake's tinted object shader: frogs greener; snow mice paler
			// (mix(t, (0.76, 0.76, 0.71), 0.8) there, a brightening multiply here).
			const FLinearColor Tint = R->kind == "frog" ? FLinearColor(0.70f, 0.93f, 0.48f) : R->kind == "snowmouse" ? FLinearColor(1.6f, 1.6f, 1.5f) : FLinearColor::White;
			// -EIWildlifeScale=<k>: development only, enlarges the animals to find them.
			float Scale = 1.0f;
			FParse::Value(FCommandLine::Get(), TEXT("EIWildlifeScale="), Scale);
			const float Factor = New.Figure->Decorate(S->length * Scale, Tint);
			if (FirstFigure.IsEmpty())
			{
				TArray<USceneComponent*> Parts;
				New.Figure->GetChildrenComponents(true, Parts);
				int32 Visible = 0;
				for (USceneComponent* P : Parts)
				{
					Visible += P->IsVisible() ? 1 : 0;
				}
				FirstFigure = FString::Printf(TEXT("%s scale %.4f parts %d/%d at %.1f %.1f %.2f"), UTF8_TO_TCHAR(R->kind.c_str()), Factor, Visible, Parts.Num(), R->point.x, R->point.y, R->point.z);
			}
			C = &Shown.Add(R->id, New);
			SpeciesSeen.FindOrAdd(UTF8_TO_TCHAR(R->kind.c_str()))++;
		}
		C->Holder->SetWorldLocationAndRotation(CritterPoint(*R),
			FRotator(0.0, FMath::RadiansToDegrees(std::atan2(-R->heading.y, R->heading.x)), 0.0));
		// AmbientModel.pose: birds fly, the others run while fleeing, walk while moving.
		const FString Clip = R->kind == "bird" ? C->Figure->FindClip({TEXT("cflight"), TEXT("cwalk")})
			: R->fleeing ? C->Figure->FindClip({TEXT("crun"), TEXT("cwalk")})
			: R->moving ? C->Figure->FindClip({TEXT("cwalk")}) : C->Figure->FindClip({TEXT("cidle")});
		if (!Clip.IsEmpty() && Clip != C->Figure->CurrentClip())
		{
			C->Figure->Play(Clip, 1.0f, 0.15f);
		}
	}
	TArray<int32> Gone;
	for (const auto& [Id, C] : Shown)
	{
		if (!Alive.Contains(Id))
		{
			Gone.Add(Id);
		}
	}
	for (int32 Id : Gone)
	{
		FCritter& C = Shown[Id];
		TArray<USceneComponent*> Parts;
		C.Holder->GetChildrenComponents(true, Parts);
		for (USceneComponent* P : Parts)
		{
			P->DestroyComponent();
		}
		C.Holder->DestroyComponent();
		Shown.Remove(Id);
	}
	PeakCritters = FMath::Max(PeakCritters, Shown.Num());
}

void AEIAmbientLife::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	AEIMapActor* M = Map.Get();
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	// A co-op guest views through its camera pawn without possessing it.
	const AActor* Rig = PC ? (PC->GetPawn() ? static_cast<const AActor*>(PC->GetPawn()) : PC->GetViewTarget()) : nullptr;
	if (!M || !Rig || !Land)
	{
		return;
	}
	const FVector L = ViewCentre(Rig);
	const ei::Vec2 Centre{float(L.X / 100.0), float(-L.Y / 100.0)};
	UpdateThreats(Centre);
	// The terrain clock (holds while paused), the night of the hour, the shown precipitation.
	const double Seconds = M->Waves.timeTicks() * double(ei::waves::Tick);
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	Night = ei::ambient::nightAt(Script ? Script->WorldHour : 12.0f);
	if (bWildlife)
	{
		const double Start = FPlatformTime::Seconds();
		ei::ambient::Life::World W;
		W.habitat = [this](ei::Vec2 P) { return HabitatAt(P, true); };
		W.open = [this](ei::Vec2 P) { return HabitatAt(P, false); };
		W.ground = [this](ei::Vec2 P) { return GroundAt(P); };
		W.clearAt = [M](ei::Vec2 P, float H) { return M->AmbientScenery.clearAt(P, H); };
		W.available = [this](const std::string& Kind) { return Available(Kind); };
		Life.step(W, Centre, Seconds, Night, Seed, ContextName, LifeThreats);
		SyncCritters();
		LifeMs += (FPlatformTime::Seconds() - Start) * 1000.0;
		StepFish(Centre, DeltaSeconds, Seconds);
	}
	if (!bParticles || !Material)
	{
		return;
	}
	Rebuild(Centre);
	Rain = Snow = 0.0f;
	if (const AEIRainSnow* W = AEIRainSnow::Find(this))
	{
		(W->Shown() == 2 ? Snow : Rain) = W->Shown() > 0 ? float(W->Density) / 64.0f : 0.0f;
	}
	Material->SetScalarParameterValue(TEXT("Seconds"), float(Seconds));
	Material->SetVectorParameterValue(TEXT("Focus"), FLinearColor(float(L.X / 100.0), float(L.Y / 100.0), 0.0f, 0.0f));
	Material->SetVectorParameterValue(TEXT("Environment"), FLinearColor(Night, Rain, Snow, 0.0f));
	++Updates;
}

FVector AEIAmbientLife::ViewCentre(const AActor* Rig)
{
	if (const AEICameraPawn* Cam = Cast<AEICameraPawn>(Rig)) return AEIHUD::MinimapCentre(Cam);
	return Rig ? Rig->GetActorLocation() : FVector::ZeroVector;
}

void AEIAmbientLife::StepFish(const ei::Vec2& Centre, float DeltaSeconds, double Seconds)
{
	// CL-546: schools in the water near the camera that scatter from the party (ei::fish), drawn as one mesh with the
	// prototype's swim wave. Only where water exists, under Ambient wildlife.
	// -EINoAmbientFish (development): the same world without the fish, for comparisons.
	static const bool bNoFish = FParse::Param(FCommandLine::Get(), TEXT("EINoAmbientFish"));
	if (!Surface || bNoFish) return;
	const double Start = FPlatformTime::Seconds();
	ei::fish::Waters W;
	W.depth = [this](float X, float Y) { return WaterDepthAt({X, Y}); };
	W.surface = [this](float X, float Y) { return LiquidAt({X, Y}).height; };
	std::vector<ei::fish::P3> Party;
	for (const ei::ambient::Threat& T : LifeThreats) Party.push_back({T.p.x, T.p.y, T.height});
	// flee.py FLEE_R: a party unit 4 m from the school scares it.
	// -EIFishKind=<name> (development): every school of that kind (roach, rudd, bream, pike), to judge one at a time.
	static const ei::fish::Species* OnlyKind = []() -> const ei::fish::Species* {
		FString Name;
		if (!FParse::Value(FCommandLine::Get(), TEXT("EIFishKind="), Name)) return nullptr;
		for (const ei::fish::Species& K : ei::fish::kinds())
			if (Name.Equals(UTF8_TO_TCHAR(K.name), ESearchCase::IgnoreCase)) return &K;
		return nullptr;
	}();
	Shoal.step(W, {Centre.x, Centre.y, 0}, FMath::Min(DeltaSeconds, 0.1f), Party, 4.0f, Seed, OnlyKind);
	PeakSchools = FMath::Max(PeakSchools, int32(Shoal.schools.size()));
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIFish.M_EIFish"));
	if (!Base) {FishMs += (FPlatformTime::Seconds() - Start) * 1000.0;return;}
	// One body per kind (its size, shape and colours), all of the same vertex count.
	if (FishBodies.empty()) for (const ei::fish::Species& K : ei::fish::kinds()) FishBodies.push_back(ei::fish::mesh(K, 0));
	const auto BodyOf = [this](const ei::fish::School& S) -> const ei::fish::Mesh& { return FishBodies[FMath::Clamp(S.kind, 0, int32(FishBodies.size()) - 1)]; };
	TArray<FVector> Positions;
	TArray<FVector> Normals;
	TArray<FColor> Colors;
	TArray<int32> Indices;
	int32 Count = 0;
	for (const ei::fish::School& S : Shoal.schools) Count += S.fish.size();
	Positions.Reserve(Count * FishBodies[0].vertices.size());
	Normals.Reserve(Count * FishBodies[0].vertices.size());
	Colors.Reserve(Count * FishBodies[0].vertices.size());
	Indices.Reserve(Count * FishBodies[0].indices.size());
	// -EIFishLift=<m> (development): the fish drawn that much higher, to look at them out of the water.
	static const float Lift = [] { float V = 0.0f; FParse::Value(FCommandLine::Get(), TEXT("EIFishLift="), V); return V; }();
	int32 Index = 0;
	for (const ei::fish::School& S : Shoal.schools)
	{
		const ei::fish::Mesh& FishBody = BodyOf(S);
		const float L = S.species.length;
		for (const ei::fish::Fish& F : S.fish)
		{
			const ei::fish::Gait Gait = F.burst > 0 ? ei::fish::Gait::Dart : F.speed < 0.5f * L ? ei::fish::Gait::Idle : ei::fish::Gait::Swim;
			const float Phase = float(Index) * 0.37f;
			const float C = FMath::Cos(F.heading), Sn = FMath::Sin(F.heading);
			const int32 Base0 = Positions.Num();
			for (const ei::fish::Vertex& V : FishBody.vertices)
			{
				const float Lateral = ei::fish::wave(FMath::Min(V.u, 1.0f), float(Seconds) + Phase, Gait, L, F.speed / (1.8f * L));
				const float Bx = V.p.x, By = V.p.y + Lateral;
				const float X = F.pos.x + Bx * C - By * Sn, Y = F.pos.y + Bx * Sn + By * C;
				Positions.Add(FVector(X * 100.0, -Y * 100.0, (F.pos.z + V.p.z + Lift) * 100.0));
				// Outward from the body's axis (the fins face sideways).
				const float Ny = V.kind ? 1.0f : V.p.y, Nz = V.kind ? 0.0f : V.p.z;
				Normals.Add(FVector(-Ny * Sn, -(Ny * C), Nz).GetSafeNormal(1e-6, FVector::UpVector));
				Colors.Add(FColor(V.color[0], V.color[1], V.color[2]));
			}
			for (const uint32_t I : FishBody.indices) Indices.Add(Base0 + int32(I));
			++Index;
		}
	}
	FishShown = Index;
	if (!FishComponent)
	{
		FishComponent = NewObject<UProceduralMeshComponent>(this);
		FishComponent->SetupAttachment(GetRootComponent());
		FishComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		FishComponent->SetCastShadow(false);
		FishComponent->RegisterComponent();
		AddInstanceComponent(FishComponent);
		FishComponent->SetMaterial(0, Base);
	}
	if (Positions.Num() != FishVertices)
	{
		// Schools came or went: a new section; otherwise the vertices move in place.
		FishComponent->CreateMeshSection(0, Positions, Indices, Normals, {}, Colors, {}, false);
		FishVertices = Positions.Num();
		++FishMeshCreates;
	}
	else FishComponent->UpdateMeshSection(0, Positions, Normals, {}, Colors, {});
	FishMs += (FPlatformTime::Seconds() - Start) * 1000.0;
}

FString AEIAmbientLife::FishBounds() const
{
	if (!FishComponent) return FString();
	const FBox Box = FishComponent->Bounds.GetBox();
	return FString::Printf(TEXT("%s visible %d registered %d material %s"), *Box.ToString(), FishComponent->IsVisible(),
		FishComponent->IsRegistered(), FishComponent->GetMaterial(0) ? *FishComponent->GetMaterial(0)->GetName() : TEXT("none"));
}

bool AEIAmbientLife::FirstCritter(FVector& Out) const
{
	for (const ei::ambient::Resident* R : Life.all())
	{
		if (Shown.Contains(R->id))
		{
			Out = FVector(R->point.x * 100.0, -R->point.y * 100.0, R->point.z * 100.0);
			return true;
		}
	}
	return false;
}

void AEIAmbientLife::SceneryChanged(const AEIMapActor* Source,const TArray<FBox2D>& Bounds)
{
 if(Map.Get()!=Source)return;
 for(const auto& Region:Bounds)Admission.invalidate({float(Region.Min.X),float(Region.Min.Y)},{float(Region.Max.X),float(Region.Max.Y)});
}
