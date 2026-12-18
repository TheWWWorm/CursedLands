#include "EIGrass.h"
#include "EIGraphicsSettings.h"
#include "EIGrassRenderHistory.h"
#include "EIOptions.h"
#include "EIRenderLighting.h"
#include <algorithm>
#include "Dom/JsonObject.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/ObjectKey.h"

#include <limits>

#include "Camera/PlayerCameraManager.h"
#include "EICameraPawn.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EIDaylightSubsystem.h"
#include "EIGameMode.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "TextureResource.h"
#include "EIMapActor.h"
#include "EIUnrealConvert.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "StaticMeshResources.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"

#include <cmath>
#include <cstdio>

namespace
{
constexpr double BuildBudgetMs = 2.5;  // BUILD_US: the game thread's grass work in a frame while filling or catching up
constexpr float LodHysteresis = 2.0f;  // LOD_HYSTERESIS
constexpr int32 FillingChunks = 16;    // under this many chunks the field is filling (map entry, a jump): BUILD_US, not one a frame

std::array<float, 4> AtlasColour(const ei::Image& Image, ei::Vec2 UV)
{
	if (!Image.valid())
	{
		return {0.0f, 0.0f, 0.0f, 0.0f};
	}
	const int32 X = FMath::Clamp(int32(UV.x * Image.width), 0, Image.width - 1);
	const int32 Y = FMath::Clamp(int32(UV.y * Image.height), 0, Image.height - 1);
	const uint8* P = &Image.rgba()[(size_t(Y) * Image.width + X) * 4];
	return {P[0] / 255.0f, P[1] / 255.0f, P[2] / 255.0f, 1.0f};
}

float EIGrassNormalForMode(int32 Mode, bool HasOverride, float Override)
{
    if (HasOverride && std::isfinite(Override)) return std::clamp(Override, 0.0f, 1.0f);
    // Off the sampled modes: terrain_details.gd's own mix(NORMAL, up, 0.80). The former 0.3 was
    // fitted to the remake's traced mode, and left every blade turned from the sun dark.
    // The remake's traced blades take the ground's light at their root (scene_raytrace_shader.gd
    // ei_rt_ground_sample), whatever the blade's own normal: the ground's normal in full.
    return Mode == 2 || Mode == 3 ? 1.0f : 0.8f;
}

float SrgbToLinear(float C)
{
	return C <= 0.04045f ? C / 12.92f : std::pow((C + 0.055f) / 1.055f, 2.4f);
}
}  // namespace

