#include "EIAmbientLife.h"
#include "EIUnitView.h"
#include "EIFormats_audio.h"
#include "EIGraphicsSettings.h"

#include "Components/CapsuleComponent.h"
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
	LifeThreats.clear();
	Admission = ei::ambient::Admission();
	Probed.Empty();
	if (Component)
	{
		RemoveInstanceComponent(Component);
		Component->DestroyComponent();
	}
	Component = nullptr;
	Material = nullptr;
	ThreatTexture = nullptr;
	ParticleBuffer.Reset();
	Land.reset();
	Surface.reset();
	bParticles = bWildlife = false;
	Particles = CellsBuilt = Threats = 0;
	std::fill(std::begin(Kinds), std::end(Kinds), 0);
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
		Surface = std::make_unique<ei::falls::Surface>(*T, Lava, std::vector<float>(64, 0.0f));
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

ei::ambient::Habitat AEIAmbientLife::HabitatAt(ei::Vec2 P, bool bScenery) const
{
	AEIMapActor* M = Map.Get();
	const ei::Terrain& T = Land->terrain();
	const int W = T.sectorsX * 32, H = T.sectorsY * 32;
	const ei::ambient::GroundAt Ground = [this](ei::Vec2 Q) { return GroundAt(Q); };
	const ei::ambient::LiquidAt Liquid = [&](ei::Vec2 Q)
	{
		ei::ambient::Liquid L;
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
	};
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
	// AmbientLife._threats: the nearest 16 shown units within 55 m, with
	// threat_radius by what they do. The particles keep 5 m from a fighting
	// unit and 1.1 m from others, 0.8 m up.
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
		const ei::anim::AdbClip* Clip = Data && Data->IsOpen() && P.Figure ? Data->AdbRecord(P.Figure->Template(), P.Figure->CurrentClip()) : nullptr;
		const bool bRunning = Clip && int32(Clip->action()) == ei::unitsound::RUN;
		const float Radius = ei::ambient::threatRadius(P.InActionClip(), P.Moving, P.Stance != 0, bRunning);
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
	float* Texels = static_cast<float*>(FMemory::Malloc(sizeof(float) * 4 * ei::ambient::MaxThreats));
	FMemory::Memzero(Texels, sizeof(float) * 4 * ei::ambient::MaxThreats);
	for (int32 I = 0; I < Threats; ++I)
	{
		Texels[I * 4 + 0] = float(Rows[I].Point.X);
		Texels[I * 4 + 1] = float(Rows[I].Point.Y);
		Texels[I * 4 + 2] = float(Rows[I].Point.Z) + 0.8f;
		Texels[I * 4 + 3] = Rows[I].Radius >= 9.0f ? 5.0f : 1.1f;
	}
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
		bOk = Probe->Setup(UTF8_TO_TCHAR(S->templ), UTF8_TO_TCHAR(S->texture), FVector::ZeroVector, {}) && Probe->Decorate(S->length, FLinearColor::White) > 0.0f;
		TArray<USceneComponent*> Parts;
		Probe->GetChildrenComponents(true, Parts);
		for (USceneComponent* C : Parts)
		{
			C->DestroyComponent();
		}
		Probe->DestroyComponent();
	}
	Probed.Add(Key, bOk);
	return bOk;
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
			New.Figure = NewObject<UEIFigureComponent>(this);
			New.Figure->SetupAttachment(New.Holder);
			New.Figure->RegisterComponent();
			AddInstanceComponent(New.Figure);
			New.Figure->Setup(UTF8_TO_TCHAR(S->templ), UTF8_TO_TCHAR(S->texture), FVector::ZeroVector, {});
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
		C->Holder->SetWorldLocationAndRotation(FVector(R->point.x * 100.0, -R->point.y * 100.0, R->point.z * 100.0),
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
	const FVector L = Rig->GetActorLocation();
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