AEIGrass::AEIGrass()
{
	PrimaryActorTick.bCanEverTick = true;
	// Setup turns the tick on when there is grass to stream: a SetActorTickEnabled(false) before the actor's tick is
	// registered was undone by the registration, so an actor with no grass kept ticking.
	PrimaryActorTick.bStartWithTickEnabled = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void AEIGrass::Setup(AEIMapActor* InMap, const FString& MapName)
{
    using namespace ei::graphics_options;
    const TCHAR* Cmd=FCommandLine::Get();
    // CL-571 (owner 2026-12-03): the remake's ground cover (flowers, tufts, litter, stones, snow mounds) is gone: no
    // option asks for it; CL-587 removed its code.
    const VegetationRequest Requested{EIOptions::Get("gfx_grass")!=0,EIOptions::Get("gfx_vegetation_interaction")!=0};
    const VegetationLaunch Launch{FParse::Param(Cmd,TEXT("EINoGrass")),FParse::Param(Cmd,TEXT("EINoGrassInteraction")),FParse::Param(Cmd,TEXT("EINoFarGrass"))};
    UMaterialInterface* Base=Requested.grass && !Launch.noGrass?UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIGrass.M_EIGrass")):nullptr;
    const VegetationState Desired=vegetationState(Requested,Launch,Base!=nullptr);
    if(bGraphicsConfigured && Map.Get()==InMap && SourceMapName==MapName && GraphicsState==Desired){RefreshMaterialLighting();return;}
    RetireGraphics();Map=InMap;SourceMapName=MapName;GraphicsState=Desired;bGraphicsConfigured=true;++GraphicsRevision;
	const ei::Terrain* Terrain = InMap ? InMap->TerrainData() : nullptr;
	if (!Terrain || Terrain->sectors.empty() || !GraphicsState.grass)
	{
		SetActorTickEnabled(false);
		return;
	}
	Field = std::make_shared<ei::grass::Field>(*Terrain);
	// prepare_grass: every ground atlas a chunk can sample, before any job runs (they only read them).
	{
		const double A0 = FPlatformTime::Seconds();
		auto Loaded = MakeShared<std::map<int, ei::Image>, ESPMode::ThreadSafe>();
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		for (const int Atlas : ei::grass::atlases(*Terrain))
		{
			char Name[64];
			std::snprintf(Name, sizeof Name, "%s%03d", Terrain->prefix.c_str(), Atlas);
			Loaded->emplace(Atlas, Data && Data->IsOpen() ? Data->Game().loadImage(Name) : ei::Image());
		}
		AtlasesLoaded = int32(Loaded->size());
		AtlasLoadMs = (FPlatformTime::Seconds() - A0) * 1000.0;
		SharedAtlases = Loaded;
	}
	Prefix = Terrain->prefix;
	Seed = ei::grass::mapSeed(TCHAR_TO_UTF8(*MapName.ToLower()));
	if(GraphicsState.grass)Material = UMaterialInstanceDynamic::Create(Base, this);
	RefreshMaterialLighting();
	// The tuft meshes: the shade rides in the vertex colour.
	auto BuildTuft = [this](const ei::grass::BladeMesh& B)
	{
		std::vector<ei::Color> Colors;
		for (float S : B.shade)
		{
			Colors.push_back({S, S, S, 1.0f});
		}
		EIUnreal::FMeshInput In;
		In.Positions = &B.positions;
		In.Normals = &B.normals;
		In.UV = &B.uv;
		In.Colors = &Colors;
		In.Indices = &B.indices;
		return EIUnreal::BuildMesh(this, In, Material, false);
	};
	if (GraphicsState.grass)
	{
		NearMesh = BuildTuft(ei::grass::meadowMesh(true));
		FarMesh = BuildTuft(ei::grass::meadowMesh(false));
		ShadowMesh = BuildTuft(ei::grass::bladeMesh(false));
	}
	if (GraphicsState.grass && (!NearMesh || !FarMesh || !ShadowMesh))
	{
		SetActorTickEnabled(false);
		return;
	}
	// The far field's patch mesh and material.
	UMaterialInterface* FarBase = GraphicsState.farField?UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIFarGrass.M_EIFarGrass")):nullptr;
	if (GraphicsState.farField && FarBase)
	{
		FarMaterial = UMaterialInstanceDynamic::Create(FarBase, this);
		const ei::fargrass::Mesh P = ei::fargrass::mesh();
		EIUnreal::FMeshInput In;
		In.Positions = &P.positions;
		In.Normals = &P.normals;
		In.UV = &P.uv;
		In.Indices = &P.indices;
		PatchMesh = EIUnreal::BuildMesh(this, In, FarMaterial, false);
		bFar = PatchMesh != nullptr;
	}
	// The pressure texture: linear RGBA8, wrapped (toroidal), filtered.
	if (GraphicsState.interaction)
	{
		PressureTexture = UTexture2D::CreateTransient(ei::grass::Pressure::Side, ei::grass::Pressure::Side, PF_R8G8B8A8);
	}
	if (PressureTexture)
	{
		PressureTexture->SRGB = false;
		PressureTexture->Filter = TF_Bilinear;
		PressureTexture->AddressX = TA_Wrap;
		PressureTexture->AddressY = TA_Wrap;
		PressureTexture->CompressionSettings = TC_VectorDisplacementmap;
		PressureTexture->UpdateResource();
		if(Material)Material->SetTextureParameterValue(TEXT("Pressure"), PressureTexture);
	}
	// CL-989: the map owns the receiver. Only published grass writes the field.
	if (InMap->GetTerrainMaterial() && !FParse::Param(FCommandLine::Get(), TEXT("EINoGrassContact")))
	{
		const FVector2D Size = InMap->SizeEI();
		ContactField.init(FMath::CeilToInt(FMath::Max(Size.X, Size.Y)));
		const int32 Side = ContactField.side;
		if (Side > 0)
			GrassContact = UTexture2D::CreateTransient(Side, Side, PF_R8G8B8A8, NAME_None,
				TConstArrayView64<uint8>(ContactField.pixels.data(), ContactField.pixels.size()));
		if (GrassContact)
		{
			GrassContact->SRGB = false;
			GrassContact->Filter = TF_Bilinear;
			GrassContact->AddressX = TA_Clamp;
			GrassContact->AddressY = TA_Clamp;
			GrassContact->UpdateResource();
			InMap->GetTerrainMaterial()->SetTextureParameterValue(TEXT("GrassContact"), GrassContact);
		}
	}
    SetupTemporalHistory();
    SetActorTickEnabled(true);
}

void AEIGrass::UploadContact(ei::grass::ContactField::Rect Area)
{
	if (!Area.w || !Area.h) return;
	// Copy only this square. The render thread can still be consuming it when
	// the next grass job changes the field.
	const uint32 Pitch = Area.w * 4;
	uint8* Copy = static_cast<uint8*>(FMemory::Malloc(Pitch * Area.h));
	for (int Row = 0; Row < Area.h; ++Row)
		FMemory::Memcpy(Copy + Row * Pitch, ContactField.pixels.data() +
			4 * ((Area.y + Row) * ContactField.side + Area.x), Pitch);
	auto* Region = new FUpdateTextureRegion2D(Area.x, Area.y, 0, 0, Area.w, Area.h);
	GrassContact->UpdateTextureRegions(0, 1, Region, Pitch, 4, Copy,
		[](uint8* Data, const FUpdateTextureRegion2D* Regions) { FMemory::Free(Data); delete Regions; });
}

void AEIGrass::NearContact(FIntPoint Key, const TArray<FTransform>* Roots)
{
	if (!GrassContact) return;
	constexpr int Width = int(ei::grass::Chunk);
	const auto Area = ContactField.clear(Key.X * Width, Key.Y * Width, Width, false);
	if (Roots)
		for (const FTransform& Root : *Roots)
		{
			const FVector P = Root.GetTranslation();
			ContactField.stamp(Area, float(P.X / 100), float(-P.Y / 100), 0);
		}
	UploadContact(Area);
}

void AEIGrass::FarContact(ei::fargrass::Key Key, const std::vector<ei::fargrass::Patch>* Roots)
{
	if (!GrassContact) return;
	const int Width = int(ei::fargrass::Tile) << Key.z;
	const auto Area = ContactField.clear(Key.x * Width, Key.y * Width, Width, true);
	if (Roots)
		for (const auto& P : *Roots)
			ContactField.stamp(Area, P.root.x, P.root.y, P.member ? 2 : 1);
	UploadContact(Area);
}

void AEIGrass::SetupTemporalHistory()
{
    if(GrassRenderHistory || !Material || !GetWorld()) return;
    // Old/cooked baseline materials keep their ordinary live inputs. A graph
    // without the complete paired state contract must never pretend to have
    // deformation history merely because the C++ bridge exists.
    for(const TCHAR* Name:{TEXT("GrassState"),TEXT("GrassPreviousState"),TEXT("GrassPreviousPressure"),TEXT("GrassLivePressure")})
    {
        UTexture* Parameter=nullptr;
        if(!Material->GetTextureParameterValue(FHashedMaterialParameterInfo(Name),Parameter)) return;
    }
    for(int32 I=0;I<4;++I)
    {
        const bool bState=I<2;
        const int32 Width=bState?4:ei::grass::Pressure::Side;
        const int32 Height=bState?1:ei::grass::Pressure::Side;
        TArray64<uint8> Initial;
        Initial.Init(0,int64(Width)*Height*(bState?16:4));
        UTexture2D* Texture=UTexture2D::CreateTransient(Width,Height,bState?PF_A32B32G32R32F:PF_R8G8B8A8,NAME_None,TConstArrayView64<uint8>(Initial));
        if(!Texture) { GrassHistoryTextures.Reset(); return; }
        Texture->SRGB=false;
        Texture->Filter=bState?TF_Nearest:TF_Bilinear;
        Texture->AddressX=Texture->AddressY=bState?TA_Clamp:TA_Wrap;
        Texture->CompressionSettings=TC_VectorDisplacementmap;
        Texture->UpdateResource();
        GrassHistoryTextures.Add(Texture);
    }
    Material->SetTextureParameterValue(TEXT("GrassState"),GrassHistoryTextures[0]);
    Material->SetTextureParameterValue(TEXT("GrassPreviousState"),GrassHistoryTextures[1]);
    Material->SetTextureParameterValue(TEXT("Pressure"),GrassHistoryTextures[2]);
    Material->SetTextureParameterValue(TEXT("GrassPreviousPressure"),GrassHistoryTextures[3]);
    // Auxiliary views use the original live upload, never a latched snapshot.
    if(PressureTexture) Material->SetTextureParameterValue(TEXT("GrassLivePressure"),PressureTexture.Get());
    GrassRenderHistory=FSceneViewExtensions::NewExtension<FEIGrassRenderHistory>(this,Material.Get(),PressureTexture.Get(),GrassHistoryTextures);
}

void AEIGrass::DeformationHistoryFields(FJsonObject& Out) const
{
    Out.SetBoolField(TEXT("grass_history_bound"),GrassRenderHistory.IsValid());
    if(GrassRenderHistory) GrassRenderHistory->Fields(Out);
}

void AEIGrass::UpdatePressure(float FX, float FY)
{
	if (!PressureTexture)
	{
		return;
	}
	const double Now = GetWorld()->GetTimeSeconds();
	double Dt = LastPressureTime >= 0.0 ? Now - LastPressureTime : 0.0;
	LastPressureTime = Now;
	if (Dt <= 0.0)
	{
		return;  // paused
	}
	if (Dt > 0.25)
	{
		Pressure.clear();
		Dt = ei::grass::Pressure::Interval;
	}
	PendingPressure += Dt;
	if (PendingPressure + 1e-7 < ei::grass::Pressure::Interval)
	{
		return;
	}
	++PressureTicks;
	// contacts_script: the nearest 32 shown, living units at the grass.
	struct FNear
	{
		AEIUnit* Unit;
		float D2;
	};
	TArray<FNear> Nearby;
	const float Half = ei::grass::Pressure::Width * 0.5f - 3.0f;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		AEIUnit* U = *It;
		if (U->IsHidden() || !U->IsAlive())
		{
			continue;
		}
		const FVector L = U->GetActorLocation();
		const float X = float(L.X / 100.0) - FX, Y = float(-L.Y / 100.0) - FY;
		if (FMath::Abs(X) <= Half && FMath::Abs(Y) <= Half)
		{
			Nearby.Add({U, X * X + Y * Y});
		}
	}
	Nearby.Sort([](const FNear& A, const FNear& B) { return A.D2 != B.D2 ? A.D2 < B.D2 : A.Unit->GetUniqueID() < B.Unit->GetUniqueID(); });
	std::vector<ei::grass::Contact> Contacts;
	const auto Colour = [this](int Atlas, ei::Vec2 UV) { return ColourAt(Atlas, UV); };
	for (int32 I = 0; I < FMath::Min(Nearby.Num(), int32(ei::grass::Pressure::MaxUnits)); ++I)
	{
		AEIUnit* U = Nearby[I].Unit;
		const FVector L = U->GetActorLocation();
		const UCapsuleComponent* Cap = U->GetCapsuleComponent();
		const FVector Feet = L - FVector(0, 0, Cap ? Cap->GetScaledCapsuleHalfHeight() : 0.0f);
		const float PX = float(Feet.X / 100.0), PY = float(-Feet.Y / 100.0);
		if (!ei::grass::allowed(*Field, Colour, PX, PY))
		{
			continue;
		}
		const ei::grass::Surface S = Field->sample(PX, PY);
		FVector Origin, Extent;
		U->GetActorBounds(true, Origin, Extent);
		const bool bCrawl = U->Stance == ei::play::StanceCrawl;
		ei::grass::Contact C;
		if (!ei::grass::contactExtent((Cap ? Cap->GetScaledCapsuleRadius() : 40.0f) / 100.0f, bCrawl, float(FMath::Max(Extent.X, Extent.Y) * 2.0 / 100.0),
				float((Origin.Z - Extent.Z) / 100.0), float((Origin.Z + Extent.Z) / 100.0), S.height, C.extent))
		{
			continue;
		}
		C.id = U->GetUniqueID();
		C.p = bCrawl ? ei::Vec2{float(Origin.X / 100.0), float(-Origin.Y / 100.0)} : ei::Vec2{PX, PY};
		C.angle = -FMath::DegreesToRadians(float(U->GetActorRotation().Yaw));
		Contacts.push_back(C);
	}
	Pressure.advance(Contacts, {FX, FY}, float(PendingPressure));
	PendingPressure = 0.0;
	// The render thread copies the texels later: hand it its own copy.
	const std::vector<uint8_t>& Px = Pressure.pixels();
	uint8* Copy = static_cast<uint8*>(FMemory::Malloc(Px.size()));
	FMemory::Memcpy(Copy, Px.data(), Px.size());
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, ei::grass::Pressure::Side, ei::grass::Pressure::Side);
	PressureTexture->UpdateTextureRegions(0, 1, Region, ei::grass::Pressure::Side * 4, 4, Copy,
		[](uint8* Data, const FUpdateTextureRegion2D* Regions) { FMemory::Free(Data); delete Regions; });
	if(Material)Material->SetVectorParameterValue(TEXT("PressureFocus"), FLinearColor(FX, FY, 0.0f, 0.0f));
    GrassHistoryPressureFocus=FLinearColor(FX,FY,0.0f,0.0f);
}

std::array<float, 4> AEIGrass::ColourAt(int Atlas, ei::Vec2 UV)
{
	if (SharedAtlases)
	{
		if (const auto Shared = SharedAtlases->find(Atlas); Shared != SharedAtlases->end())
		{
			return AtlasColour(Shared->second, UV);
		}
	}
	// Not a land atlas: loaded here, on the game thread only, into a map the jobs never read.
	auto It = Atlases.find(Atlas);
	if (It == Atlases.end())
	{
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		char Name[64];
		std::snprintf(Name, sizeof Name, "%s%03d", Prefix.c_str(), Atlas);
		It = Atlases.emplace(Atlas, Data && Data->IsOpen() ? Data->Game().loadImage(Name) : ei::Image()).first;
	}
	return AtlasColour(It->second, UV);
}

struct AEIGrass::FGrassJob
{
	FIntPoint Key;
	uint32 Revision = 0;
	uint64 LaunchFrame = 0;
	bool bStale = false;  // its scenery changed while it ran (game thread only)
	UE::Tasks::FTask Task;
	// Written by the worker, read by the game thread after the task completes.
	TArray<FTransform> Transforms;
	TArray<float> Custom;
	TArray<FTransform> LipTransforms;  // CL-487: tufts at a cliff lip, cast no shadow
	TArray<float> LipCustom;
	int32 Under = 0;
	int32 Burnt = 0;  // CL-549: tufts left out by burns
	double WorkMs = 0.0;
};

void AEIGrass::LaunchJob(const FIntPoint& Key)
{
	const TSharedPtr<FGrassJob, ESPMode::ThreadSafe> Job = MakeShared<FGrassJob, ESPMode::ThreadSafe>();
	Job->Key = Key;
	Job->Revision = GraphicsRevision;
	Job->LaunchFrame = GFrameCounter;
	Jobs.Add(Job);
	++Stream.Launched;
	if (!GraphicsState.grass || !Field || !SharedAtlases)
	{
		return;  // nothing to place, the default task is complete
	}
	// _chunk_job: the chunk's own copy of the scenery boxes round it, grown by the leaf envelope (and the
	// interaction's push), so the worker reads nothing the map changes.
	const double S0 = FPlatformTime::Seconds();
	const float C = ei::grass::Chunk;
	const float Radius = ei::grass::SceneryRadius + (GraphicsState.interaction ? ei::grass::Pressure::Push : 0.0f);
	const AEIMapActor* M = Map.Get();
	ei::ambient::Clearance Scenery = M ? M->AmbientScenery.clearance({Key.X * C, Key.Y * C}, {(Key.X + 1) * C, (Key.Y + 1) * C}, Radius) : ei::ambient::Clearance();
	Stream.SceneryMs += (FPlatformTime::Seconds() - S0) * 1000.0;
	Job->Task = UE::Tasks::Launch(TEXT("EIGrassChunk"),
		[Job, Field = Field, Atlases = SharedAtlases, Seed = Seed, Scenery = MoveTemp(Scenery),
		 Burnt = EIGraphicsSettings::On("gfx_fire_burns") ? Burns : std::vector<ei::burn::Burn>(),
		 bLips = !FParse::Param(FCommandLine::Get(), TEXT("EIGrassLipShadows"))]()  // the old look: every tuft casts
		{
			const double T0 = FPlatformTime::Seconds();
			const ei::grass::ColourAt Colour = [&Atlases](int Atlas, ei::Vec2 UV)
			{
				const auto It = Atlases->find(Atlas);
				return It != Atlases->end() ? AtlasColour(It->second, UV) : std::array<float, 4>{0.0f, 0.0f, 0.0f, 0.0f};
			};
			int Under = 0;
			std::vector<ei::grass::Tuft> Placed = ei::grass::chunk(*Field, Colour, Seed, Job->Key.X, Job->Key.Y, Scenery, &Under);
			Job->Burnt = ei::burn::removeBurnt(Placed, Burnt);  // CL-549
			Job->Transforms.Reserve(int32(Placed.size()));
			Job->Custom.Reserve(int32(Placed.size()) * 7);
			for (const ei::grass::Tuft& T : Placed)
			{
				const bool bLip = bLips && ei::grass::onLip(*Field, T.root);
				(bLip ? Job->LipTransforms : Job->Transforms).Add(FTransform(FRotator(0.0, -FMath::RadiansToDegrees(T.yaw), 0.0), EIUnreal::PosD(T.root), FVector(T.width, T.width, T.height)));
				(bLip ? Job->LipCustom : Job->Custom).Append({SrgbToLinear(T.r), SrgbToLinear(T.g), SrgbToLinear(T.b), T.shape[0], T.shape[1], T.shape[2], T.shape[3]});
			}
			Job->Under = Under;
			Job->WorkMs = (FPlatformTime::Seconds() - T0) * 1000.0;
		},
		UE::Tasks::ETaskPriority::BackgroundHigh);
}

void AEIGrass::WaitJobs()
{
	// Only immutable inputs are in flight; joining makes a retire or a new setup a barrier (_clear_grass).
	for (const TSharedPtr<FGrassJob, ESPMode::ThreadSafe>& Job : Jobs)
	{
		Job->Task.Wait();
	}
	Jobs.Reset();
}

UHierarchicalInstancedStaticMeshComponent* AEIGrass::Install(const FGrassJob& Job, bool bNear, bool bTrace, bool bLip)
{
	const TArray<FTransform>& Placed = bLip ? Job.LipTransforms : Job.Transforms;
	const TArray<float>& Custom = bLip ? Job.LipCustom : Job.Custom;
	UHierarchicalInstancedStaticMeshComponent* H = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
	H->SetStaticMesh(bNear ? NearMesh : FarMesh);
	H->SetMaterial(0, Material);
	H->NumCustomDataFloats = 7;
	H->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	H->SetCanEverAffectNavigation(false);
	H->SetCastShadow(!bLip);
	H->bCastContactShadow = false;
	H->bAffectDistanceFieldLighting = false;
	H->SetVisibleInRayTracing(bTrace);
	// gfx.gd: the land wraps its map lights round to the side (f 1), grass does not (f = n.l, its 4 nearest lights, on a
	// baked root). One engine light cannot do both: at the land's reach the hero stood in a lit disc of grass, and the
	// tufts by the menu's signpost burned at night. Fire and spells stay on both channels.
	const UEIDaylightSubsystem* GrassDay = UEIDaylightSubsystem::Get(this);
	// A phone gives the sun its first lighting channel only (see AEIMapActor::UpdateLandLights): grass stays on 0 there.
	const bool bGrassRaster = GrassDay && GrassDay->bRasterLit && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
	H->SetLightingChannels(!bGrassRaster, bGrassRaster, false);
	H->bReceivesDecals = false;
	// No distance cull: the engine measures it from the eye, up to 72 m above this ground. Chunks exist only round
	// the focus and the material fades them by the focus (terrain_details.gd). A cull from the eye left a bare ring
	// between near grass and the far grass, which starts 28 m from the focus.
	H->SetCullDistances(0, 0);
	H->SetupAttachment(RootComponent);
	H->RegisterComponent();
	if (Placed.Num() > 0)
	{
		// One upload and one cluster tree: the tree waits for the custom data instead of rebuilding after it.
		H->bAutoRebuildTreeOnInstanceChanges = false;
		H->AddInstances(Placed, false, true, false);
		// The range form (the hierarchical component hides it behind its one-instance override): one copy, no per-instance call.
		H->UInstancedStaticMeshComponent::SetCustomData(0, Placed.Num() - 1, Custom, false);
		H->bAutoRebuildTreeOnInstanceChanges = true;
		H->BuildTreeIfOutdated(true, false);
		H->MarkRenderStateDirty();
	}
	if (bLip) return H;
	UnderScenery += Job.Under;
	BurntTufts += Job.Burnt;
	++ChunksBuilt;
	return H;
}

// A separate coarse silhouette keeps the same roots and topology across
// visual LOD switches. NvRTX shares one simulated WPO mesh among instances,
// so the radial weight belongs in each transform, not the shared shader.
void AEIGrass::UpdateShadow(FChunk& Chunk, const FVector& Origin, bool bWanted)
{
	if (!bWanted || Chunk.Roots.IsEmpty())
	{
		if (Chunk.Shadow) Chunk.Shadow->DestroyComponent();
		Chunk.Shadow = nullptr;
		Chunk.ShadowFocus = FVector2D(-1.e9, -1.e9);
		Chunk.bFading = false;
		return;
	}
	const FVector2D Focus(Origin);
	if (Focus.Equals(Chunk.ShadowFocus, 5.0)) return;
	Chunk.ShadowFocus = Focus;
	// Unchanged inner chunks need no uploads. Outside the disk, don't
	// allocate an ISM just to submit a set of fully collapsed instances.
	const double Full = (ei::grass::PathShadowRange - LodHysteresis - ei::grass::Chunk) * 100.0;
	const FVector Centre = Chunk.Mesh->Bounds.Origin;
	if (Chunk.Shadow && !Chunk.bFading && FVector::Dist2D(Centre, Origin) + Chunk.Mesh->Bounds.SphereRadius <= Full) return;
	TArray<FTransform> Instances;
	Instances.Reserve(Chunk.Roots.Num());
	bool bAny = false, bReduced = false;
	for (const FTransform& Root : Chunk.Roots)
	{
		const float Metres = float(FVector::Dist2D(Origin, Root.GetLocation()) * 0.01);
		const float Scale = 1.0f - ei::grass::pathShadowFade(Metres, LodHysteresis);
		bReduced |= Scale < 1;
		bAny |= Scale > 0;
		// Avoid singular transforms in the acceleration structure. A
		// collapsed blade here is less than a millimetre high.
		FTransform& Instance = Instances.Add_GetRef(Root);
		Instance.MultiplyScale3D(FVector(0.75 * FMath::Max(Scale, 0.001f)));
	}
	if (!bAny)
	{
		if (Chunk.Shadow) Chunk.Shadow->DestroyComponent();
		Chunk.Shadow = nullptr;
		Chunk.bFading = false;
		return;
	}
	Chunk.bFading = bReduced;
	if (!Chunk.Shadow)
	{
		auto* H = NewObject<UInstancedStaticMeshComponent>(this);
		Chunk.Shadow = H;
		H->SetStaticMesh(ShadowMesh);
		// EvaluateWPO=1 overrides the component switch. Use an opaque
		// material without WPO so a representative cannot deform the group.
		H->SetMaterial(0, UMaterial::GetDefaultMaterial(MD_Surface));
		H->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		H->SetCanEverAffectNavigation(false);
		H->SetHiddenInGame(true);
		H->SetCastShadow(true);
		H->bCastHiddenShadow = true;
		H->bAffectDistanceFieldLighting = false;
		H->bCastShadowAsTwoSided = true;
		// GPU scene otherwise culls individual tufts below one degree
		// even with InstancedStaticMeshes.Culling disabled (CL-989).
		H->RayTracingGroupId = int32(GetUniqueID() & 0x7fffffffu);
		H->SetupAttachment(RootComponent);
		H->RegisterComponent();
		H->AddInstances(Instances, false, true, false);
	}
	else
	{
		Chunk.Shadow->BatchUpdateInstancesTransforms(0, Instances, true, false, true);
	}
}

void AEIGrass::ApplyMaterialLightingMode(int32 Mode)
{
    if (!Material) { AppliedGroundNormal = -1.0f; return; }
    const float Desired = EIGrassNormalForMode(Mode, bGroundNormalLaunchOverride, GroundNormalLaunchValue);
    if (AppliedGroundNormal != Desired)
    {
        Material->SetScalarParameterValue(TEXT("GroundNormal"), Desired);
        // terrain_details.gd ei_leaf only reaches light() outside a traced receiver (scene_raytrace_shader.gd LIGHT):
        // the remake's traced blades pass no sunlight.
        Material->SetScalarParameterValue(TEXT("LeafGain"), Mode > 0 ? 0.0f : 1.0f);
        AppliedGroundNormal = Desired;
    }
}

void AEIGrass::RefreshMaterialLighting()
{
    if (!Material) return;
    if (!bGroundNormalLaunchRead)
    {
        bGroundNormalLaunchRead = true;
        bGroundNormalLaunchOverride = FParse::Value(FCommandLine::Get(), TEXT("EIGrassGroundNormal="), GroundNormalLaunchValue)
            && FMath::IsFinite(GroundNormalLaunchValue);
    }
    // Actual sampled PT only. Stock progressive tracing retains the prior
    // value until independently qualified; unsupported/Off/GI remain 0.3.
    ApplyMaterialLightingMode(EIRenderLighting::EffectiveMode());
}

void AEIGrass::WaterChanged(const AEIMapActor* Source, bool bAnimated)
{
	if (Map.Get() != Source || !Field) return;
	bWaterPending = true;
	if (!bAnimated || FPlatformTime::Seconds() >= WaterNextSeconds) ApplyWaterChange();
}

void AEIGrass::ApplyWaterChange()
{
	bWaterPending = false;
	WaterNextSeconds = FPlatformTime::Seconds() + 1.0;  // WATER_CLEAR_MSEC
	AEIMapActor* M = Map.Get();
	const ei::Terrain* Terrain = M ? M->TerrainData() : nullptr;
	if (!Field || !Terrain) return;
	// Running jobs keep the old field and are dropped when they finish (bStale); new ones read the new levels.
	Field = std::make_shared<ei::grass::Field>(*Field, Terrain->water);
	++WaterClears;
	// Scripted flooding must not leave blades emerging from submerged grass: every chunk is placed again.
	const double Big = 1.0e7;
	SceneryChanged(M, {FBox2D(FVector2D(-Big, -Big), FVector2D(Big, Big))});
}

void AEIGrass::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	RefreshMaterialLighting();
	if (bWaterPending && FPlatformTime::Seconds() >= WaterNextSeconds) ApplyWaterChange();
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!Field || !PC || !PC->PlayerCameraManager)
	{
		return;
	}
	// _camera_focus: the rig's look-at point while the view is the camera pawn. Any other view (a benchmark route, a
	// script's camera) has no such point: the ground under its sight line, or the bed stays behind and far grass keeps its hole there.
	const APawn* FocusPawn = PC->GetPawn();
	FVector FocusUE = FocusPawn ? FocusPawn->GetActorLocation() : PC->PlayerCameraManager->GetCameraLocation();
	if (const AEIMapActor* FocusMap = Map.Get(); FocusMap && PC->GetViewTarget() != FocusPawn)
	{
		const FVector Eye = PC->PlayerCameraManager->GetCameraLocation();
		const FVector Ray = PC->PlayerCameraManager->GetCameraRotation().Vector();
		const ei::Vec3 Sight = ei::grass::cameraFocus({float(Eye.X / 100.0), float(-Eye.Y / 100.0), float(Eye.Z / 100.0)}, {float(Ray.X), float(-Ray.Y), float(Ray.Z)},
			[FocusMap](float X, float Y) { return FocusMap->HeightAtEI(X, Y); });
		FocusUE = FVector(Sight.x * 100.0, -Sight.y * 100.0, Sight.z * 100.0);
	}
	const float FX = float(FocusUE.X / 100.0), FY = float(-FocusUE.Y / 100.0);
    GrassHistoryFocus=FLinearColor(float(FocusUE.X),float(FocusUE.Y),float(FocusUE.Z),0.0f);
	if(Material)Material->SetVectorParameterValue(TEXT("Focus"), FLinearColor(float(FocusUE.X), float(FocusUE.Y), float(FocusUE.Z), 0.0f));
	UpdatePressure(FX, FY);
	const float C = ei::grass::Chunk;
	const bool bTraceScene = EIRayTracedSceneRequested();
	// Exercise the responsive PT grass budget on stock builds too. The stock
	// progressive tracer uses its RT geometry for the primary view.
	static const bool bProbeBudget = FParse::Param(FCommandLine::Get(), TEXT("EIGrassPTBudget")) && !EIPathTracingRequested();
	const bool SampledNow = EIRenderLighting::PlansSampledLighting() || bProbeBudget;
	const bool bPathTracing = EIRenderLighting::EffectiveMode() >= 2 || bProbeBudget;
	const FVector EyeUE = PC->PlayerCameraManager->GetCameraLocation();
	const auto* Camera = Cast<AEICameraPawn>(PC->GetViewTarget());
	// Keep the tactical board's grass in range even when the camera is high
	// above it. Direct views centre the budget on the player camera.
	const FVector ShadowOrigin = Camera && Camera->HasDirectSubject() ? EyeUE : FocusUE;
	auto ShadowCentre = [&](const FIntPoint& K)
	{
		return FVector((K.X + 0.5f) * C * 100.0f, -(K.Y + 0.5f) * C * 100.0f, FocusUE.Z);
	};
	auto TraceChunk = [&](const FIntPoint& K, bool bWasVisible, float Hysteresis)
	{
		if (!bTraceScene || !SampledNow) return bTraceScene;
		if (bPathTracing) return false; // UpdateShadow supplies sampled PT.
		const FVector Centre = ShadowCentre(K);
		const double DistanceSquared = FVector::DistSquared(Centre, EyeUE);
		return ei::grass::sampledShadowChunk(float(DistanceSquared / 10000.0), 12.0f, bWasVisible, Hysteresis);
	};
	auto WantsShadow = [&](const FIntPoint& K, bool bResident)
	{
		static const bool bDisable = FParse::Param(FCommandLine::Get(), TEXT("EINoGrassShadowProxy"));
		if (!bTraceScene || !bPathTracing || bDisable) return false;
		const FVector Centre = ShadowCentre(K);
		// Include the half diagonal so all four corners are fully faded
		// before dropping a component, in either direction of travel.
		const double DistanceSquared = FVector::DistSquared2D(Centre, ShadowOrigin);
		return ei::grass::sampledShadowChunk(float(DistanceSquared / 10000.0),
			ei::grass::PathShadowRange + C * UE_SQRT_2 * 0.5f, bResident, LodHysteresis);
	};
	// The distance from the focus to the nearest point of a chunk's square.
	auto Reach = [FX, FY, C](const FIntPoint& K)
	{
		const float DX = FMath::Max3(float(K.X) * C - FX, 0.0f, FX - float(K.X + 1) * C);
		const float DY = FMath::Max3(float(K.Y) * C - FY, 0.0f, FY - float(K.Y + 1) * C);
		return FMath::Sqrt(DX * DX + DY * DY);
	};
	auto CentreDistance = [FX, FY, C](const FIntPoint& K)
	{
		return FMath::Sqrt(FMath::Square((float(K.X) + 0.5f) * C - FX) + FMath::Square((float(K.Y) + 0.5f) * C - FY));
	};
	// The sun leaves the second lighting channel when the lighting turns sampled (UEIDaylightSubsystem::Apply, a tick
	// after the mode is set). A chunk installed before that, at a start or when a preset is chosen in play, stayed on
	// that channel alone and took no sun: black tufts.
	const UEIDaylightSubsystem* ChannelDay = UEIDaylightSubsystem::Get(this);
	const bool bRasterChannel = ChannelDay && ChannelDay->bRasterLit && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
	// Retire chunks out of range; switch the detail with a hysteresis.
	NearChunks = 0;
	for (auto It = Live.CreateIterator(); It; ++It)
	{
		if (Reach(It.Key()) > ei::grass::StreamRange + 0.5f)
		{
			if (It.Value().Count) NearContact(It.Key());
			Tufts -= It.Value().Count;
			if(It.Value().Shadow)It.Value().Shadow->DestroyComponent();
			if(It.Value().Mesh)It.Value().Mesh->DestroyComponent();
			if(It.Value().Lip)It.Value().Lip->DestroyComponent();
			It.RemoveCurrent();
			continue;
		}
		UpdateShadow(It.Value(), ShadowOrigin, WantsShadow(It.Key(), It.Value().Shadow != nullptr));
		const float D = CentreDistance(It.Key());
		for (UHierarchicalInstancedStaticMeshComponent* TuftMesh : {It.Value().Mesh.Get(), It.Value().Lip.Get()})
		if (TuftMesh)
		{
			const bool bTrace = TraceChunk(It.Key(), TuftMesh->bVisibleInRayTracing, LodHysteresis);
			if (bTrace != bool(TuftMesh->bVisibleInRayTracing))
			{
				TuftMesh->SetVisibleInRayTracing(bTrace);
			}
			if (bool(TuftMesh->LightingChannels.bChannel1) != bRasterChannel)
			{
				TuftMesh->SetLightingChannels(!bRasterChannel, bRasterChannel, false);
			}
		}
		const bool bNear = It.Value().bNear ? D < ei::grass::NearRange + LodHysteresis : D < ei::grass::NearRange - LodHysteresis;
		if (It.Value().Mesh && bNear != It.Value().bNear)
		{
			It.Value().bNear = bNear;
			It.Value().Mesh->SetStaticMesh(bNear ? NearMesh.Get() : FarMesh.Get());
			if (It.Value().Lip) It.Value().Lip->SetStaticMesh(bNear ? NearMesh.Get() : FarMesh.Get());
		}
		NearChunks += bNear && It.Value().Mesh ? 1 : 0;
	}
	// _process: finished jobs become chunks, then new jobs start (MAX_GRASS_JOBS). The plan is nearest first, and while
	// the focus moves, the chunks it is heading for before those it leaves (ei::grass::buildOrder).
	const double Start = FPlatformTime::Seconds();
	const double Now = GetWorld()->GetTimeSeconds();
	const FVector2D FocusEI(FX, FY);
	if (LastFocusTime >= 0.0 && Now > LastFocusTime)
	{
		const FVector2D Step = (FocusEI - LastFocus) / (Now - LastFocusTime);
		// A jump (a new view, a teleport) is no motion; otherwise about a quarter second of smoothing.
		FocusVelocity = (FocusEI - LastFocus).Size() > ei::grass::Range ? FVector2D::ZeroVector
			: FMath::Lerp(FocusVelocity, Step, 1.0 - FMath::Exp(-(Now - LastFocusTime) / 0.25));
	}
	if (Now != LastFocusTime)
	{
		LastFocus = FocusEI;
		LastFocusTime = Now;
	}
	const AEIMapActor* PlanMap = Map.Get();
	const FVector2D MapSize = PlanMap ? PlanMap->SizeEI() : FVector2D::ZeroVector;
	const ei::Vec2 Lead = ei::grass::lead({float(FocusVelocity.X), float(FocusVelocity.Y)});
	if (FVector2D::Distance(FocusEI, PlanFocus) > 0.05 || FVector2D::Distance(FVector2D(Lead.x, Lead.y), PlanLead) > 0.25)
	{
		PlanOrder = ei::grass::buildOrder({FX, FY}, Lead, float(MapSize.X), float(MapSize.Y), ei::grass::StreamRange);
		PlanFocus = FocusEI;
		PlanLead = FVector2D(Lead.x, Lead.y);
	}
	const std::vector<std::pair<int, int>>& Order = PlanOrder;
	int32 Missing = 0;
	for (const auto& [X, Y] : Order)
	{
		Missing += Live.Contains(FIntPoint(X, Y)) ? 0 : 1;
	}
	// Keep a row warm on every side, including behind us for W/S reversals.
	// Use the initial fill budget when a pan uncovers several chunks at once.
	const bool bFilling = Live.Num() < FillingChunks || Missing > 1;
	int32 Installed = 0;
	for (int32 I = 0; I < Jobs.Num();)
	{
		const TSharedPtr<FGrassJob, ESPMode::ThreadSafe> Job = Jobs[I];
		if (!Job->Task.IsCompleted())
		{
			++I;
			continue;
		}
		const bool bWanted = !Job->bStale && Job->Revision == GraphicsRevision && !Live.Contains(Job->Key) && Reach(Job->Key) <= ei::grass::StreamRange + 0.5f
			&& Live.Num() < ei::grass::MaxChunks;
		if (bWanted && Installed > 0 && (!bFilling || (FPlatformTime::Seconds() - Start) * 1000.0 > BuildBudgetMs))
		{
			break;
		}
		Jobs.RemoveAt(I);
		if (!bWanted)
		{
			++Stream.Dropped;
			continue;
		}
		const double I0 = FPlatformTime::Seconds();
		const FIntPoint K = Job->Key;
		const bool bNear = CentreDistance(K) < ei::grass::NearRange;
		FChunk& Chunk = Live.Add(K);
		Chunk.bNear = bNear;
		if (GraphicsState.grass)
		{
			Chunk.Mesh = Install(*Job, bNear, TraceChunk(K, false, 0.0f));
			if (Job->LipTransforms.Num() > 0) Chunk.Lip = Install(*Job, bNear, TraceChunk(K, false, 0.0f), true);
			LipTufts += Job->LipTransforms.Num();
			if (!Job->Transforms.IsEmpty()) NearContact(K, &Job->Transforms);  // cliff lips remain shadow-free
			Chunk.Roots = MoveTemp(Job->Transforms);
			UpdateShadow(Chunk, ShadowOrigin, WantsShadow(K, false));
		}
		Chunk.Count = (Chunk.Mesh ? Chunk.Mesh->GetInstanceCount() : 0) + (Chunk.Lip ? Chunk.Lip->GetInstanceCount() : 0);
		Tufts += Chunk.Count;
		const double I1 = FPlatformTime::Seconds();
		++Installed;
		Stream.InstallMs += (I1 - I0) * 1000.0;
		Stream.PlaceMs += Job->WorkMs;
		Stream.MaxChunkMs = FMath::Max(Stream.MaxChunkMs, (FPlatformTime::Seconds() - I0) * 1000.0);
		const int32 Latency = int32(GFrameCounter - Job->LaunchFrame);
		Stream.LatencyFrames += Latency;
		Stream.MaxLatencyFrames = FMath::Max(Stream.MaxLatencyFrames, Latency);
	}
	for (const auto& [X, Y] : Order)
	{
		if (Jobs.Num() >= ei::grass::MaxJobs || Live.Num() + Jobs.Num() >= ei::grass::MaxChunks)
		{
			break;
		}
		const FIntPoint K(X, Y);
		if (!Live.Contains(K) && !Jobs.ContainsByPredicate([&K](const TSharedPtr<FGrassJob, ESPMode::ThreadSafe>& J) { return J->Key == K; }))
		{
			LaunchJob(K);
		}
	}
	const double FrameBuildMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	BuildMs += FrameBuildMs;
	{
		// Measure missing grass through the midpoint of the blend (28 m).
		int32 Gap = 0, Disk = 0;
		for (const auto& [X, Y] : Order)
		{
			if (ei::grass::reach(X, Y, {FX, FY}) < (ei::grass::FadeStart + ei::grass::Range) * 0.5f)
			{
				++Disk;
				Gap += Live.Contains(FIntPoint(X, Y)) ? 0 : 1;
			}
		}
		++Stream.Frames;
		Stream.GapFrames += Gap > 0 ? 1 : 0;
		Stream.GapChunks += Gap;
		Stream.DiskChunks += Disk;
		Stream.MaxGap = FMath::Max(Stream.MaxGap, Gap);
		Stream.Chunks += Installed;
		Stream.MaxFrameChunks = FMath::Max(Stream.MaxFrameChunks, Installed);
		Stream.Backlog += Missing;
		Stream.MaxBacklog = FMath::Max(Stream.MaxBacklog, Missing);
		Stream.MaxJobs = FMath::Max(Stream.MaxJobs, Jobs.Num());
		Stream.FrameMs += FrameBuildMs;
		Stream.MaxFrameMs = FMath::Max(Stream.MaxFrameMs, FrameBuildMs);
	}
	// far_grass.gd tick runs every frame once the near field's first geometry is in. Holding it back while near chunks
	// build, as a scroll always has them, left its hole and tiles behind: near grass, a bare band, then far grass.
	const bool bNearBusy = Missing > 0 && Live.Num() < ei::grass::MaxChunks;
	// The speculative outer row may stay busy throughout a pan.
	bFarStarted |= !bNearBusy || Live.Num() >= FillingChunks;
	if (bFar && bFarStarted)
	{
		UpdateFar(FocusUE, bNearBusy);
	}
	if (GrassContact && PlanMap && PlanMap->GetTerrainMaterial())
	{
		const auto* Day = ChannelDay;
		const float End = Day && Day->FogEndM > 0 ? Day->FogEndM : 300.0f;
		const float StartFog = Day && Day->FogEndM > 0 ? Day->FogStartM : 100.0f;
		auto* Land = PlanMap->GetTerrainMaterial();
		Land->SetVectorParameterValue(TEXT("GrassContactView"), FLinearColor(FX, FY,
			float(ContactField.density) / ContactField.side, End));
		Land->SetScalarParameterValue(TEXT("GrassContactFogStart"), FMath::Max(StartFog, End - 16.0f));
	}
}

void AEIGrass::UpdateFar(const FVector& FocusUE, bool bNearBusy)
{
	AEIMapActor* M = Map.Get();
	const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this);
	const float FogStart = D && D->FogEndM > 0.0f ? D->FogStartM : 100.0f, FogEnd = D && D->FogEndM > 0.0f ? D->FogEndM : 300.0f;
	FarMaterial->SetVectorParameterValue(TEXT("Focus"), FLinearColor(float(FocusUE.X), float(FocusUE.Y), float(FocusUE.Z), 0.0f));
	FarMaterial->SetVectorParameterValue(TEXT("Fog"), FLinearColor(FogStart, FogEnd, 0.0f, 0.0f));
	// Planner.select every 0.2 s while the focus moves (4 m), by the focus.
	const FVector2D F(FocusUE.X / 100.0, -FocusUE.Y / 100.0);
	const double Now = GetWorld()->GetTimeSeconds();
	if (FarPlanTime < 0.0 || (Now - FarPlanTime >= 0.2 && FVector2D::Distance(F, FarPlanFocus) > 4.0))
	{
		const FVector2D Size = M ? M->SizeEI() : FVector2D::ZeroVector;
		const ei::fargrass::Plan P = ei::fargrass::plan({float(F.X), float(F.Y)}, int(Size.X), int(Size.Y), FogEnd + ei::fargrass::Tile);
		FarPlan = P.tiles;
		FarBias = P.bias;
		FarPlanFocus = F;
		FarPlanTime = Now;
		++FarPlans;
	}
	FarWanted = int32(FarPlan.size());
	// Build missing tiles nearest first, at least one, within 3 ms. Near streaming comes first: one tile while it is busy.
	const ei::grass::ColourAt Colour = [this](int Atlas, ei::Vec2 UV) { return ColourAt(Atlas, UV); };
	const ei::fargrass::Blocked Blocked = [M](ei::Vec2 P, float Z0, float Z1)
	{
		return M && M->AmbientScenery.blocks(P, Z0, Z1, ei::fargrass::SceneryRadius);
	};
	const double Start = FPlatformTime::Seconds();
	bool bTileBuilt = false;
	FarCoarse = 0;
	for (const ei::fargrass::Key& K : FarPlan)
	{
		FarCoarse += K.z > FarBias ? 1 : 0;
	}
	for (const ei::fargrass::Key& K : FarPlan)
	{
		if (Far.count(K))
		{
			continue;
		}
		if (bTileBuilt && (bNearBusy || (FPlatformTime::Seconds() - Start) * 1000.0 > 3.0))
		{
			break;
		}
		bTileBuilt = true;
		const double T0 = FPlatformTime::Seconds();
		std::vector<ei::fargrass::Patch> Placed = ei::fargrass::tile(*Field, Colour, Blocked, Seed, K);
		UHierarchicalInstancedStaticMeshComponent* H = NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
		H->SetStaticMesh(PatchMesh);
		H->SetMaterial(0, FarMaterial);
		H->NumCustomDataFloats = 5;
		H->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		H->SetCanEverAffectNavigation(false);
		H->SetCastShadow(false);
		H->bAffectDistanceFieldLighting = false;
		H->SetVisibleInRayTracing(false);
		H->bReceivesDecals = false;
		H->SetVisibility(false);  // shown with its publication group (PublishFar)
		H->SetupAttachment(RootComponent);
		H->RegisterComponent();
		TArray<FTransform> Transforms;
		TArray<float> Custom;
		for (const ei::fargrass::Patch& P : Placed)
		{
			Transforms.Add(FTransform(FRotator(0.0, -FMath::RadiansToDegrees(P.yaw), 0.0), EIUnreal::PosD(P.root), FVector(1.0, 1.0, P.tall)));
			Custom.Append({SrgbToLinear(P.r), SrgbToLinear(P.g), SrgbToLinear(P.b), P.seed, float(P.member)});
		}
		if (Transforms.Num() > 0)
		{
			H->AddInstances(Transforms, false, true, false);
			for (int32 I = 0; I < Transforms.Num(); ++I)
			{
				H->SetCustomData(I, TArrayView<const float>(&Custom[I * 5], 5), false);
			}
			H->MarkRenderStateDirty();
		}
		Far[K] = {H, Transforms.Num(), std::move(Placed)};
		FarPatches += Transforms.Num();
		++FarBuilt;
		FarMaxTileMs = FMath::Max(FarMaxTileMs, (FPlatformTime::Seconds() - T0) * 1000.0);
	}
	PublishFar();
	FarBuildMs += (FPlatformTime::Seconds() - Start) * 1000.0;
}

void AEIGrass::PublishFar()
{
	// AUD-1cb5b21 (far_grass.gd _commit_ready): a refined area's tiles appear together as their parent goes, and a
	// coarser tile as the tiles it covers go. Before, each new child showed at once over its still shown parent, and
	// the two tiles' nested layouts drew the same roots twice until the last child was in.
	std::map<ei::fargrass::Key, bool> Built;
	for (const auto& [K, Tile] : Far) Built[K] = Tile.bShown;
	const ei::fargrass::Publication P = ei::fargrass::publish(FarPlan, Built);
	// Clear the old level before stamping a replacement over the same ground.
	for (const auto& K : P.retire)
		if (const auto It = Far.find(K); It != Far.end() && It->second.bShown && It->second.Count) FarContact(K);
	for (const ei::fargrass::Key& K : P.show)
	{
		FFarTile& Tile = Far[K];
		Tile.bShown = true;
		if (Tile.Count) FarContact(K, &Tile.PendingRoots);
		std::vector<ei::fargrass::Patch>().swap(Tile.PendingRoots);
		if (Tile.Mesh) Tile.Mesh->SetVisibility(true);
		++FarShown;
	}
	for (const ei::fargrass::Key& K : P.retire)
	{
		auto It = Far.find(K);
		if (It == Far.end()) continue;
		FarPatches -= It->second.Count;
		if (It->second.Mesh) It->second.Mesh->DestroyComponent();
		Far.erase(It);
		++FarRetired;
	}
	if (P.show.empty() && P.retire.empty()) return;
	int32 Overlaps = 0;
	for (const auto& [A, TA] : Far)
		for (const auto& [B, TB] : Far)
			Overlaps += TA.bShown && TB.bShown && !(A == B) && ei::fargrass::contains(A, B) ? 1 : 0;
	FarMaxShownOverlaps = FMath::Max(FarMaxShownOverlaps, Overlaps);
}

void AEIGrass::SceneryChanged(const AEIMapActor* Source,const TArray<FBox2D>& Bounds)
{
 if(Map.Get()!=Source || Bounds.IsEmpty())return;
 RetireRegions(Bounds);
}

AEIGrass* AEIGrass::Find(const UObject* WorldContext)
{
 UWorld* World=WorldContext?WorldContext->GetWorld():nullptr;
 if(World)for(TActorIterator<AEIGrass> It(World);It;++It)return *It;
 return nullptr;
}

void AEIGrass::Burn(const ei::burn::Burn& B)
{
 ei::burn::add(Burns,B);
 if(!EIGraphicsSettings::On("gfx_fire_burns"))return;
 ei::Vec2 Lo,Hi;
 ei::burn::bounds(B,Lo,Hi);
 RetireRegions({FBox2D(FVector2D(Lo.x,Lo.y),FVector2D(Hi.x,Hi.y))});
}

void AEIGrass::RetireRegions(const TArray<FBox2D>& Bounds)
{
 const auto Affected=[&](double X,double Y,double Size){const FBox2D Tile(FVector2D(X,Y),FVector2D(X+Size,Y+Size));for(const auto& Region:Bounds)if(Tile.Intersect(Region))return true;return false;};
 // Retire only cached old/new scenery regions. The normal nearest-first
 // streaming budget rebuilds them; no work is added to ordinary Tick paths.
 for(auto It=Live.CreateIterator();It;++It)if(Affected(It.Key().X*ei::grass::Chunk,It.Key().Y*ei::grass::Chunk,ei::grass::Chunk))
 {
  if (It.Value().Count) NearContact(It.Key());
  Tufts-=It.Value().Count;
  if(It.Value().Shadow)It.Value().Shadow->DestroyComponent();
  if(It.Value().Mesh)It.Value().Mesh->DestroyComponent();if(It.Value().Lip)It.Value().Lip->DestroyComponent();It.RemoveCurrent();
 }
 // A job placed from the old boxes is dropped when it finishes; the plan starts the chunk again.
 for(const auto& Job:Jobs)if(Affected(Job->Key.X*ei::grass::Chunk,Job->Key.Y*ei::grass::Chunk,ei::grass::Chunk))Job->bStale=true;
 for(auto It=Far.begin();It!=Far.end();){const double Size=std::ldexp(double(ei::fargrass::Tile),It->first.z);
  if(Affected(It->first.x*Size,It->first.y*Size,Size)){if(It->second.bShown && It->second.Count)FarContact(It->first);FarPatches-=It->second.Count;if(It->second.Mesh)It->second.Mesh->DestroyComponent();It=Far.erase(It);++FarRetired;}else ++It;
 }
}


void AEIGrass::RetireGraphics()
{
 if (GrassContact)
 {
    if (Map.IsValid())
        if (auto* Land = Map->GetTerrainMaterial())
        {
            Land->SetVectorParameterValue(TEXT("GrassContactView"), FLinearColor::Transparent);
            Land->SetTextureParameterValue(TEXT("GrassContact"), nullptr);
        }
    GrassContact = nullptr;
 }
 ContactField = {};
 WaitJobs();SharedAtlases.Reset();AtlasesLoaded=0;AtlasLoadMs=0;FocusVelocity=FVector2D::ZeroVector;LastFocusTime=-1;PlanOrder.clear();PlanFocus=FVector2D(-1.e9,-1.e9);
 if(GrassRenderHistory){GrassRenderHistory->Stop();GrassRenderHistory.Reset();}
 GrassHistoryTextures.Reset();
 GrassHistoryFocus=GrassHistoryPressureFocus=FLinearColor::Transparent;
 SetActorTickEnabled(false);
 for(auto& Item:Live)for(auto* Component:{static_cast<USceneComponent*>(Item.Value.Shadow.Get()),static_cast<USceneComponent*>(Item.Value.Mesh.Get()),static_cast<USceneComponent*>(Item.Value.Lip.Get())})if(IsValid(Component))Component->DestroyComponent();
 for(auto& Item:Far)if(IsValid(Item.second.Mesh))Item.second.Mesh->DestroyComponent();
 Live.Reset();Far.clear();FarPlan.clear();FarPlanFocus=FVector2D(-1.e9,-1.e9);FarPlanTime=-1;bFar=false;
 Material=nullptr;AppliedGroundNormal=-1.0f;FarMaterial=nullptr;
 NearMesh=nullptr;FarMesh=nullptr;ShadowMesh=nullptr;PatchMesh=nullptr;PressureTexture=nullptr;
 Field.reset();Pressure=ei::grass::Pressure{};LastPressureTime=-1;PendingPressure=0;PressureTicks=0;
 Atlases.clear();
 Tufts=ChunksBuilt=NearChunks=UnderScenery=0;BuildMs=0;
 FarPatches=FarBuilt=FarRetired=FarPlans=FarBias=FarWanted=FarCoarse=FarShown=FarMaxShownOverlaps=0;FarBuildMs=FarMaxTileMs=0;
}
void AEIGrass::ResetStreamStats(const UWorld* World)
{
	if (!World) return;
	for (TActorIterator<AEIGrass> It(const_cast<UWorld*>(World)); It; ++It) It->Stream = FStreamStats();
}

void AEIGrass::AppendBenchStats(const UWorld* World, FJsonObject& Out)
{
	if (!World) return;
	for (TActorIterator<AEIGrass> It(const_cast<UWorld*>(World)); It; ++It)
	{
		const FStreamStats& S = It->Stream;
		const TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
		const double N = FMath::Max(1, S.Chunks);
		J->SetStringField(TEXT("scope"), TEXT("measured frames; place_ms on workers, the rest game thread"));
		J->SetNumberField(TEXT("frames"), S.Frames);
		J->SetNumberField(TEXT("gap_frames"), S.GapFrames);
		J->SetNumberField(TEXT("gap_share"), S.DiskChunks ? double(S.GapChunks) / double(S.DiskChunks) : 0.0);
		J->SetNumberField(TEXT("gap_chunks_mean"), S.Frames ? double(S.GapChunks) / S.Frames : 0.0);
		J->SetNumberField(TEXT("gap_chunks_max"), S.MaxGap);
		J->SetNumberField(TEXT("disk_chunks_mean"), S.Frames ? double(S.DiskChunks) / S.Frames : 0.0);
		J->SetNumberField(TEXT("chunks_built"), S.Chunks);
		J->SetNumberField(TEXT("chunks_per_frame_max"), S.MaxFrameChunks);
		J->SetNumberField(TEXT("jobs_launched"), S.Launched);
		J->SetNumberField(TEXT("jobs_dropped"), S.Dropped);
		J->SetNumberField(TEXT("jobs_in_flight_max"), S.MaxJobs);
		J->SetNumberField(TEXT("latency_frames_mean"), double(S.LatencyFrames) / N);
		J->SetNumberField(TEXT("latency_frames_max"), S.MaxLatencyFrames);
		J->SetNumberField(TEXT("backlog_mean"), S.Frames ? double(S.Backlog) / S.Frames : 0.0);
		J->SetNumberField(TEXT("backlog_max"), S.MaxBacklog);
		J->SetNumberField(TEXT("place_ms_per_chunk"), S.PlaceMs / N);
		J->SetNumberField(TEXT("scenery_ms_per_chunk"), S.SceneryMs / N);
		J->SetNumberField(TEXT("install_ms_per_chunk"), S.InstallMs / N);
		J->SetNumberField(TEXT("chunk_ms_max"), S.MaxChunkMs);
		J->SetNumberField(TEXT("game_thread_ms_per_frame"), S.Frames ? S.FrameMs / S.Frames : 0.0);
		J->SetNumberField(TEXT("game_thread_ms_frame_max"), S.MaxFrameMs);
		J->SetNumberField(TEXT("tufts"), It->Tufts);
		int32 Fading = 0;
		for (const auto& Pair : It->Live)
		{
			const auto* Mesh = Pair.Value.Shadow.Get();
			if (Mesh && Mesh->bVisibleInRayTracing && Mesh->GetInstanceCount() && Pair.Value.bFading) ++Fading;
		}
		J->SetNumberField(TEXT("fading_traced_chunks"), Fading);
		J->SetNumberField(TEXT("under_scenery"), It->UnderScenery);
		J->SetNumberField(TEXT("atlases_loaded"), It->AtlasesLoaded);
		J->SetNumberField(TEXT("atlas_load_ms"), It->AtlasLoadMs);
		Out.SetObjectField(TEXT("grass_streaming"), J);
	}
}

void AEIGrass::RefreshGraphics(){if(Map.IsValid())Setup(Map.Get(),SourceMapName);else RetireGraphics();}
void AEIGrass::EndPlay(const EEndPlayReason::Type Reason){RetireGraphics();Super::EndPlay(Reason);}
void AEIGrass::GraphicsFields(FJsonObject& Out)const
{
 const auto Identity=[](const UObject* Object){if(!Object)return FString();FObjectKey Key(Object);TArray<uint8> Bytes;FMemoryWriter Writer(Bytes,false);Writer<<Key;return BytesToHex(Bytes.GetData(),Bytes.Num());};
 Out.SetStringField(TEXT("actor_identity"),Identity(this));Out.SetStringField(TEXT("map_identity"),Identity(Map.Get()));Out.SetStringField(TEXT("pressure_texture_identity"),Identity(PressureTexture.Get()));
 Out.SetNumberField(TEXT("actor_id"),GetUniqueID());Out.SetNumberField(TEXT("map_id"),Map.IsValid()?Map->GetUniqueID():0);Out.SetNumberField(TEXT("revision"),GraphicsRevision);Out.SetNumberField(TEXT("water_clears"),WaterClears);Out.SetNumberField(TEXT("chunks_built"),ChunksBuilt);Out.SetNumberField(TEXT("tufts"),Tufts);
 Out.SetBoolField(TEXT("grass"),GraphicsState.grass);Out.SetBoolField(TEXT("cover"),false)/* CL-571, CL-587: no ground cover; the cover keys stay at none */;Out.SetBoolField(TEXT("interaction"),GraphicsState.interaction);Out.SetBoolField(TEXT("far"),bFar);
 Out.SetBoolField(TEXT("ticking"),IsActorTickEnabled());Out.SetNumberField(TEXT("chunks"),Live.Num());Out.SetNumberField(TEXT("tufts"),Tufts);Out.SetNumberField(TEXT("lip_tufts"),LipTufts);Out.SetNumberField(TEXT("cover_records"),0);Out.SetNumberField(TEXT("cover_vertices"),0);
 int32 Registered=0,RenderStates=0,GrassComponents=0;TArray<TSharedPtr<FJsonValue>> Components;
 for(const auto& Item:Live)GrassComponents+=Item.Value.Mesh!=nullptr;
 TArray<UStaticMeshComponent*> Meshes;GetComponents<UStaticMeshComponent>(Meshes);
 // Diagnostic getters only: no renderer proxy/TLAS pointer is read here.
 const auto ComponentRole=[&](const UStaticMeshComponent* Mesh){
  for(const auto& Item:Live){if(Mesh==Item.Value.Shadow)return TEXT("shadow_blades");if(Mesh==Item.Value.Mesh||(Item.Value.Lip&&Mesh==Item.Value.Lip))return Item.Value.bNear?TEXT("near_blades"):TEXT("coarse_blades");}
  for(const auto& Item:Far)if(Mesh==Item.second.Mesh)return TEXT("far_patches");return TEXT("unclassified");
 };
 for(const auto* Mesh:Meshes)if(IsValid(Mesh)){
  Registered+=Mesh->IsRegistered();RenderStates+=Mesh->IsRenderStateCreated();auto J=MakeShared<FJsonObject>();
  J->SetNumberField(TEXT("id"),Mesh->GetUniqueID());J->SetBoolField(TEXT("owned"),Mesh->GetOwner()==this);J->SetBoolField(TEXT("registered"),Mesh->IsRegistered());J->SetBoolField(TEXT("render_state"),Mesh->IsRenderStateCreated());
  J->SetStringField(TEXT("vegetation_role"),ComponentRole(Mesh));J->SetStringField(TEXT("component_identity"),Identity(Mesh));
  J->SetBoolField(TEXT("visible_flag"),Mesh->GetVisibleFlag());J->SetBoolField(TEXT("hidden_in_game"),Mesh->bHiddenInGame);J->SetBoolField(TEXT("actor_hidden"),IsHidden());
  J->SetBoolField(TEXT("rt_visible_component"),Mesh->bVisibleInRayTracing);J->SetBoolField(TEXT("cast_shadow"),Mesh->CastShadow);J->SetBoolField(TEXT("cast_dynamic_shadow"),Mesh->bCastDynamicShadow);
  J->SetBoolField(TEXT("wpo_raster_component"),Mesh->bEvaluateWorldPositionOffset);J->SetBoolField(TEXT("wpo_rt_component"),Mesh->EvaluateWorldPositionOffsetInRayTracing());J->SetNumberField(TEXT("wpo_disable_distance_cm"),Mesh->GetWorldPositionOffsetDisableDistance());
  J->SetNumberField(TEXT("component_max_draw_distance_cm"),Mesh->LDMaxDrawDistance);
  J->SetNumberField(TEXT("bounds_origin_x_cm"),Mesh->Bounds.Origin.X);J->SetNumberField(TEXT("bounds_origin_y_cm"),Mesh->Bounds.Origin.Y);J->SetNumberField(TEXT("bounds_origin_z_cm"),Mesh->Bounds.Origin.Z);J->SetNumberField(TEXT("bounds_radius_cm"),Mesh->Bounds.SphereRadius);
  const UStaticMesh* Asset=Mesh->GetStaticMesh();const bool Compiling=Asset&&Asset->IsCompiling();
  J->SetStringField(TEXT("mesh_path"),Asset?Asset->GetPathName():FString());J->SetBoolField(TEXT("mesh_compiling"),Compiling);J->SetBoolField(TEXT("mesh_rt_support"),Asset&&Asset->bSupportRayTracing);
  const auto* RenderData=Asset&&!Compiling?Asset->GetRenderData():nullptr;J->SetBoolField(TEXT("mesh_render_data_available"),RenderData!=nullptr);
  TArray<TSharedPtr<FJsonValue>> LODs;
  if(RenderData)for(int32 LOD=0;LOD<RenderData->LODResources.Num();++LOD){const auto& Data=RenderData->LODResources[LOD];auto L=MakeShared<FJsonObject>();L->SetNumberField(TEXT("lod"),LOD);L->SetNumberField(TEXT("vertices"),Data.GetNumVertices());L->SetNumberField(TEXT("triangles"),Data.GetNumTriangles());L->SetNumberField(TEXT("sections"),Data.Sections.Num());LODs.Add(MakeShared<FJsonValueObject>(L));}
  J->SetArrayField(TEXT("mesh_lods"),LODs);
  const auto* Instances=Cast<UInstancedStaticMeshComponent>(Mesh);J->SetBoolField(TEXT("instanced"),Instances!=nullptr);
  if(Instances){
   const int32 Count=Instances->GetInstanceCount(),Channels=Instances->NumCustomDataFloats;const auto& Values=Instances->PerInstanceSMCustomData;
   J->SetNumberField(TEXT("instance_count"),Count);J->SetNumberField(TEXT("custom_data_channels"),Channels);J->SetNumberField(TEXT("custom_data_cpu_floats"),Values.Num());J->SetNumberField(TEXT("custom_data_expected_floats"),double(Count)*Channels);J->SetBoolField(TEXT("custom_data_cpu_complete"),int64(Values.Num())==int64(Count)*Channels);
   int32 Start=0,End=0;Instances->GetCullDistances(Start,End);J->SetNumberField(TEXT("instance_start_cull_cm"),Start);J->SetNumberField(TEXT("instance_end_cull_cm"),End);
   TArray<TSharedPtr<FJsonValue>> Samples;TArray<int32> Seen;TArray<float> MinRGB,MaxRGB;MinRGB.Init(INFINITY,3);MaxRGB.Init(-INFINITY,3);
   // Bounded CPU input samples, never a claim about GPU Scene bindings.
   for(int32 Sample=0;Sample<3&&Count>0;++Sample){const int32 Index=Sample==0?0:Sample==1?Count/2:Count-1;if(Seen.Contains(Index))continue;Seen.Add(Index);auto C=MakeShared<FJsonObject>();C->SetNumberField(TEXT("index"),Index);TArray<TSharedPtr<FJsonValue>> Custom;bool Finite=true;
    for(int32 Channel=0;Channel<FMath::Min(Channels,7);++Channel){const int64 At=int64(Index)*Channels+Channel;if(At<0||At>=Values.Num())break;const float Value=Values[int32(At)];if(!std::isfinite(Value)){Finite=false;Custom.Add(MakeShared<FJsonValueNull>());continue;}Custom.Add(MakeShared<FJsonValueNumber>(Value));if(Channel<3){MinRGB[Channel]=FMath::Min(MinRGB[Channel],Value);MaxRGB[Channel]=FMath::Max(MaxRGB[Channel],Value);}}
    C->SetBoolField(TEXT("all_values_finite"),Finite);C->SetArrayField(TEXT("values"),Custom);Samples.Add(MakeShared<FJsonValueObject>(C));
   }
   J->SetArrayField(TEXT("custom_data_cpu_samples"),Samples);TArray<TSharedPtr<FJsonValue>> RGB;
   if(Channels>=3&&int64(Values.Num())==int64(Count)*Channels&&Count>0)for(int32 Channel=0;Channel<3;++Channel){auto C=MakeShared<FJsonObject>();C->SetNumberField(TEXT("channel"),Channel);const bool Finite=std::isfinite(MinRGB[Channel])&&std::isfinite(MaxRGB[Channel]);C->SetBoolField(TEXT("observed_finite"),Finite);if(Finite){C->SetNumberField(TEXT("min_sample"),MinRGB[Channel]);C->SetNumberField(TEXT("max_sample"),MaxRGB[Channel]);}RGB.Add(MakeShared<FJsonValueObject>(C));}J->SetArrayField(TEXT("custom_data_sample_rgb_ranges"),RGB);
  }
  Components.Add(MakeShared<FJsonValueObject>(J));
 }
 auto RT=MakeShared<FJsonObject>();RT->SetNumberField(TEXT("schema"),1);
 RT->SetBoolField(TEXT("tlas_membership_observed"),false);RT->SetBoolField(TEXT("dynamic_blas_observed"),false);RT->SetBoolField(TEXT("gpu_upload_readiness_observed"),false);RT->SetBoolField(TEXT("custom_data_gpu_binding_observed"),false);RT->SetBoolField(TEXT("instance_data_gpu_only_observed"),false);
 RT->SetStringField(TEXT("scope"),TEXT("Game-thread component/mesh metadata and bounded CPU custom-data input; effective selected RT LOD, GPU Scene binding, TLAS and BLAS require separate render-thread/GPU evidence."));
 TArray<TSharedPtr<FJsonValue>> CVars;
 for(const TCHAR* Name:{TEXT("r.RayTracing.Enable"),TEXT("r.RayTracing.Geometry.InstancedStaticMeshes"),TEXT("r.RayTracing.Geometry.InstancedStaticMeshes.EvaluateWPO"),TEXT("r.RayTracing.Geometry.InstancedStaticMeshes.Culling"),TEXT("r.RayTracing.Geometry.InstancedStaticMeshes.SimulationCount"),TEXT("r.RayTracing.Geometry.InstancedStaticMeshes.SimulationClusterRadius"),TEXT("r.RayTracing.Geometry.InstancedStaticMeshes.LowScaleCullRadius"),TEXT("r.RayTracing.Geometry.InstancedStaticMeshes.CullClusterRadius"),TEXT("r.RayTracing.Geometry.StaticMeshes.WPO")}){auto C=MakeShared<FJsonObject>();auto* Variable=IConsoleManager::Get().FindConsoleVariable(Name);C->SetStringField(TEXT("name"),Name);C->SetBoolField(TEXT("available"),Variable!=nullptr);if(Variable){C->SetNumberField(TEXT("value"),Variable->GetFloat());C->SetNumberField(TEXT("flags"),uint32(Variable->GetFlags()));}CVars.Add(MakeShared<FJsonValueObject>(C));}
 RT->SetArrayField(TEXT("cvars"),CVars);Out.SetObjectField(TEXT("ray_tracing_diagnostics"),RT);
 Out.SetNumberField(TEXT("near_chunks"),NearChunks);Out.SetNumberField(TEXT("far_tiles"),FarTiles());Out.SetNumberField(TEXT("far_patches"),FarPatches);Out.SetNumberField(TEXT("far_shown"),FarShown);Out.SetNumberField(TEXT("far_shown_overlaps_max"),FarMaxShownOverlaps);Out.SetNumberField(TEXT("chunks_built_total"),ChunksBuilt);Out.SetNumberField(TEXT("build_ms_cumulative_cpu"),BuildMs);Out.SetNumberField(TEXT("far_build_ms_cumulative_cpu"),FarBuildMs);

 Out.SetArrayField(TEXT("components"),Components);Out.SetNumberField(TEXT("registered"),Registered);Out.SetNumberField(TEXT("render_states"),RenderStates);Out.SetNumberField(TEXT("grass_components"),GrassComponents);Out.SetNumberField(TEXT("cover_components"),0);
 Out.SetNumberField(TEXT("pressure_texture_id"),PressureTexture?PressureTexture->GetUniqueID():0);Out.SetBoolField(TEXT("pressure_resource"),PressureTexture && PressureTexture->GetResource());Out.SetNumberField(TEXT("pressure_updates"),PressureUpdates());Out.SetNumberField(TEXT("pressure_contacts"),PressureContacts());Out.SetNumberField(TEXT("pressure_ticks"),PressureTicks);
 TArray<TSharedPtr<FJsonValue>> MIDs;for(auto* M:{Material.Get(),FarMaterial.Get()})if(M){auto J=MakeShared<FJsonObject>();J->SetNumberField(TEXT("id"),M->GetUniqueID());J->SetStringField(TEXT("identity"),Identity(M));J->SetBoolField(TEXT("owned"),M->GetOuter()==this);MIDs.Add(MakeShared<FJsonValueObject>(J));}Out.SetArrayField(TEXT("mids"),MIDs);
}

