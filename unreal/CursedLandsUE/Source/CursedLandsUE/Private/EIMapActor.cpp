#include "EIMapActor.h"
#include "Misc/App.h"
#include "EIServerLaunch.h"
#include "EILightRadius.h"
#include "EILocalPlayer.h"
#include "EIArtUpscale.h"
#include "EIDisplayTransform.h"
#include "EIMenuGameMode.h"
#include "EIWaterMirror.h"
#include "EIViewTangents.h"
#include "EIUnitView.h"
#include "EIFigureComponent.h"
#include "EIGrass.h"
#include "EIFormats_maplightpass.h"
#include "EIHeroLights.h"
#include "EIQuestLights.h"
#include "EIGraphicsSettings.h"
#include "EIRenderLighting.h"
#include "EIRayShadows.h"
#include "Async/Future.h"
#include "EIGridNav.h"
#include "EIFormats_nav.h"
#include "EIGroundVolumeSpawn.h"
#include "EIArenaHooks.h"
#include "EIUnit.h"
#include "GameFramework/Controller.h"
#include "Components/ActorComponent.h"
#include "EIFormats_gfx.h"
#include "EIFormats_mobimport.h"
#include "EIFormats_surface.h"
#include "EIFormats_codec.h"
#include "EIMods.h"
#include "EIGameData.h"
#include "EIFormats_lights.h"
#include "EIFormats_water.h"
#include "EIFormats_water_mirror.h"
#include "EIFormats_waterfall.h"
#include "EIFormats_transitions.h"
#include "EIFormats_cliffs.h"
#include "EIFormats_leaves.h"
#include "EIDaylightSubsystem.h"

#include "EILever.h"
#include "EIParticles.h"
#include "EILoadingScreen.h"
#include "EILmpWorlds.h"
#include "EITraps.h"
#include "EIScript.h"
#include "EITextureUpload.h"

#include "Async/Async.h"
#include "EIGameMode.h"
#include "StaticMeshResources.h"
#include <algorithm>
#include "Async/ParallelFor.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "EICoopReplica.h"
#include "EngineUtils.h"
#include "EIWaterfalls.h"
#include "EIWaterMist.h"
#include "EIAmbientLife.h"
#include "EISideQuests.h"
#include "EILmp.h"
#include "GameFramework/Character.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EINavAreas.h"
#include "NavAreas/NavArea_Null.h"
#include "EIUnrealConvert.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "HAL/IConsoleManager.h"
#include "PhysicsEngine/BodySetup.h"
#include "RenderUtils.h"
#include "RHIGlobals.h"
#include "EIFormats_contact.h"
#include "VT/RuntimeVirtualTexture.h"
#include "VT/RuntimeVirtualTextureVolume.h"
#include "Components/RuntimeVirtualTextureComponent.h"

#include <cmath>
#include <map>
#include <set>
#include <tuple>

DEFINE_LOG_CATEGORY_STATIC(LogEIMap, Log, All);

#include "EIMapSceneryData.h"
#include "UObject/StrongObjectPtr.h"
#include "EIFormats_catacomb.h"

struct FEIPreparedTerrainAtlas
{
	ei::Image Packed;
	ei::transitions::Field Transitions;
	TWeakObjectPtr<UTexture2D> Texture;
	int32 SourceSize = 0;
	int32 DrawnSize = 0;
	bool bMaterialHeights = false;
	// The transition field and the material heights were prepared (gfx_terrain above Original on SM5); without them
	// the atlas serves only a load that does not ask for them (AUD-896f13a).
	bool bTransitions = true;
	// Load profile (Stats terrain_atlas_*_ms): decode, upscale, material heights, CPU mips, texture.
	double LoadMs = 0, UpscaleMs = 0, HeightsMs = 0, MipsMs = 0, TextureMs = 0, UpscaleLayerMaxMs = 0;
	int32 Layers = 0;
	// Prepared on a worker (LDP-e42b6a8): the drawn albedo waits here until the game thread makes its texture.
	ei::Image PendingDrawn;
	bool bTexturePending = false;
	// gfx_terrain_surface's relief, derived from Packed and the map's ground per slot: the same for every load that
	// shares this atlas (an Autochess match's nine courtyards, CL-574), so it is built once, for these tile types.
	TWeakObjectPtr<UTexture2D> Relief;
	std::vector<int32_t> ReliefTileTypes;
	// Each slot's mean colour (ei::surface::tileMeans of Packed), made by the first load that reads it (CL-620).
	std::vector<float> SlotMeans;
	// The atlases' cliff rules (ei::cliffs::atlasRules), read from the archives by the first load that asks (CL-574).
	TOptional<std::map<int, ei::cliffs::AtlasRules>> CliffRules;
};

// An object texture as FigureMaterial made it: decoded, upscaled, with its mips.
struct FEISharedFigureTexture
{
	TWeakObjectPtr<UTexture2D> Texture;
	bool bMasked = false, bUpscaled = false;
	TWeakObjectPtr<UTexture2D> Detail;
	bool bAuthoredDetail = false;
};

struct FEIMapData
{
	std::string MobFile;
	ei::GameData Game;
	std::unique_ptr<ei::Terrain> Terrain;
	TSharedPtr<FEIPreparedTerrainAtlas> PreparedAtlas;
	// Arena courtyards from the same archives share their objects' textures as they share the atlas (CL-74):
	// each board kept decoding and upscaling the same pictures again, 0.4 s of every board's load.
	TSharedPtr<TMap<FString, FEISharedFigureTexture>> SharedFigureTextures;
	TSet<UMaterialInstanceDynamic*> ReliefMaterials;
	ei::Mob Mob;
	ei::catacomb::Relocations CatacombMoves;
	// The active side quest merged into this zone (SideQuests.spawn_units /
	// add_mob_objects) and its .mob script; empty without one.
	std::string QuestMob, QuestScript;
	// The merged quest and LMP maps' traps: their own map's diplomacy, by NID (their masks; AUD-2446d6f).
	std::map<uint32_t, std::vector<int32_t>> TrapDiplomacy;
	std::vector<std::shared_ptr<ei::FigModel>> Models;
	ei::navheight::Grid QueryHeights;
	FEISceneryBindings Scenery;
	std::map<int64,int64> QueryScriptKeys;
	std::map<int64,ei::navheight::ObjectChange> ScriptSceneChanges;
	std::map<std::string,std::shared_ptr<const ei::FigModel>> QueryModels;
	std::vector<ei::PlacedUnit> Units;
	std::vector<ei::Vec3> PosScratch;
	std::vector<ei::Quat> RotScratch;
};

namespace
{
TAutoConsoleVariable<int32> CVarEIMapLookupCache(TEXT("ei.MapLookupCache"), 1,
	TEXT("Reuse the live campaign map lookup. 0 is the development counterfactual."));
TWeakObjectPtr<UWorld> EIMapLookupWorld;
TWeakObjectPtr<AEIMapActor> EIMapLookupActor;
#if WITH_DEV_AUTOMATION_TESTS
uint64 EIMapLookupTraversals = 0;
#endif
const TCHAR* FigureFoliagePath = TEXT("/Game/EI/M_EIFigureFoliage.M_EIFigureFoliage");
const TCHAR* FigureFoliageStillPath = TEXT("/Game/EI/M_EIFigureFoliageStill.M_EIFigureFoliageStill");
const TCHAR* TerrainPath = TEXT("/Game/EI/M_EITerrain.M_EITerrain");
const TCHAR* WaterPath = TEXT("/Game/EI/M_EIWater.M_EIWater");
const TCHAR* WaterSSRPath = TEXT("/Game/EI/M_EIWaterSSR.M_EIWaterSSR");
const TCHAR* BasinWaterPath = TEXT("/Game/EI/M_EIBasinWater.M_EIBasinWater");
const FName TexParam(TEXT("Tex"));
const FName VillageLightCount(TEXT("VillageLightCount"));
const FName VillageLightTable(TEXT("VillageLightTable"));
// The land light table's leading lamp rows; the rows after them are quest lights (GitHub #293).
const FName LandLampRows(TEXT("LandLampRows"));

double Ms(double Start) { return (FPlatformTime::Seconds() - Start) * 1000.0; }

// The main menu's island loads again on every return to the menu and every campaign switch. Its prepared atlas and
// textures stay in the process (both campaigns' islands, the latest two), so the menu opens without preparing them
// again; nothing else of the map is kept. -EINoMenuMapKeep is the control.
// LDP-1deeccc (owner, Q-132): the last campaign zone is kept the same way, beside the islands, so a quick load, a
// death reload or a return to the zone just left skips its atlas and scenery texture preparation (0.6-0.8 s with HD
// textures; about 40-45 MiB for an HD atlas plus the zone's figure textures). -EINoZoneMapKeep is its control.
// CL-574: the Autochess courtyard takes the zone's place there, so the match that opens from the lobby (another world
// than the mode's landing) does not prepare the landing's courtyard a second time.
constexpr int32 KeptMenuMaps = 2, KeptZoneMaps = 1;
struct FEIKeptMap
{
	TSharedPtr<FEIPreparedTerrainAtlas> Atlas;
	TSharedPtr<TMap<FString, FEISharedFigureTexture>> Figures;
	TArray<TStrongObjectPtr<UTexture2D>> Keep;
	uint64 Used = 0;
};
TMap<FString, FEIKeptMap>& KeptMaps() { static TMap<FString, FEIKeptMap> Maps; return Maps; }
int32 KeptMapUses = 0;

bool KeptMenuKey(const FString& Key) { return Key.StartsWith(TEXT("menu|")); }

bool ObjectReliefEnabled()
{
	return GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5 && EIGraphicsSettings::On("gfx_materials")
		&& !FParse::Param(FCommandLine::Get(), TEXT("EINoObjectRelief"));
}

FString KeptMapKey(const FString& MapName, const std::string& Root)
{
	const bool bMenu = MapName.StartsWith(TEXT("zonemainmenu"), ESearchCase::IgnoreCase);
	if (FParse::Param(FCommandLine::Get(), bMenu ? TEXT("EINoMenuMapKeep") : TEXT("EINoZoneMapKeep")))
		return FString();
	// Art the upscaler is still writing would change what the map draws.
	const EIArtUpscale::FProgress Art = EIArtUpscale::Progress();
	if (Art.bRunning) return FString();
	// A mounted mod may replace the map's land or figure textures.
	return FString::Printf(TEXT("%s|%s|%s|%d|%d|%d|%d|%d|%d|%llu"), bMenu ? TEXT("menu") : TEXT("zone"), UTF8_TO_TCHAR(Root.c_str()),
		*MapName.ToLower(), EIArtUpscale::Enabled() ? 1 : 0, EIArtUpscale::TextureLimit(), Art.Processed, ObjectReliefEnabled() ? 1 : 0,
		EIGraphicsSettings::On("gfx_hd_textures") ? 1 : 0, FParse::Param(FCommandLine::Get(), TEXT("EINoHDTextures")) ? 1 : 0,
		static_cast<unsigned long long>(EIMods::MountRevision()));
}

enum class ETerrainPattern { Normal, Cellular, Foam };

UTexture2D* TerrainPattern(ETerrainPattern Pattern, int32 Size, int32 Cells, int32 Octaves, float Bump,
	uint32 Seed, int32& Built, double& BuildMs)
{
	// These repeating textures depend only on their generator inputs (constants: six patterns, a few MB), so they
	// stay rooted for the process: a weak cache lost them to every travel garbage collection and each zone load
	// generated them again on the game thread (load audit, third sweep).
	using FKey = std::tuple<ETerrainPattern, int32, int32, int32, float, uint32>;
	static std::map<FKey, TWeakObjectPtr<UTexture2D>> Cached;
	auto& Entry = Cached[{Pattern, Size, Cells, Octaves, Bump, Seed}];
	if (UTexture2D* Existing = Entry.Get()) return Existing;

	const double Start = FPlatformTime::Seconds();
	ei::Image Image;
	switch (Pattern)
	{
	case ETerrainPattern::Normal:
		Image = ei::gfx::noiseNormalMap(Size, Cells, Octaves, Bump, Seed);
		break;
	case ETerrainPattern::Cellular:
		Image = ei::gfx::cellularPattern(Size, Cells, Seed);
		break;
	case ETerrainPattern::Foam:
		Image = ei::gfx::normalizedNoiseMap(Size, Cells, Octaves, Seed);
		break;
	}
	ei::mmp::generateMips(Image);
	UTexture2D* Texture = EIUnreal::MakeTexture(Image, false, false);
	if (Texture) Texture->AddToRoot();
	Entry = Texture;
	++Built;
	BuildMs += Ms(Start);
	return Texture;
}

// The texture of an atlas a worker prepared: UObjects are made on the game thread.
void FinishTerrainAtlasTexture(FEIPreparedTerrainAtlas& Out)
{
	if (!Out.bTexturePending) return;
	const double Step = FPlatformTime::Seconds();
	Out.Texture = EIUnreal::MakeTexture(Out.PendingDrawn.valid() ? Out.PendingDrawn : Out.Packed, true, true, true, false);
	Out.PendingDrawn = ei::Image();
	Out.bTexturePending = false;
	Out.TextureMs = Ms(Step);
}

// bMakeTexture false: everything but the texture, on any thread (the new campaign's start zone under the intro film).
void PrepareTerrainAtlas(FEIPreparedTerrainAtlas& Out, const ei::GameData& Game, const ei::Terrain& Terrain,
	int32 AtlasCount, double& TransitionBuildMs, bool bTransitions, bool bMakeTexture = true)
{
	double Step = FPlatformTime::Seconds();
	std::vector<ei::Image> Atlases(size_t(FMath::Max(0, Terrain.texturesCount)));
	ParallelFor(int32(Atlases.size()), [&](int32 I)
	{
		char Name[96];
		std::snprintf(Name, sizeof Name, "%s%03d", Terrain.prefix.c_str(), I);
		Atlases[size_t(I)] = Game.loadImage(Name);
	});
	// Keep a texture pack's larger atlases. The material samples in normalised UVs.
	const int32 AtlasSource = Out.SourceSize = EIUnreal::FitAtlasesToSource(Atlases, Terrain.textureSize);
	Out.Packed = EIUnreal::PackAtlasesVertically(Atlases, AtlasSource);
	// GH-344. Filter only the visible 48/64 of each tile. Keep the decoded inputs intact for
	// the neural cache, whose keys are hashes of the complete original images.
	ei::surface::extendTileEdges(Out.Packed);
	Out.LoadMs = Ms(Step);
	Step = FPlatformTime::Seconds();
	// Only the drawn albedo grows. Relief, tile means and water colours use Packed.
	ei::Image Drawn;
	const bool bSharperArt = EIArtUpscale::Enabled();
	const bool bLegacyHD = !bSharperArt && Terrain.textureSize > 0 && ei::surface::upscaleAtlases(
		!FParse::Param(FCommandLine::Get(), TEXT("EINoHDTextures")) && EIGraphicsSettings::On("gfx_hd_textures"), AtlasSource, Terrain.textureSize);
	const int32 ArtLimit = EIArtUpscale::TextureLimit();
	// CL-200: a texture pack's HD land atlases are drawn as they are by both upscalers (terrain.gd), not doubled.
	const bool bSharperAtlas = bSharperArt && ei::surface::upscaleAtlases(true, AtlasSource, Terrain.textureSize)
		&& int64(AtlasSource) * 2 * AtlasCount <= ArtLimit;
	if (bSharperAtlas || bLegacyHD)
	{
		// Each layer upscales on its own worker (the atlas took 3 to 6 s of a courtyard's first load in one thread).
		std::vector<ei::Image> Larger(Atlases.size());
		std::vector<double> LayerMs(Atlases.size(), 0.0);
		ParallelFor(int32(Atlases.size()), [&](int32 I)
		{
			const double LayerStart = FPlatformTime::Seconds();
			ON_SCOPE_EXIT { LayerMs[size_t(I)] = Ms(LayerStart); };
			if (bSharperAtlas) Larger[size_t(I)] = EIArtUpscale::Resolve(Atlases[size_t(I)], false, ArtLimit);
			else ei::surface::extendTileEdges(Atlases[size_t(I)]); // before the legacy resampler
		});
		// Legacy HD: every layer's row bands share one ParallelFor (ei::surface::Upscaler2x). Per layer in one task,
		// a 512 px zone1 layer took ~300 ms, and threads of its own started inside the workers were starved.
		if (bLegacyHD)
		{
			const double LegacyStart = FPlatformTime::Seconds();
			constexpr int32 Bands = 32;
			std::vector<TUniquePtr<ei::surface::Upscaler2x>> Up(Atlases.size());
			for (size_t I = 0; I < Atlases.size(); ++I)
			{
				if (!Larger[I].valid() && Atlases[I].valid()) Up[I] = MakeUnique<ei::surface::Upscaler2x>(Atlases[I], false);
			}
			ParallelFor(int32(Atlases.size()) * Bands, [&](int32 Job)
			{
				ei::surface::Upscaler2x* U = Up[size_t(Job / Bands)].Get();
				if (!U) return;
				const int32 Band = Job % Bands, Rows = U->rows();
				U->run(Rows * Band / Bands, Rows * (Band + 1) / Bands);
			});
			for (size_t I = 0; I < Atlases.size(); ++I)
			{
				if (Up[I]) Larger[I] = Up[I]->take();
			}
			const double LegacyMs = Ms(LegacyStart);
			for (double& L : LayerMs) L = FMath::Max(L, LegacyMs);
		}
		for (const double L : LayerMs) Out.UpscaleLayerMaxMs = FMath::Max(Out.UpscaleLayerMaxMs, L);
		bool bAllReady = true, bHasArt = false;
		for (size_t I = 0; I < Atlases.size(); ++I)
		{
			bAllReady &= !Atlases[I].valid() || Larger[I].valid();
			bHasArt |= Larger[I].valid();
		}
		if (bHasArt && bAllReady)
		{
			Drawn = EIUnreal::PackAtlasesVertically(Larger, AtlasSource * 2);
			ei::surface::extendTileEdges(Drawn);
		}
	}
	Out.UpscaleMs = Ms(Step);
	const double TransitionStart = FPlatformTime::Seconds();
	// AUD-896f13a: Original terrain (and the mobile shader) draws the plain tile and reads only the tile grid; the
	// classification and the material heights are prepared only for the enhanced modes, as terrain.gd's gates.
	Out.bTransitions = bTransitions;
	const auto AtlasRules = bTransitions ? ei::transitions::atlasRules(Game, Terrain) : std::map<int, ei::transitions::Signatures>{};
	Out.Transitions = bTransitions ? ei::transitions::build(Terrain, AtlasRules) : ei::transitions::tiles(Terrain);
	TransitionBuildMs = Ms(TransitionStart);
	Step = FPlatformTime::Seconds();
	Out.bMaterialHeights = bTransitions && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5
		&& ei::transitions::encodeMaterialHeights(Out.Packed, Terrain.tileTypes, AtlasRules, Out.Transitions.donors);
	if (Drawn.valid())
	{
		if (Out.bMaterialHeights)
			ei::transitions::encodeMaterialHeights(Drawn, Terrain.tileTypes, AtlasRules, Out.Transitions.donors);
	}
	Out.HeightsMs = Ms(Step);
	Step = FPlatformTime::Seconds();
	ei::mmp::generateMips(Out.Packed);
	if (Drawn.valid())
	{
		if (bSharperAtlas) ei::surface::authoredMips2x(Drawn, Out.Packed, false);
		else ei::mmp::generateMips(Drawn);
	}
	Out.MipsMs = Ms(Step);
	Out.DrawnSize = Drawn.valid() ? AtlasSource * 2 : AtlasSource;
	Out.PendingDrawn = std::move(Drawn);
	Out.bTexturePending = true;
	if (bMakeTexture) FinishTerrainAtlasTexture(Out);
}

// LDP-e42b6a8 (owner, Q-92): a new campaign's start-zone atlas is prepared on a worker while the intro film plays;
// the zone's LoadMap takes it (waiting for the worker under the loading cover if the film was skipped early) and
// makes only its texture. -EINoStartPrefetch is the control.
struct FEIAtlasPrefetch
{
	FString Key;
	bool bTransitions = true;
	double StartedAt = 0.0;
	TFuture<TSharedPtr<FEIPreparedTerrainAtlas>> Result;
};
TOptional<FEIAtlasPrefetch>& AtlasPrefetch() { static TOptional<FEIAtlasPrefetch> Prefetch; return Prefetch; }
}

AEIMapActor::AEIMapActor()
{
	// Spawning/loading another map can change iterator order (including reused
	// object slots). Re-resolve once; do not assume there is only one map.
	EIMapLookupWorld.Reset();
	EIMapLookupActor.Reset();
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Static);
	RootComponent = Root;
}

void AEIMapActor::EndPlay(const EEndPlayReason::Type Reason)
{
	if (IsValid(GroundVolume) && GroundVolume->GetOwner() == this) GroundVolume->Destroy();
	GroundVolume = nullptr;
	// terrain.gd frees the reflection with its terrain (AUD-28b5fa1).
	if (AEIWaterMirror* Mirror = WaterMirror.Get(); IsValid(Mirror) && Mirror->GetOwner() == this) Mirror->Destroy();
	WaterMirror = nullptr;
	// Levers and gates are actors of their own that the engine does not destroy with their owner: a map discarded in a
	// living world (the co-op baseline rollback) left them colliding and pickable (AUD-d6dbc1f).
	// The table is emptied first: a lever's EndPlay would otherwise record its removal as a scene change of this map.
	TMap<int64, TObjectPtr<AEILever>> Owned = MoveTemp(Levers);
	Levers.Reset();
	for (const TPair<int64, TObjectPtr<AEILever>>& Entry : Owned)
	{
		if (AEILever* Lever = Entry.Value.Get(); IsValid(Lever) && Lever->GetOwner() == this) Lever->Destroy();
	}
	Super::EndPlay(Reason);
}

void AEIMapActor::UpdateLandSun()
{
	UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this);
	const ei::Terrain* Terrain = Data && Data->Terrain ? Data->Terrain.get() : nullptr;
	// Caves too: the remake's tracer takes the land's own shadow from its cached per-vertex field in every zone
	// (path_trace.hlsl terrain_sun_visibility), and it has the same 0.00465 sun everywhere (scene_raytrace.gd _frame).
	// Without it the steep walls of a cave shadowed themselves in hard triangles.
	const bool bSampled = EIRenderLighting::EffectiveMode() > 0;
	// The raster light as well: in the sun's shadow map the land shadowed itself per pixel, and every triangle of a
	// low wall stood out as a hard dark wedge (zone14 and zone11, 2026-11-12). The field's shadow has no such edge.
	// Boards (a scene override) and phones keep the map.
	const bool bRasterField = D && D->bRasterLit && !D->HasSceneOverride() && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
	const bool bOn = D && D->IsRunning() && Terrain && !Terrain->heights.empty() && (bSampled || bRasterField);
	// A cave's water keeps the engine's light (bSampledWater in the water's own setup).
	const bool bSampledWater = bOn && bSampled && !D->bCave;
	// Development: -EILandSun=none shows the land without its own shadow, =cast lets it cast exact traced rays
	// instead of the field.
	static const int32 LandSunMode = []
	{
		FString Value;
		FParse::Value(FCommandLine::Get(), TEXT("EILandSun="), Value);
		return Value == TEXT("none") ? 1 : Value == TEXT("cast") ? 2 : 0;
	}();
	// Under the field the land casts no traced sun shadow of its own: objects still do, exactly.
	const bool bFieldOwnsLand = bOn && LandSunMode != 2;
	if (bLandCastsSun == bFieldOwnsLand)
	{
		bLandCastsSun = !bFieldOwnsLand;
		for (const TWeakObjectPtr<UStaticMeshComponent>& Part : LandParts)
		{
			if (UStaticMeshComponent* C = Part.Get())
			{
				C->SetCastShadow(bLandCastsSun);
			}
		}
	}
	if (!bOn || LandSunMode != 0)
	{
		UpdateWaterSun(bSampledWater, false, FLinearColor::Black);
		if (bLandSunShown)
		{
			bLandSunShown = false;
			if (D) D->SetLandSun(nullptr, FLinearColor::Black);
			if (TerrainMaterial) TerrainMaterial->SetVectorParameterValue(TEXT("LandSunSize"), FLinearColor::Transparent);
		}
		return;
	}
	const int32 W = Terrain->gridWidth(), H = int32(Terrain->heights.size()) / FMath::Max(W, 1);
	if (!LandSunTexture)
	{
		LandSunTexture = UTexture2D::CreateTransient(W, H, PF_G16R16F);
		if (!LandSunTexture) return;
		LandSunTexture->SRGB = false;
		LandSunTexture->Filter = TF_Bilinear;
		LandSunTexture->AddressX = LandSunTexture->AddressY = TA_Clamp;
		LandSunTexture->CompressionSettings = TC_HDR;
		LandSunTexture->UpdateResource();
		Textures.Add(LandSunTexture);
		LandSunHeights = MakeShared<std::vector<float>>(Terrain->heights);
		LandSunHighest = *std::max_element(LandSunHeights->begin(), LandSunHeights->end());
	}
	const bool bFirst = LandSunTurn < 0;
	if (!LandSunJob.IsValid() && LandSunTurn != D->SunTurns)
	{
		LandSunTurn = D->SunTurns;
		const FVector Travel = D->SunRotation.Vector();
		const std::array<float, 3> ToSun{float(-Travel.X), float(Travel.Y), float(-Travel.Z)};  // EI axes
		LandSunJob = Async(EAsyncExecution::ThreadPool, [Heights = LandSunHeights, W, H, Highest = LandSunHighest, ToSun]()
		{
			TSharedPtr<std::vector<float>> Out = MakeShared<std::vector<float>>(Heights->size(), 1.0f);
			constexpr int32 Band = 32;
			ParallelFor((H + Band - 1) / Band, [&](int32 I)
			{
				ei::gfx::landSunVisibility(Heights->data(), W, H, Highest, ToSun, Out->data(), I * Band, FMath::Min(H, (I + 1) * Band));
			});
			return Out;
		});
		if (bFirst)
		{
			LandSunJob.Wait();  // the first frame has no field to keep showing
		}
	}
	if (LandSunJob.IsValid() && LandSunJob.IsReady())
	{
		const double T0 = FPlatformTime::Seconds();
		const TSharedPtr<std::vector<float>> Field = LandSunJob.Get();
		LandSunJob = {};
		FFloat16* Texels = static_cast<FFloat16*>(FMemory::Malloc(size_t(W) * H * 2 * sizeof(FFloat16)));
		for (size_t I = 0; I < Field->size(); ++I)
		{
			Texels[I * 2] = (*Field)[I];
			Texels[I * 2 + 1] = (*LandSunHeights)[I];
		}
		FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, W, H);
		LandSunTexture->UpdateTextureRegions(0, 1, Region, W * 2 * sizeof(FFloat16), 2 * sizeof(FFloat16), reinterpret_cast<uint8*>(Texels), [](uint8* Bytes, const FUpdateTextureRegion2D* Regions)
			{
				FMemory::Free(Bytes);
				delete Regions;
			});
		Stats.Add(TEXT("land_sun_upload_ms"), Ms(T0));
		Stats.Add(TEXT("land_sun_updates"), Stats.FindRef(TEXT("land_sun_updates")) + 1);
	}
	const FVector Origin = bArenaCoordinates ? GetActorLocation() : FVector::ZeroVector;
	const FLinearColor Size(float(W), float(H), float(Origin.X), float(Origin.Y));
	if (!bLandSunShown)
	{
		bLandSunShown = true;
		D->SetLandSun(LandSunTexture, Size);
		// GH-204: the land's raster response and the sun's light function use the same visibility.
		if (TerrainMaterial)
		{
			TerrainMaterial->SetTextureParameterValue(TEXT("LandSun"), LandSunTexture);
			TerrainMaterial->SetVectorParameterValue(TEXT("LandSunSize"), Size);
		}
	}
	UpdateWaterSun(bSampledWater, true, Size);
}

// CL-709: switching between desktop raster and PT can keep the same land field.
void AEIMapActor::UpdateWaterSun(bool bSampledWater, bool bShowField, const FLinearColor& Size)
{
	if (bWaterSampled != bSampledWater)
	{
		bWaterSampled = bSampledWater;
		// Water stays out of the remake's tracer and carries its own light (WaterLight): the sun's specular
		// lobe, which the land needs, drew a white disc on calm water at dusk.
		for (const TPair<int32, TArray<TWeakObjectPtr<UStaticMeshComponent>>>& Parts : WaterParts)
		{
			for (const TWeakObjectPtr<UStaticMeshComponent>& Part : Parts.Value)
			{
				if (UStaticMeshComponent* C = Part.Get())
				{
					C->SetLightingChannels(!bSampledWater, bSampledWater, !bSampledWater);
				}
			}
		}
	}
	const bool bBind = bSampledWater && bShowField;
	if (!WaterMaterial || bBind == bWaterSunShown) return;
	bWaterSunShown = bBind;
	if (bBind) WaterMaterial->SetTextureParameterValue(TEXT("LandSun"), LandSunTexture);
	WaterMaterial->SetVectorParameterValue(TEXT("LandSunSize"), bBind ? Size : FLinearColor::Black);
}

void AEIMapActor::SetWaveWind(const ei::Vec3& Direction, float Strength)
{
	// Keep the clock and the contact surface's live State while the wind turns.
	Waves.setWind(Direction, Strength);
	if (bVertexWaves && WaterMaterial)
	{
		WaterMaterial->SetScalarParameterValue(TEXT("WaveAmplitude"), Waves.amplitude);
		WaterMaterial->SetScalarParameterValue(TEXT("WaveForce"), Waves.force);
		WaterMaterial->SetVectorParameterValue(TEXT("Gradient"), FLinearColor(Waves.gradX, Waves.gradY, 0.0f, 0.0f));
	}
}

void AEIMapActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UpdateLandSun();
	// terrain.gd _update_wave_parameters: the phase steps once a tick; the sideways sway follows the fractional tick
	// count. The clock runs whatever the option, as ambient life reads it (AUD-f804730).
	Waves.advance(DeltaSeconds);
	if (bVertexWaves && WaterMaterial)
	{
		WaterMaterial->SetScalarParameterValue(TEXT("WaveTicks"), float(Waves.timeTicks()));
		if (Waves.ticks != ShownWaveTick)
		{
			ShownWaveTick = Waves.ticks;
			WaterMaterial->SetScalarParameterValue(TEXT("WavePhase"), Waves.phase);
		}
		// GitHub #236: the animated liquid tiles step on the same map tick (game.exe 0x6cb1a0 -> 0x6c3e40).
		if (!TileAnim.empty() && Waves.ticks != TileAnimTick)
		{
			bool bChanged = false;
			for (int32 T = FMath::Max(TileAnimTick + 1, Waves.ticks - 30); T <= Waves.ticks; ++T)
			{
				bChanged |= ei::water::stepTileAnim(TileAnim, T);
			}
			TileAnimTick = Waves.ticks;
			if (bChanged) UploadTileFrames();
		}
		++WaveUpdates;
	}
	UpdateLights(DeltaSeconds);
	UpdateContacts(DeltaSeconds);
	UpdateSoftGround();
	// gfx_caustics: the sun's strength, the luminance of the hour's [sunlight].
	if (TerrainMaterial && CausticTiles > 0)
	{
		const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this);
		CausticSun = D && D->IsRunning() ? ei::water::causticSun(D->SunColor) : 0.0f;
		TerrainMaterial->SetScalarParameterValue(TEXT("CausticSun"), CausticSun);
	}
	// The bed under liquids (ei::water::bedLight): the light's vertical part
	// squared, from the hour's light direction (noon 0.75).
	if (TerrainMaterial)
	{
		const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this);
		const float Z = D && D->IsRunning() ? ei::daylight::sunDirection(D->ShownHour, D->bCave).z : -0.8660254f;
		// The remake's traced land takes max(1 - k, 0) on all its light (scene_raytrace_shader.gd
		// CAPTURE and LIGHT), not the sun's 1 - Lz^2 k.
		const bool bSampledLand = EIRenderLighting::EffectiveMode() > 0;
		// CL-486: raster land takes it too (ei::water::bedSunUp2); -EIBedSunOnly is the old raster rule.
		static const bool bSunOnly = FParse::Param(FCommandLine::Get(), TEXT("EIBedSunOnly"));
		TerrainMaterial->SetScalarParameterValue(TEXT("BedSunUp2"), bSampledLand ? 1.0f : ei::water::bedSunUp2(Z, bSunOnly));
		// path_trace.hlsl terrain_material: a dielectric of F0 0.04 (specular 0.5) at every hit.
		TerrainMaterial->SetScalarParameterValue(TEXT("DrySpecular"), bSampledLand ? 0.5f : 0.1f);
		// Godot's land has no wall field in its normal (terrain_cliff_shader.gd), raster or traced: only the old summed
		// Lumen light, clamped, needed it. Under the raster light it put 83 on rock Godot shows at 66.
		TerrainMaterial->SetScalarParameterValue(TEXT("WallNormal"), bSampledLand || (D && D->bRasterLit) ? 0.0f : 1.0f);
		// ei::gfx::arenaLight on the land (LAND_RASTER_HLSL).
		const bool bRaster = D && D->IsRunning() && D->bRasterLit;
		const ei::Vec3 Travel = D && D->IsRunning() ? ei::daylight::sunDirection(D->ShownHour, D->bCave) : ei::Vec3{0.0f, 0.0f, -1.0f};
		const FEIDaylightScene ArenaScene;
		TerrainMaterial->SetVectorParameterValue(TEXT("ArenaToSun"), !bRaster ? FLinearColor::Transparent : D->HasSceneOverride()
			? FLinearColor(ArenaScene.ToSun[0], -ArenaScene.ToSun[1], ArenaScene.ToSun[2], D->RasterUp) : FLinearColor(-Travel.x, Travel.y, -Travel.z, D->RasterUp));
		// ei::gfx::TracedReliefSwing: under sampled lighting the wall ridges keep to a share of the sun's n.L
		// (-EICliffReliefSwing=<0..1>, -EICliffReliefGround=<0..1> for development; a swing of 0 leaves them as the remake's).
		static const float ReliefSwing = []
		{
			float Value = ei::gfx::TracedReliefSwing;
			FParse::Value(FCommandLine::Get(), TEXT("EICliffReliefSwing="), Value);
			return Value;
		}();
		static const float ReliefGround = []
		{
			float Value = ei::gfx::TracedReliefGround;
			FParse::Value(FCommandLine::Get(), TEXT("EICliffReliefGround="), Value);
			return Value;
		}();
		TerrainMaterial->SetVectorParameterValue(TEXT("CliffReliefSun"), !bSampledLand ? FLinearColor::Transparent : D && D->HasSceneOverride()
			? FLinearColor(ArenaScene.ToSun[0], -ArenaScene.ToSun[1], ArenaScene.ToSun[2], ReliefSwing) : FLinearColor(-Travel.x, Travel.y, -Travel.z, ReliefSwing));
		TerrainMaterial->SetScalarParameterValue(TEXT("CliffReliefGround"), bSampledLand && ReliefSwing > 0.0f ? ReliefGround : 1.0f);
		TerrainMaterial->SetVectorParameterValue(TEXT("ArenaSunLight"), bRaster ? FLinearColor(D->SunColor.r, D->SunColor.g, D->SunColor.b) : FLinearColor::Transparent);
		TerrainMaterial->SetVectorParameterValue(TEXT("ArenaAmbientLight"), bRaster ? FLinearColor(D->AmbientColor.r, D->AmbientColor.g, D->AmbientColor.b, D->RasterShadow) : FLinearColor::Transparent);
		TerrainMaterial->SetScalarParameterValue(TEXT("ArenaRadiance"), bRaster ? EIFullLight() / UE_PI : 0.0f);
		// LumenSkyOver is the sky Lumen lets leak back in; a phone has no Lumen, and the extra sky darkened its land.
		const bool bLumenSky = GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
		TerrainMaterial->SetScalarParameterValue(TEXT("LandSkyOver"), bRaster && bLumenSky && !D->HasSceneOverride() ? ei::gfx::LumenSkyOver : 0.0f);
	}
	if (WaterMaterial)
	{
		const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this);
		WaterMaterial->SetVectorParameterValue(TEXT("SkyReflect"), D && D->IsRunning() ? D->WaterSkyReflection : FLinearColor::Black);
		// WATER_FX_SHADER's Mirror reflects on a calmer surface and lights the level one. The
		// mode can change in play.
		WaterMaterial->SetScalarParameterValue(TEXT("RippleShade"), EIRenderLighting::EffectiveMode() > 0 ? 0.25f : 1.0f);
		// The original diffuse the wave specular joins (light_code ei_draw_colour):
		// [ambient] and [sunlight] x N.L for the level surface, file values.
		if (D && D->IsRunning())
		{
			const float Up = FMath::Max(0.0f, -ei::daylight::sunDirection(D->ShownHour, D->bCave).z);
			const ei::daylight::Rgb& A = D->AmbientColor;
			const ei::daylight::Rgb& Sun = D->SunColor;
			WaterMaterial->SetVectorParameterValue(TEXT("LightAmbient"), FLinearColor(A.r, A.g, A.b));
			WaterMaterial->SetVectorParameterValue(TEXT("LightSun"), FLinearColor(Sun.r * Up, Sun.g * Up, Sun.b * Up));
			// Water is not in the remake's traced receivers (scene_raytrace_shader.gd applicable): it keeps
			// the original display-space light, shown as emission (WaterEmit): off the sun's light channel the
			// engine's sky alone gave deep water 24 48 63 against 33 61 80, whatever it was divided by.
			const ei::daylight::Rgb& K = D->SkyColor;
			const ei::gfx::PathSky Path = ei::gfx::pathSky({Sun.r, Sun.g, Sun.b}, {A.r, A.g, A.b}, {K.r, K.g, K.b});
			const bool bSampledWater = EIRenderLighting::EffectiveMode() > 0 && !D->bCave;
			const FVector2D MapSize = SizeEI();
			const bool bOpenMap = !bArenaCoordinates && !D->bCave && !MapSize.IsZero();
			const float FogBand = D->MenuBorderM > 0.0f ? D->MenuBorderM : ei::gfx::BorderFog;
			WaterMaterial->SetVectorParameterValue(TEXT("WaterReflectionBounds"),
				bOpenMap ? FLinearColor(MapSize.X, MapSize.Y, FogBand + 1.0f, D->MenuBorderM > 0.0f ? 1.0f : 4.0f)
					: FLinearColor::Transparent);
			// The raster light: what the engine multiplies a level surface by (lin(d)), so that its shadows halve the
			// display colour as gfx.gd light() does. The tracer's water takes no engine light and shows its own.
			const auto Decoded = [](float V) { return ei::lights::srgbToLinear(FMath::Min(V, 1.0f)); };
			const auto& Fog = D->FogColor;
			WaterMaterial->SetVectorParameterValue(TEXT("WaterRimFog"),
				FLinearColor(Decoded(Fog[0]), Decoded(Fog[1]), Decoded(Fog[2])) * (EIFullLight() / UE_PI));
			// CL-136: the water turns to the fog before the view's far plane cuts it off in a straight line.
			WaterMaterial->SetScalarParameterValue(TEXT("WaterFarPlane"), UEILocalPlayer::FarPlaneCm());
			const auto RasterWater = [&](float SunC, float AmbC) { return Decoded(FMath::Max(AmbC, SunC * D->RasterUp)); };
			const FLinearColor WaterLight = bSampledWater
				? FLinearColor(Path.sun[0] * Up + Path.fill[0], Path.sun[1] * Up + Path.fill[1], Path.sun[2] * Up + Path.fill[2])
				: D->bRasterLit ? FLinearColor(RasterWater(Sun.r, A.r), RasterWater(Sun.g, A.g), RasterWater(Sun.b, A.b)) * ei::gfx::LumenWaterOver : FLinearColor::Black;
			WaterMaterial->SetVectorParameterValue(TEXT("WaterLight"), WaterLight);
			WaterMaterial->SetVectorParameterValue(TEXT("WaterEmit"), bSampledWater ? WaterLight * (EIFullLight() / UE_PI) : FLinearColor::Black);
			// The glint (ei::water::glint): towards the light, Unreal space, and
			// the light's colour min(sun, 1) in linear light.
			const ei::Vec3 Travel = ei::daylight::sunDirection(D->ShownHour, D->bCave);
			WaterMaterial->SetVectorParameterValue(TEXT("GlintLight"), FLinearColor(-Travel.x, Travel.y, -Travel.z));
			// -EIGlintBoost=<k> scales it for look checks (where the glint lands).
			static const float GlintBoost = [] { float K = 1.0f; FParse::Value(FCommandLine::Get(), TEXT("EIGlintBoost="), K); return K; }();
			WaterMaterial->SetVectorParameterValue(TEXT("GlintColour"), FLinearColor(ei::lights::srgbToLinear(FMath::Min(Sun.r, 1.0f)),
				ei::lights::srgbToLinear(FMath::Min(Sun.g, 1.0f)), ei::lights::srgbToLinear(FMath::Min(Sun.b, 1.0f))) * GlintBoost);
		}
	}
	if (UnitInstances.IsEmpty())
	{
		return;
	}
	AnimTime += DeltaSeconds;
	const double T0 = FPlatformTime::Seconds();
	AnimateUnits(AnimTime);
	AnimMs += Ms(T0);
	++AnimFrames;
	Stats.Add(TEXT("anim_update_ms_mean"), AnimMs / AnimFrames);
}

void AEIMapActor::UnitPoses(float Time, TArray<TArray<FTransform>>& PoseRot)
{
	const std::vector<ei::PlacedUnit>& Units = Data->Units;
	PoseRot.SetNum(int32(Units.size()));
	for (int32 U = 0; U < int32(Units.size()); ++U)
	{
		const ei::PlacedUnit& Unit = Units[U];
		ei::anim::pose(*Unit.model, Unit.parent, Unit.bone, Unit.idle.empty() ? nullptr : &Unit.idle, Time, Unit.heightK,
			Data->PosScratch, Data->RotScratch);
		TArray<FTransform>& Out = PoseRot[U];
		Out.SetNum(int32(Data->PosScratch.size()));
		for (int32 L = 0; L < Out.Num(); ++L)
		{
			const ei::Vec3 R = ei::rotate(Unit.rotation, Data->PosScratch[L]);
			const ei::Vec3 At{Unit.origin.x + R.x, Unit.origin.y + R.y, Unit.origin.z + R.z};
			Out[L] = FTransform(EIUnreal::Rot(ei::anim::mul(Unit.rotation, Data->RotScratch[L])), EIUnreal::PosD(At));
		}
	}
}

void AEIMapActor::AnimateUnits(float Time)
{
	// One pose per unit, then every instance of every group in order.
	TArray<TArray<FTransform>> PoseRot;
	UnitPoses(Time, PoseRot);
	TArray<FTransform> Batch;
	int32 Start = 0;
	while (Start < UnitInstances.Num())
	{
		const int32 Group = UnitInstances[Start].Group;
		Batch.Reset();
		int32 End = Start;
		for (; End < UnitInstances.Num() && UnitInstances[End].Group == Group; ++End)
		{
			Batch.Add(PoseRot[UnitInstances[End].Unit][UnitInstances[End].Link]);
		}
		UnitGroups[Group]->BatchUpdateInstancesTransforms(0, Batch, true, true, false);
		Start = End;
	}
}

void AEIMapActor::UploadTileFrames()
{
	if (!TileFrameTexture || TileAnim.empty()) return;
	const std::vector<uint8_t> Texels = ei::water::tileAnimTexels(TileAnim);
	// The render thread copies the texels later: hand it its own copy.
	uint8* Copy = static_cast<uint8*>(FMemory::Malloc(Texels.size()));
	FMemory::Memcpy(Copy, Texels.data(), Texels.size());
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, uint32(TileAnim.width), uint32(TileAnim.height));
	TileFrameTexture->UpdateTextureRegions(0, 1, Region, uint32(TileAnim.width) * 2, 2, Copy,
		[](uint8* Data, const FUpdateTextureRegion2D* Regions) { FMemory::Free(Data); delete Regions; });
	++TileFrameUploads;
}

void AEIMapActor::SetWaterScreenSpaceReflections(bool bOn)
{
	if (!WaterMaterial || bWaterSSR == bOn) return;
	UMaterialInterface* NewBase = Base(bOn ? WaterSSRPath : WaterPath);
	if (!NewBase) return;
	UMaterialInstanceDynamic* Old = WaterMaterial;
	UMaterialInstanceDynamic* New = UMaterialInstanceDynamic::Create(NewBase, this);
	New->CopyParameterOverrides(Old);
	TInlineComponentArray<UMeshComponent*> Parts(this);
	for (UMeshComponent* Part : Parts)
	{
		for (int32 I = 0; I < Part->GetNumMaterials(); ++I)
		{
			if (Part->GetMaterial(I) == Old) Part->SetMaterial(I, New);
		}
	}
	OtherMaterials.Remove(Old);
	OtherMaterials.Add(New);
	WaterMaterial = New;
	bWaterSSR = bOn;
	++WaterMaterialSwaps;
}

void AEIMapActor::SetWaterMirrorStrength(bool bOn)
{
	if (!WaterMaterial || bWaterMirrorStrength == bOn) return;
	using namespace ei::watermirror;
	WaterMaterial->SetVectorParameterValue(TEXT("MirrorSpecular"), bOn
		? FLinearColor(mirrorSpecular(WaterSpecular), mirrorSpecular(BogSpecular), 1.0f, 0.0f)
		: FLinearColor(WaterSpecular, BogSpecular, 0.0f, 0.0f));
	bWaterMirrorStrength = bOn;
}

UMaterialInterface* AEIMapActor::Base(const TCHAR* Path) const
{
	UMaterialInterface* M = LoadObject<UMaterialInterface>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!M)
	{
		UE_LOG(LogEIMap, Warning, TEXT("Missing %s; run Scripts/create_assets.py. Using the default material."), Path);
		M = UMaterial::GetDefaultMaterial(MD_Surface);
	}
	return M;
}

UMaterialInstanceDynamic* AEIMapActor::FigureMaterial(const FString& Texture)
{
	if (EIServer::Requested()) return nullptr;
	if (TObjectPtr<UMaterialInstanceDynamic>* Found = FigureMaterials.Find(Texture))
	{
		return *Found;
	}
	UTexture2D* SharedTexture = nullptr;
	UTexture2D* Detail = nullptr;
	FPreparedImage Prepared;
	if (const FEISharedFigureTexture* Shared = Data && Data->SharedFigureTextures ? Data->SharedFigureTextures->Find(Texture) : nullptr; Shared && Shared->Texture.IsValid())
	{
		SharedTexture = Shared->Texture.Get();
		Prepared.bMasked = Shared->bMasked;
		Prepared.bUpscaled = Shared->bUpscaled;
		Detail = Shared->Detail.Get();
		Prepared.bAuthoredDetail = Shared->bAuthoredDetail;
		++SharedTextureUses;
	}
	else
	{
		if (!PreparedImages.Contains(Texture))
		{
			PrepareFigureImages({Texture});
		}
		Prepared = PreparedImages.FindAndRemoveChecked(Texture);
	}
	const ei::Image& Image = Prepared.Image;
	const bool bMasked = Prepared.bMasked;
	UpscaledTextures += Prepared.bUpscaled ? 1 : 0;
	UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base(bMasked ? EIUnreal::FigureMaskedPath : EIUnreal::FigureOpaquePath), this);
	if (SharedTexture || Image.valid())
	{
		// figure.gd albedo_tex is filter_linear_mipmap_anisotropic; trilinear blurred a rock's oblique faces.
		if (UTexture2D* T = SharedTexture ? SharedTexture : EIUnreal::MakeTexture(Image, true, false, true, false))
		{
			Textures.Add(T);
			if (Prepared.Detail.valid()) Detail = EIUnreal::MakeTexture(Prepared.Detail, false, false, true, false);
			if (!SharedTexture && Data && Data->SharedFigureTextures)
				Data->SharedFigureTextures->Add(Texture, {T, bMasked, Prepared.bUpscaled, Detail, Prepared.bAuthoredDetail});
			M->SetTextureParameterValue(TexParam, T);
			static const FString Probe = []
			{
				FString Name;
				FParse::Value(FCommandLine::Get(), TEXT("EIFigureTextureProbe="), Name);
				return Name;
			}();
			if (!Probe.IsEmpty() && Texture.Equals(Probe, ESearchCase::IgnoreCase))
			{
				Stats.Add(TEXT("figure_texture_width"), T->GetSizeX());
				Stats.Add(TEXT("figure_texture_height"), T->GetSizeY());
				Stats.Add(TEXT("figure_detail_width"), Detail ? Detail->GetSizeX() : 0);
				Stats.Add(TEXT("figure_detail_authored"), Detail && Prepared.bAuthoredDetail ? 1 : 0);
			}
		}
	}
	else
	{
		// Units' skins are composed from the database in the remake (not ported):
		// neutral grey; a named texture that is missing shows magenta.
		M->SetVectorParameterValue(TEXT("Tint"), Texture.IsEmpty() ? FLinearColor(0.55f, 0.5f, 0.45f) : FLinearColor(0.8f, 0.2f, 0.8f));
	}
	// gfx_materials: the atlas family's surface (surface_materials.gd object_profile).
	const ei::surface::Profile Profile = ei::surface::objectProfile(TCHAR_TO_UTF8(*Texture.ToLower()));
	if (Detail)
	{
		Textures.Add(Detail);
		M->SetTextureParameterValue(TEXT("Surface"), Detail);
		M->SetVectorParameterValue(TEXT("ObjectDetail"), FLinearColor(Prepared.bAuthoredDetail ? 1.f : Profile.relief,
			Prepared.bAuthoredDetail ? 1.f : 0.f, float(Detail->GetSizeX()), float(Detail->GetSizeY())));
		Data->ReliefMaterials.Add(M);
	}
	// gfx_materials off: every object the same matt surface, as the original.
	const bool bSurface = EIGraphicsSettings::On("gfx_materials");
	M->SetScalarParameterValue(TEXT("Roughness"), bSurface ? Profile.roughness : 1.0f);
	M->SetScalarParameterValue(TEXT("Metallic"), bSurface ? Profile.metal : 0.0f);
	M->SetScalarParameterValue(TEXT("Specular"), bSurface ? 0.1f + 0.4f * Profile.highlight : 0.1f);
	if (EIRenderLighting::PlansSampledLighting()) M->SetScalarParameterValue(TEXT("TracedSpecular"), ei::gfx::TracedSpecular);
	ProfiledMaterials += Profile.metal > 0.0f || Profile.roughness < 0.95f ? 1 : 0;
	BindGround(M);
	if (bArenaCoordinates && (Texture == TEXT("stone03") || Texture == TEXT("columnruins01"))) M->SetScalarParameterValue(TEXT("ArenaSnow"), 1.f);
	if (PathTracedFoliageFill > 0.0f && ei::lights::foliageMasked(ei::lights::foliageName(TCHAR_TO_UTF8(*Texture))))
		M->SetScalarParameterValue(TEXT("Lit"), PathTracedFoliageFill);
	FigureMaterials.Add(Texture, M);
	return M;
}

void AEIMapActor::PrepareFigureImages(const TArray<FString>& Names)
{
	if (EIServer::Requested()) return;
	const bool bHD = !FParse::Param(FCommandLine::Get(), TEXT("EINoHDTextures")) && EIGraphicsSettings::On("gfx_hd_textures");
	const bool bSharperArt = EIArtUpscale::Enabled();
	const bool bRelief = ObjectReliefEnabled();
	const int32 TextureLimit = EIArtUpscale::TextureLimit();
	TArray<FString> Todo;
	for (const FString& N : Names)
	{
		const FEISharedFigureTexture* Shared = Data && Data->SharedFigureTextures ? Data->SharedFigureTextures->Find(N) : nullptr;
		if (!PreparedImages.Contains(N) && !FigureMaterials.Contains(N) && !(Shared && Shared->Texture.IsValid()))
		{
			Todo.AddUnique(N);
		}
	}
	TArray<FPreparedImage> Out;
	Out.SetNum(Todo.Num());
	const ei::GameData& Game = Data->Game;
	ParallelFor(Todo.Num(), [&](int32 I)
	{
		FPreparedImage& P = Out[I];
		bool bFromOverride = false;
		P.Image = Game.loadImage(TCHAR_TO_UTF8(*Todo[I]), &bFromOverride);
		if (!P.Image.valid())
		{
			return;
		}
		P.bMasked = P.Image.hasTransparency();
		// Detail belongs to the original UV atlas. Never derive it from a smoothed
		// prediction, and never apply our authored islands to a replacement texture.
		if (bRelief && !bFromOverride)
		{
			const auto& Name = P.Image.name;
			const auto Hash = ei::surface::detailFingerprint(Name);
			if (!Hash.empty())
			{
				const auto Source = Game.textures->read(Name + ".mmp");
				if (ei::codec::sha256Hex(Source.data(), Source.size()) == Hash)
				{
					P.Detail = EIUnreal::LoadObjectDetail(Name);
					P.bAuthoredDetail = P.Detail.valid();
				}
			}
			if (!P.bAuthoredDetail) P.Detail = ei::surface::objectRelief(P.Image, ei::surface::objectProfile(Name));
		}
		// Legacy HD prepares the original scenery atlases. A mounted pack
		// already supplies the desired size, so use its authored pixels directly.
		ei::Image Sharp = bSharperArt ? EIArtUpscale::Resolve(P.Image, true, TextureLimit) : ei::Image();
		if (Sharp.valid())
		{
			ei::surface::authoredMips2x(Sharp, MoveTemp(P.Image));
			P.Image = MoveTemp(Sharp);
			P.bUpscaled = true;
			return;
		}
		if (!bSharperArt && bHD && !bFromOverride)
		{
			P.Image = ei::surface::upscale2x(P.Image, true);
			P.bUpscaled = true;
		}
		ei::mmp::generateMips(P.Image);
	});
	for (int32 I = 0; I < Todo.Num(); ++I)
	{
		PreparedImages.Add(Todo[I], MoveTemp(Out[I]));
	}
}

void AEIMapActor::BindGround(UMaterialInstanceDynamic* M) const
{
	if (!M || !bGroundContact || !GroundHeights || !GroundCells)
	{
		return;
	}
	M->SetScalarParameterValue(TEXT("Contact"), 1.0f);
	M->SetTextureParameterValue(TEXT("GroundHeights"), GroundHeights);
	M->SetTextureParameterValue(TEXT("GroundCells"), GroundCells);
	M->SetVectorParameterValue(TEXT("GroundSize"), GroundSize);
	const FVector Origin = bArenaCoordinates ? GetActorLocation() : FVector::ZeroVector;
	M->SetVectorParameterValue(TEXT("TerrainOrigin"), FLinearColor(Origin.X, Origin.Y, Origin.Z, 0));
	int32 Debug = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIGroundContactDebug="), Debug))
	{
		M->SetScalarParameterValue(TEXT("ContactDebug"), float(Debug));
	}
}

// A leaf mesh straight from its vertex arrays: the engine's fast build (UStaticMesh::BuildFromMeshDescriptions)
// without the mesh description, which took 4.9 s for zone1's 263,000 leaves (0.33 s this way). One LOD, one section, no collision;
// the channels of a swaying scenery mesh (root, height and stiffness, ground contact) and the object bytes.
// FillLeafRender makes the render data without engine objects, so every group's runs on the task workers at once
// (913 of zone19's 1,283 ms were these buffers, one group after another); FinishLeafMesh, on the game thread, makes the mesh.
struct FEILeafRender
{
	TUniquePtr<FStaticMeshRenderData> Render;
	FBox3f Box = FBox3f(ForceInit);
};

// The group's triangles in Unreal order, or none when its arrays disagree.
static TArray<uint32> LeafIndices(const ei::scenery::Geometry& Group)
{
	const ei::FigMesh& Source = Group.Mesh;
	const int32 Count = int32(Source.positions.size());
	TArray<uint32> Indices;
	if (Count == 0 || Source.normals.size() != Source.positions.size() || Source.uv.size() != Source.positions.size()
		|| Group.Root.size() != Source.positions.size() || Group.Height.size() != Source.positions.size() || Group.Contact.size() != Source.positions.size())
	{
		return Indices;
	}
	// The kept triangles in source order, counted and then written in chunks on the task workers.
	const int32 Triangles = int32(Source.indices.size() / 3);
	const auto Kept = [&](int32 T, uint32& A, uint32& B, uint32& C)
	{
		A = Source.indices[size_t(T) * 3];
		B = Source.indices[size_t(T) * 3 + 1];
		C = Source.indices[size_t(T) * 3 + 2];
		return A != B && B != C && A != C && A < uint32(Count) && B < uint32(Count) && C < uint32(Count);
	};
	constexpr int32 ChunkSize = 16384;
	const int32 Chunks = (Triangles + ChunkSize - 1) / ChunkSize;
	TArray<int32> Starts;
	Starts.SetNumZeroed(Chunks + 1);
	ParallelFor(Chunks, [&](int32 K)
	{
		int32 N = 0;
		uint32 A, B, C;
		for (int32 T = K * ChunkSize, End = FMath::Min(Triangles, T + ChunkSize); T < End; ++T) N += Kept(T, A, B, C) ? 1 : 0;
		Starts[K + 1] = N;
	});
	for (int32 K = 0; K < Chunks; ++K) Starts[K + 1] += Starts[K];
	Indices.SetNumUninitialized(Starts[Chunks] * 3);
	ParallelFor(Chunks, [&](int32 K)
	{
		uint32* Out = Indices.GetData() + size_t(Starts[K]) * 3;
		uint32 A, B, C;
		for (int32 T = K * ChunkSize, End = FMath::Min(Triangles, T + ChunkSize); T < End; ++T)
		{
			if (Kept(T, A, B, C))
			{
				// Remake (clockwise-front) order -> Unreal (counter-clockwise-front), as EIUnreal::BuildMesh.
				*Out++ = A;
				*Out++ = C;
				*Out++ = B;
			}
		}
	});
	return Indices;
}

// The reference's: one triangle after another.
static TArray<uint32> LeafIndicesSerial(const ei::scenery::Geometry& Group)
{
	const ei::FigMesh& Source = Group.Mesh;
	const uint32 Count = uint32(Source.positions.size());
	TArray<uint32> Indices;
	if (LeafIndices(Group).IsEmpty()) return Indices;
	for (size_t T = 0; T + 2 < Source.indices.size(); T += 3)
	{
		const uint32 A = Source.indices[T], B = Source.indices[T + 1], C = Source.indices[T + 2];
		if (A != B && B != C && A != C && A < Count && B < Count && C < Count) Indices.Append({A, C, B});
	}
	return Indices;
}

static FStaticMeshBuildVertex LeafVertex(const ei::scenery::Geometry& Group, int32 I, bool bObjects)
{
	const ei::FigMesh& Source = Group.Mesh;
	FStaticMeshBuildVertex V;
	FMemory::Memzero(V);
	V.Position = EIUnreal::Pos(Source.positions[size_t(I)]);
	const FVector3f N = EIUnreal::Dir(Source.normals[size_t(I)]).GetSafeNormal(UE_SMALL_NUMBER, FVector3f::UpVector);
	// Any tangent orthogonal to the normal: the materials use no normal maps.
	const FVector3f Axis = FMath::Abs(N.Z) < 0.9f ? FVector3f::UpVector : FVector3f::ForwardVector;
	V.TangentX = FVector3f::CrossProduct(Axis, N).GetSafeNormal();
	V.TangentY = FVector3f::CrossProduct(N, V.TangentX).GetSafeNormal();
	V.TangentZ = N;
	V.UVs[0] = FVector2f(Source.uv[size_t(I)].x, Source.uv[size_t(I)].y);
	V.UVs[1] = FVector2f(Group.Root[size_t(I)].x, Group.Root[size_t(I)].y);
	V.UVs[2] = FVector2f(Group.Height[size_t(I)].x, Group.Height[size_t(I)].y);
	V.UVs[3] = FVector2f(Group.Contact[size_t(I)].x, Group.Contact[size_t(I)].y);
	// The object's number as data bytes (ei::camerafade::objectColor), read back unchanged by the fade material.
	V.Color = bObjects ? FLinearColor(Group.Object[size_t(I)].r, Group.Object[size_t(I)].g, 0.0f, 1.0f).QuantizeRound() : FColor::White;
	return V;
}

static void LeafSection(FStaticMeshLODResources& LOD, int32 Count, TArray<uint32>& Indices)
{
	FStaticMeshSection& Section = LOD.Sections.AddDefaulted_GetRef();
	Section.FirstIndex = 0;
	Section.NumTriangles = uint32(Indices.Num() / 3);
	Section.MinVertexIndex = 0;
	Section.MaxVertexIndex = uint32(Count - 1);
	Section.MaterialIndex = 0;
	Section.bEnableCollision = false;
	Section.bCastShadow = true;
	const EIndexBufferStride::Type Stride = Count > int32(TNumericLimits<uint16>::Max()) ? EIndexBufferStride::Force32Bit : EIndexBufferStride::Force16Bit;
	LOD.IndexBuffer.SetIndices(Indices, Stride);
}

// The reference: build vertices, then the engine's buffer Init (-EICheckRenderFill compares FillLeafRender with it).
static FEILeafRender FillLeafRenderBuilt(const ei::scenery::Geometry& Group)
{
	const int32 Count = int32(Group.Mesh.positions.size());
	TArray<uint32> Indices = LeafIndicesSerial(Group);
	if (Indices.IsEmpty())
	{
		return {};
	}
	const ei::FigMesh& Source = Group.Mesh;
	const bool bObjects = Group.Object.size() == Source.positions.size();
	TArray<FStaticMeshBuildVertex> Vertices;
	Vertices.SetNumZeroed(Count);
	ParallelFor(Count, [&](int32 I) { Vertices[I] = LeafVertex(Group, I, bObjects); });
	FBox3f Box(ForceInit);
	for (const FStaticMeshBuildVertex& V : Vertices)
	{
		Box += V.Position;
	}
	FEILeafRender Out;
	Out.Box = Box;
	Out.Render = MakeUnique<FStaticMeshRenderData>();
	FStaticMeshRenderData* Render = Out.Render.Get();
	Render->AllocateLODResources(1);
	FStaticMeshLODResources& LOD = Render->LODResources[0];
	// No CPU copies once the buffers are on the GPU: nothing collides with a leaf or reads it back.
	LOD.VertexBuffers.PositionVertexBuffer.Init(Vertices, false);
	FStaticMeshVertexBufferFlags Flags;
	Flags.bNeedsCPUAccess = false;
	Flags.bUseBackwardsCompatibleF16TruncUVs = false;
	LOD.VertexBuffers.StaticMeshVertexBuffer.Init(Vertices, 4, Flags);
	LOD.VertexBuffers.ColorVertexBuffer.Init(Vertices, false);
	LOD.bHasColorVertexData = true;
	LeafSection(LOD, Count, Indices);
	return Out;
}

// The same buffers written in place in chunks on the task workers: the engine's Init copies a group's build vertices
// into them one after another, and zone19's largest group held its whole fill (260 ms) on one worker.
static FEILeafRender FillLeafRender(const ei::scenery::Geometry& Group)
{
	const int32 Count = int32(Group.Mesh.positions.size());
	TArray<uint32> Indices = LeafIndices(Group);
	if (Indices.IsEmpty())
	{
		return {};
	}
	const bool bObjects = Group.Object.size() == Group.Mesh.positions.size();
	FEILeafRender Out;
	Out.Render = MakeUnique<FStaticMeshRenderData>();
	FStaticMeshLODResources& LOD = (Out.Render->AllocateLODResources(1), Out.Render->LODResources[0]);
	FPositionVertexBuffer& Positions = LOD.VertexBuffers.PositionVertexBuffer;
	FStaticMeshVertexBuffer& Tangents = LOD.VertexBuffers.StaticMeshVertexBuffer;
	FColorVertexBuffer& Colors = LOD.VertexBuffers.ColorVertexBuffer;
	// As Init(Vertices, ...) with no CPU copies: every build vertex channel, half-precision UVs.
	Positions.Init(uint32(Count), false);
	Tangents.Init(uint32(Count), MAX_STATIC_TEXCOORDS, false);
	// The engine keeps no colour buffer for all-white vertices; object bytes have blue 0, so never all white.
	if (bObjects) Colors.Init(uint32(Count), false);
	else Colors.Init(FConstMeshBuildVertexView(), false);
	constexpr int32 ChunkSize = 8192;
	const int32 Chunks = (Count + ChunkSize - 1) / ChunkSize;
	TArray<FBox3f> Boxes;
	Boxes.Init(FBox3f(ForceInit), Chunks);
	ParallelFor(Chunks, [&](int32 C)
	{
		for (int32 I = C * ChunkSize, End = FMath::Min(Count, I + ChunkSize); I < End; ++I)
		{
			const FStaticMeshBuildVertex V = LeafVertex(Group, I, bObjects);
			Positions.VertexPosition(uint32(I)) = V.Position;
			Tangents.SetVertexTangents(uint32(I), V.TangentX, V.TangentY, V.TangentZ);
			for (uint32 UV = 0; UV < MAX_STATIC_TEXCOORDS; ++UV)
			{
				Tangents.SetVertexUV(uint32(I), UV, V.UVs[UV], false);
			}
			if (bObjects) Colors.VertexColor(uint32(I)) = V.Color;
			Boxes[C] += V.Position;
		}
	});
	for (const FBox3f& B : Boxes)
	{
		Out.Box += B;
	}
	LOD.bHasColorVertexData = true;
	LeafSection(LOD, Count, Indices);
	return Out;
}

// -EICheckRenderFill: the in-place buffers byte for byte against the reference's.
static bool SameLeafRender(const FEILeafRender& A, const FEILeafRender& B)
{
	if (!A.Render || !B.Render) return !A.Render && !B.Render;
	if (!(A.Box.Min == B.Box.Min && A.Box.Max == B.Box.Max)) return false;
	const FStaticMeshLODResources& X = A.Render->LODResources[0];
	const FStaticMeshLODResources& Y = B.Render->LODResources[0];
	const FPositionVertexBuffer& PX = X.VertexBuffers.PositionVertexBuffer;
	const FPositionVertexBuffer& PY = Y.VertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& TX = X.VertexBuffers.StaticMeshVertexBuffer;
	const FStaticMeshVertexBuffer& TY = Y.VertexBuffers.StaticMeshVertexBuffer;
	const FColorVertexBuffer& CX = X.VertexBuffers.ColorVertexBuffer;
	const FColorVertexBuffer& CY = Y.VertexBuffers.ColorVertexBuffer;
	if (PX.GetNumVertices() != PY.GetNumVertices() || FMemory::Memcmp(PX.GetVertexData(), PY.GetVertexData(), PX.GetNumVertices() * PX.GetStride()) != 0) return false;
	if (TX.GetNumVertices() != TY.GetNumVertices() || TX.GetNumTexCoords() != TY.GetNumTexCoords()
		|| TX.GetUseFullPrecisionUVs() != TY.GetUseFullPrecisionUVs() || TX.GetUseHighPrecisionTangentBasis() != TY.GetUseHighPrecisionTangentBasis()
		|| TX.GetTangentSize() != TY.GetTangentSize() || TX.GetTexCoordSize() != TY.GetTexCoordSize()
		|| FMemory::Memcmp(TX.GetTangentData(), TY.GetTangentData(), TX.GetTangentSize()) != 0
		|| FMemory::Memcmp(TX.GetTexCoordData(), TY.GetTexCoordData(), TX.GetTexCoordSize()) != 0) return false;
	if (CX.GetNumVertices() != CY.GetNumVertices() || CX.GetStride() != CY.GetStride()
		|| (CX.GetNumVertices() && FMemory::Memcmp(CX.GetVertexData(), CY.GetVertexData(), CX.GetNumVertices() * CX.GetStride()) != 0)) return false;
	if (X.bHasColorVertexData != Y.bHasColorVertexData || X.Sections.Num() != Y.Sections.Num()) return false;
	TArray<uint32> IX, IY;
	X.IndexBuffer.GetCopy(IX);
	Y.IndexBuffer.GetCopy(IY);
	if (IX != IY || X.IndexBuffer.Is32Bit() != Y.IndexBuffer.Is32Bit()) return false;
	const FStaticMeshSection& SX = X.Sections[0];
	const FStaticMeshSection& SY = Y.Sections[0];
	return SX.FirstIndex == SY.FirstIndex && SX.NumTriangles == SY.NumTriangles && SX.MinVertexIndex == SY.MinVertexIndex
		&& SX.MaxVertexIndex == SY.MaxVertexIndex && SX.bCastShadow == SY.bCastShadow && SX.bEnableCollision == SY.bEnableCollision;
}

static UStaticMesh* FinishLeafMesh(UObject* Outer, FEILeafRender&& Leaf, UMaterialInterface* Material)
{
	if (!Leaf.Render)
	{
		return nullptr;
	}
	const FBox3f Box = Leaf.Box;
	UStaticMesh* Mesh = NewObject<UStaticMesh>(Outer, NAME_None, RF_Transient);
	FStaticMaterial Slot(Material, FName(TEXT("EI")));
	Slot.UVChannelData = FMeshUVChannelInfo(1.0f);
	Mesh->GetStaticMaterials().Add(Slot);
	Mesh->NeverStream = true;
	Mesh->bDoFastBuild = true;
	Mesh->MarkAsNotHavingNavigationData();
	Mesh->SetRenderData(MoveTemp(Leaf.Render));
	FStaticMeshRenderData* Render = Mesh->GetRenderData();
	// No depth-only or reversed index buffers (both optional in a LOD): one vertex a corner leaves nothing to merge
	// for depth, and the components are never mirrored. Three index copies less of a million leaves.
	bool bRayTraced = Mesh->bSupportRayTracing;
#if !WITH_EDITOR
	bRayTraced = bRayTraced && IsRayTracingAllowed();
#endif
	if (bRayTraced)
	{
		Render->InitializeRayTracingRepresentationFromRenderingLODs();
	}
	if (FApp::CanEverRender()) Mesh->InitResources();
	Render->Bounds = FBoxSphereBounds(FBox(Box));
	Mesh->CalculateExtendedBounds();
	Render->ScreenSize[0].Default = 1.0f;
	Mesh->CreateBodySetup();
	if (UBodySetup* Body = Mesh->GetBodySetup())
	{
		Body->InvalidatePhysicsData();
	}
#if WITH_EDITOR
	FMeshSectionInfo Info;
	Info.MaterialIndex = 0;
	Info.bEnableCollision = false;
	Info.bCastShadow = true;
	Mesh->GetSectionInfoMap().Set(0, 0, Info);
#endif
	return Mesh;
}

// One leaf mesh on the game thread (a rebuilt scenery chunk's).
static UStaticMesh* BuildLeafMesh(UObject* Outer, const ei::scenery::Geometry& Group, UMaterialInterface* Material)
{
	return FinishLeafMesh(Outer, FillLeafRender(Group), Material);
}

// The port's own leaves of one flora part, all of them (ei::leaves::grow): the load thins them to the map's budget,
// and a rebuilt chunk grows and thins them again, the same. Nothing of them is kept on the CPU.
static ei::FigMesh SceneryLeavesGrown(const ei::GameData& Game, const ei::leaves::Shape& Shape, const ei::PlacedPart& P, std::map<std::string, ei::Image>& Images)
{
	if (!P.fig || !ei::leaves::growsOn(P.templ))  // GitHub #203: the fir keeps its needles
	{
		return ei::FigMesh();
	}
	auto Image = Images.find(P.texture);
	if (Image == Images.end())
	{
		Image = Images.emplace(P.texture, Game.loadImage(P.texture)).first;
	}
	const std::string Name = ei::lights::foliageName(P.texture);
	ei::leaves::Art Art;
	Art.albedo = &Image->second;
	Art.layout = ei::lights::foliageLayout(Name);
	Art.warm = Art.layout != Name;
	return ei::leaves::grow(ei::fig::build(*P.fig, P.complexion), Art, ei::leaves::shapeFor(P.templ, Shape), ei::leaves::seedFor(P.templ, P.part));
}

// Flora's response under real-time path tracing (ei::gfx::TracedFloraSpecular). -EIFlora=specular,roughness,passed,kept,sun
// tries others: 0.5,0.86,0.4,0.4,0 is the remake tracer's.
static void TracedFloraResponse(UMaterialInstanceDynamic* M)
{
	static const FString Tried = [] { FString V; FParse::Value(FCommandLine::Get(), TEXT("EIFlora="), V, false); return V; }();
	TArray<FString> Words;
	Tried.ParseIntoArray(Words, TEXT(","));
	const auto Value = [&Words](int32 Index, float Default) { return Words.IsValidIndex(Index) ? FCString::Atof(*Words[Index]) : Default; };
	M->SetScalarParameterValue(TEXT("TracedSpecular"), Value(0, ei::gfx::TracedFloraSpecular));
	// water_raytrace_scene.gd surface_profile: foliage matches its raster bark response in the tracer.
	M->SetScalarParameterValue(TEXT("Roughness"), Value(1, ei::gfx::TracedFloraRoughness));
	M->SetScalarParameterValue(TEXT("LeafGain"), Value(2, ei::gfx::TracedLeafShare));
	M->SetScalarParameterValue(TEXT("LeafSplit"), Value(3, ei::gfx::TracedLeafShare));
	M->SetScalarParameterValue(TEXT("LeafSun"), Value(4, ei::gfx::TracedLeafSun));
}

void AEIMapActor::RefreshPathTracedFoliage(bool bPathTraced)
{
	bPathTracedFoliage = bPathTraced;
	bPathTracedFoliageFill = bPathTraced && !GetWorld()->GetAuthGameMode<AEIMenuGameMode>();
	ApplyPathTracedFoliage(UEIDaylightSubsystem::Get(this), true);
}

void AEIMapActor::ApplyPathTracedFoliage(const UEIDaylightSubsystem* Day, bool bRefreshGain)
{
	// Preserve some of the authored ambient on tree bark and leaves that fall
	// into near-black shade in the path tracer. Follow the hour's outdoor light.
	float Fill = 0.0f;
	if (bPathTracedFoliageFill && Day && Day->IsRunning() && !Day->bCave)
	{
		const auto& Ambient = Day->AmbientColor;
		const float Display = FMath::Clamp((Ambient.r + Ambient.g + Ambient.b) / 3.0f, 0.0f, 1.0f);
		const float Linear = ei::lights::srgbToLinear(Display);
		Fill = FMath::RoundToFloat(FMath::Min(Linear * 0.35f, 0.14f) * 255.0f) / 255.0f;
	}
	if (!bRefreshGain && Fill == PathTracedFoliageFill) return;
	PathTracedFoliageFill = Fill;
	float Gain = bPathTracedFoliage ? 1.25f : 1.0f;
	if (bPathTracedFoliage && !bPathTracedFoliageFill)
		Gain *= FMath::Pow(2.0f, EIDisplayTransform::MenuPathTracingExposureEV);
	for (const auto* Materials : {&FoliageMaterials, &FigureMaterials})
	{
		for (const auto& Pair : *Materials)
		{
			if (!ei::lights::foliageMasked(ei::lights::foliageName(TCHAR_TO_UTF8(*Pair.Key)))) continue;
			if (bRefreshGain) Pair.Value->SetScalarParameterValue(TEXT("TracedLight"), Gain);
			Pair.Value->SetScalarParameterValue(TEXT("Lit"), Fill);
			if (UMaterialInstanceDynamic* Fade = SeeThroughMaterials.FindRef(Pair.Value))
			{
				if (bRefreshGain) Fade->SetScalarParameterValue(TEXT("TracedLight"), Gain);
				Fade->SetScalarParameterValue(TEXT("Lit"), Fill);
			}
		}
	}
}

UMaterialInstanceDynamic* AEIMapActor::FoliageMaterial(const FString& Texture)
{
	if (TObjectPtr<UMaterialInstanceDynamic>* Found = FoliageMaterials.Find(Texture))
	{
		return *Found;
	}
	UMaterialInstanceDynamic* Plain = FigureMaterial(Texture);
	// Real-time path tracing: flora holds still, or NvRTX draws it near black (M_EIFigureFoliageStill).
	UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base(EIRenderLighting::PlansSampledLighting() ? FigureFoliageStillPath : FigureFoliagePath), this);
	BindGround(M);
	if (EIRenderLighting::PlansSampledLighting()) TracedFloraResponse(M);
	UTexture* T = nullptr;
	if (Plain->GetTextureParameterValue(TexParam, T) && T)
	{
		M->SetTextureParameterValue(TexParam, T);
	}
	// gfx_foliage_light (SurfaceMaterials.foliage_mask): the leaf transmission
	// mask of the source atlas (R leaf, G bark) for the two-sided foliage model.
	// A recolour (Lost in Astral's autumn tree01/05/06) reads its leaf pigment
	// from the green donor tree02 at the same texel when their cut-outs match
	// exactly; otherwise it is classified on its own (the warm rule).
	const std::string Name = ei::lights::foliageName(TCHAR_TO_UTF8(*Texture));
	// Built only for the option: off, the material never reads it (GitHub #184).
	const bool bLeafLight = EIGraphicsSettings::On("gfx_foliage_light");
	const ei::Image Source = bLeafLight && ei::lights::foliageMasked(Name) ? Data->Game.loadImage(TCHAR_TO_UTF8(*Texture)) : ei::Image();
	if (Source.valid())
	{
		const std::string_view Layout = ei::lights::foliageLayout(Name);
		const std::vector<uint8_t>& In = Source.rgba();
		ei::Image Donor;
		if (Layout != Name)
		{
			Donor = Data->Game.loadImage(std::string(Layout));
			if (!Donor.valid() || Donor.width != Source.width || Donor.height != Source.height || !ei::lights::sameCoverage(In, Donor.rgba()))
			{
				Donor = ei::Image();
			}
			else
			{
				++DonorPigments;
			}
		}
		const std::vector<uint8_t>& Pigment = Donor.valid() ? Donor.rgba() : In;
		const bool bWarm = Layout != Name && !Donor.valid();
		ei::Image Mask;
		Mask.width = Source.width;
		Mask.height = Source.height;
		std::vector<uint8_t> Px(size_t(Source.width) * Source.height * 4, 0);
		for (int32 Y = 0; Y < Source.height; ++Y)
		{
			for (int32 X = 0; X < Source.width; ++X)
			{
				const size_t I = (size_t(Y) * Source.width + X) * 4;
				const ei::lights::FoliageTexel Texel = ei::lights::foliageTexel(Layout, (X + 0.5f) / Source.width, (Y + 0.5f) / Source.height,
					Pigment[I], Pigment[I + 1], Pigment[I + 2], In[I + 3], bWarm);
				Px[I] = Texel.leaf;
				Px[I + 1] = Texel.bark;
				Px[I + 3] = 255;
			}
		}
		Mask.mips.push_back(std::move(Px));
		ei::mmp::generateMips(Mask);
		if (UTexture2D* MaskTexture = EIUnreal::MakeTexture(Mask, false, false, true))
		{
			Textures.Add(MaskTexture);
			++LeafMasksBuilt;
			M->SetTextureParameterValue(TEXT("LeafMask"), MaskTexture);
			++LeafMasks;
		}
	}
	if (PathTracedFoliageFill > 0.0f && ei::lights::foliageMasked(Name))
		M->SetScalarParameterValue(TEXT("Lit"), PathTracedFoliageFill);
	FoliageMaterials.Add(Texture, M);
	return M;
}

void AEIMapActor::RefreshLighting()
{
	// gfx.gd republishes ei_rain_puddles whenever the surface options apply (AUD-a3f8a9e).
	if (TerrainMaterial) TerrainMaterial->SetScalarParameterValue(TEXT("PuddleOn"), EIGraphicsSettings::On("gfx_rain_puddles") ? 1.0f : 0.0f);
	// Lumen to path tracing in one session, zone1 noon: trunk 0 0 0 against 17 14 8 from a start in path tracing
	// (the swaying flora, which NvRTX draws near black), crown 17 30 5 against 28 37 12.
	const bool bSampled = EIRenderLighting::DrawsSampledLighting();
	const auto BaseValue = [](const UMaterialInterface* Parent, const TCHAR* Name, float Fallback)
	{
		float Value = Fallback;
		return Parent && Parent->GetScalarParameterValue(FHashedMaterialParameterInfo(Name), Value) ? Value : Fallback;
	};
	for (const auto& Pair : FigureMaterials)
	{
		if (UMaterialInstanceDynamic* M = Pair.Value)
		{
			M->SetScalarParameterValue(TEXT("TracedSpecular"), bSampled ? ei::gfx::TracedSpecular : BaseValue(M->Parent, TEXT("TracedSpecular"), 0.0f));
		}
	}
	UMaterialInterface* Wanted = Base(bSampled ? FigureFoliageStillPath : FigureFoliagePath);
	TMap<UMaterialInterface*, UMaterialInstanceDynamic*> Replaced;
	for (auto& Pair : FoliageMaterials)
	{
		UMaterialInstanceDynamic* M = Pair.Value;
		if (!M || !Wanted)
		{
			continue;
		}
		if (M->Parent != Wanted)
		{
			UMaterialInstanceDynamic* Other = UMaterialInstanceDynamic::Create(Wanted, this);
			Other->CopyParameterOverrides(M);
			Replaced.Add(M, Other);
			Pair.Value = Other;
			M = Other;
		}
		if (bSampled)
		{
			TracedFloraResponse(M);
		}
		else
		{
			for (const TCHAR* Name : {TEXT("TracedSpecular"), TEXT("Roughness"), TEXT("LeafGain")})
			{
				M->SetScalarParameterValue(Name, BaseValue(Wanted, Name, 0.0f));
			}
		}
	}
	if (Replaced.IsEmpty())
	{
		return;
	}
	TInlineComponentArray<UMeshComponent*> Drawn(this);
	for (UMeshComponent* Mesh : Drawn)
	{
		for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			if (UMaterialInstanceDynamic** Other = Replaced.Find(Mesh->GetMaterial(Slot)))
			{
				Mesh->SetMaterial(Slot, *Other);
			}
		}
	}
}

int32 AEIMapActor::Relation(int32 SideA, int32 SideB) const
{
	return Data ? Data->Mob.relation(SideA, SideB) : (SideA == SideB ? 0 : 1);
}

int32 AEIMapActor::ReadRelation(const AEIMapActor* Map, int32 SideA, int32 SideB)
{
	return Map ? Map->Relation(SideA, SideB) : (SideA == SideB ? 0 : 1);
}

void AEIMapActor::SetRelation(int32 SideA, int32 SideB, int32 Value)
{
	if (Data)
	{
		Data->Mob.setRelation(SideA, SideB, Value);
	}
}

void AEIMapActor::SpawnLevers()
{
	const auto Wanted = [this](const ei::MobObject& O)
	{
		const auto SceneObject = Data->Scenery.Objects.find(int64(O.nid));
		return !(SceneObject != Data->Scenery.Objects.end() && SceneObject->second.bRemoved)
			&& O.kind == "LEVER" && !O.templ.empty() && O.templ != "stst151" && !Levers.Contains(int64(O.nid));
	};
	// LDP-0fe597d: the levers' textures decode together on the workers, as the scenery's do (PrepareFigureImages);
	// one at a time through FigureMaterial they held a lever zone's load for about 100 ms (zone19: 28 levers).
	{
		TArray<FString> Names;
		for (const ei::MobObject& O : Data->Mob.objects)
			if (Wanted(O)) Names.AddUnique(UTF8_TO_TCHAR(O.texture.c_str()));
		PrepareFigureImages(Names);
	}
	for (const ei::MobObject& O : Data->Mob.objects)
	{
		if (!Wanted(O))
		{
			continue;
		}
		const ei::FigModel Model = Data->Game.model(O.templ);
		if (Model.empty())
		{
			continue;
		}
		std::vector<ei::LeverPart> LeverParts = ei::leverFigure(Model, O.parts, O.complexion);
		if (LeverParts.empty())
		{
			continue;
		}
		TArray<UMaterialInterface*> Materials;
		UMaterialInstanceDynamic* Material = FigureMaterial(UTF8_TO_TCHAR(O.texture.c_str()));
		for (size_t K = 0; K < LeverParts.size(); ++K)
		{
			Materials.Add(Material);
		}
		// levers.ldb switch_time (55 ms ticks, 10 without a row) and switch_sound.
		const ei::play::LeverRow Row = ei::play::leverRow(Data->Game.db.get(), O.templ);
		const float SwitchTicks = Row.switchTicks;
		FActorSpawnParameters Params;
		Params.Owner = this;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AEILever* L = GetWorld()->SpawnActor<AEILever>(AEILever::StaticClass(), FTransform::Identity, Params);
		if (!L)
		{
			continue;
		}
		const ei::Terrain& T = *Data->Terrain;
		const FVector Origin(O.position.x, O.position.y, T.heightAt(O.position.x, O.position.y) + O.position.z);
		// CameraFade._build lists map.object_nodes: the zone's own levers, not one AddMob placed
		// (world.gd add_mob_objects never joins that list).
		if (!bPlacingAddedMob && SeeThroughNextId < 65535) L->FadeId = SeeThroughNextId++;
		L->Setup(O, Origin, std::move(LeverParts), Materials, SwitchTicks);
		L->SwitchSound = UTF8_TO_TCHAR(Row.switchSound.c_str());
		L->Row = Row;
		Levers.Add(int64(O.nid), L);
	}
}

bool AEIMapActor::IsLavaLight(const UPointLightComponent* Light)
{
	const AEIMapActor* Map = Light ? Cast<AEIMapActor>(Light->GetOwner()) : nullptr;
	return Map && Map->LavaLights.Contains(Light);
}

AEILever* AEIMapActor::FindLever(int64 Nid) const
{
	const TObjectPtr<AEILever>* L = Levers.Find(Nid);
	return L ? L->Get() : nullptr;
}

UPointLightComponent* AEIMapActor::AddPointLight(const FVector& AtEI, const FLinearColor& Color, float RadiusM, bool bShadows, bool bOriginal)
{
	// Under the raster light land and grass stand on channel 1: fire, lava and script lights reach them on both.
	// The map's LIGHT records stay on channel 0 (UpdateLights), for the figures: the land has them through its material.
	UPointLightComponent* L = NewObject<UPointLightComponent>(this);
	L->SetMobility(EComponentMobility::Movable);
	L->SetupAttachment(RootComponent);
	L->SetWorldLocation(EIUnreal::PosD(ei::Vec3{float(AtEI.X), float(AtEI.Y), float(AtEI.Z)}));
	if (bOriginal)
	{
		// particle_system.gd add_map_lights / script lights keep the original
		// max() response (light_code's mapped lights): the engine's unitless
		// non-inverse-squared light is the illuminance at the centre times
		// (1 - d^2 / r^2) at exponent 1.
		L->bUseInverseSquaredFalloff = false;
		L->SetLightFalloffExponent(1.0f);
		L->SetIntensityUnits(ELightUnits::Unitless);
		L->SetIntensity(EIFullLight() * ei::gfx::FlatLightGain);
		L->SetAttenuationRadius(RadiusM * EIUnreal::Scale);
		// No halo or mist from these lights (light_volumetric_fog_energy 0).
		L->SetVolumetricScatteringIntensity(0.0f);
	}
	else
	{
		L->SetIntensityUnits(ELightUnits::Candelas);
		L->SetIntensity(EIFullLight() * FMath::Max(1.0f, RadiusM));
		L->SetAttenuationRadius(FMath::Max(1.0f, RadiusM) * EIUnreal::Scale);
		// local_lighting.gd _light_quality: distance_fade_begin 65, length 20. The renderer's own factor is the same straight line.
		L->MaxDrawDistance = (ei::gfx::LightFadeBegin + ei::gfx::LightFadeLength) * EIUnreal::Scale;
		L->MaxDistanceFadeRange = ei::gfx::LightFadeLength * EIUnreal::Scale;
	}
	L->SetLightColor(Color);
	AEIRayShadows::SetBaseShadows(*L, bShadows);
	L->RegisterComponent();
	AddInstanceComponent(L);
	L->SetLightingChannels(true, EIRenderLighting::EffectiveMode() == 0, false);
	return L;
}

void AEIMapActor::InstallSoftTiles(float X0, float Y0, float X1, float Y1)
{
	if (bArenaCoordinates) { const auto A = TerrainLocalEI(X0,Y0), B = TerrainLocalEI(X1,Y1); X0=float(A.X);Y0=float(A.Y);X1=float(B.X);Y1=float(B.Y); }
	// soft_ground_deform _install: the mark's rectangle in 2 m tiles; only
	// loose / packed snow takes the dense patch.
	if (!SoftLayerData || SoftSectorList.empty() || SoftTileW <= 0)
	{
		return;
	}
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	const int32 TX0 = FMath::Max(0, FMath::FloorToInt(X0 * 0.5f)), TY0 = FMath::Max(0, FMath::FloorToInt(Y0 * 0.5f));
	const int32 TX1 = FMath::Min(SoftTileW - 1, FMath::FloorToInt(X1 * 0.5f)), TY1 = FMath::Min(SoftTileH - 1, FMath::FloorToInt(Y1 * 0.5f));
	const int32 SectorsX = SoftTileW / 16;
	for (int32 TY = TY0; TY <= TY1; ++TY)
	{
		for (int32 TX = TX0; TX <= TX1; ++TX)
		{
			if (!SoftLayerData->dense(TX, TY) || !SoftSectorAt.Contains((TY / 16) * SectorsX + TX / 16))
			{
				continue;
			}
			const int32 Tile = TY * SoftTileW + TX;
			if (double* Seen = SoftInstalled.Find(Tile))
			{
				*Seen = Now;
				continue;
			}
			SoftInstalled.Add(Tile, Now);
			DirtySoftAround(Tile);
		}
	}
	// MAX_TILES: the least recently marked tiles go back to the coarse land.
	while (SoftInstalled.Num() > ei::surface::SoftMaxTiles)
	{
		int32 Oldest = -1;
		double OldestAt = TNumericLimits<double>::Max();
		for (const TPair<int32, double>& It : SoftInstalled)
		{
			if (It.Value < OldestAt)
			{
				OldestAt = It.Value;
				Oldest = It.Key;
			}
		}
		SoftInstalled.Remove(Oldest);
		++SoftEvicted;
		DirtySoftAround(Oldest);
	}
	SoftInstalledNow = SoftInstalled.Num();
	SoftInstalledPeak = FMath::Max(SoftInstalledPeak, SoftInstalledNow);
}

void AEIMapActor::DirtySoftAround(int32 Tile)
{
	const int32 SectorsX = SoftTileW / 16;
	for (int32 DY = -1; DY <= 1; ++DY)
	{
		for (int32 DX = -1; DX <= 1; ++DX)
		{
			const int32 TX = Tile % SoftTileW + DX, TY = Tile / SoftTileW + DY;
			if (TX < 0 || TY < 0 || TX >= SoftTileW || TY >= SoftTileH)
			{
				continue;
			}
			if (const int32* I = SoftSectorAt.Find((TY / 16) * SectorsX + TX / 16))
			{
				SoftSectorList[size_t(*I)].bDirty = true;
				++SoftSectorList[size_t(*I)].Revision;
			}
		}
	}
}

int32 AEIMapActor::RetireSoftTiles(double Now)
{
	int32 Retired = 0;
	for (auto It = SoftInstalled.CreateIterator(); It; ++It)
	{
		if (Now - It.Value() < double(ei::surface::TrackLife))
		{
			continue;
		}
		const int32 Tile = It.Key();
		It.RemoveCurrent();
		DirtySoftAround(Tile);
		++Retired;
	}
	SoftRetired += Retired;
	SoftInstalledNow = SoftInstalled.Num();
	return Retired;
}

void AEIMapActor::ShowSoftPatch(FSoftSector& S, UStaticMesh* Mesh, std::vector<int32_t> Tiles)
{
	// The patch and the sunk coarse tiles change together.
	if (S.PatchMesh)
	{
		Meshes.Remove(S.PatchMesh);
		SoftTriangles -= S.PatchMesh->GetRenderData() && S.PatchMesh->GetRenderData()->LODResources.Num() > 0
			? S.PatchMesh->GetRenderData()->LODResources[0].GetNumTriangles() : 0;
	}
	S.PatchMesh = Mesh;
	if (Mesh)
	{
		Meshes.Add(Mesh);
		SoftTriangles += Mesh->GetRenderData() && Mesh->GetRenderData()->LODResources.Num() > 0 ? Mesh->GetRenderData()->LODResources[0].GetNumTriangles() : 0;
		if (!S.Patch.IsValid() && S.Coarse.IsValid())
		{
			UStaticMeshComponent* P = NewObject<UStaticMeshComponent>(this);
			P->SetMobility(EComponentMobility::Movable);
			P->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			P->SetCanEverAffectNavigation(false);
			P->bEvaluateWorldPositionOffsetInRayTracing = EIRayTracedSceneRequested();  // the pressed tracks
			P->RuntimeVirtualTextures = S.Coarse->RuntimeVirtualTextures;
			P->VirtualTextureRenderPassType = S.Coarse->VirtualTextureRenderPassType;
			P->SetupAttachment(RootComponent);
			P->RegisterComponent();
			AddInstanceComponent(P);
			S.Patch = P;
		}
	}
	if (S.Patch.IsValid())
	{
		S.Patch->SetStaticMesh(Mesh);
		S.Patch->SetVisibility(Mesh != nullptr);
	}
	SoftPatches += (Mesh != nullptr) - (!S.Shown.empty());
	if (!SoftTileTexture)
	{
		S.Shown = std::move(Tiles);
		return;
	}
	// The sector's 16 x 16 texels: 255 where the patch covers the tile.
	for (const int32_t Tile : S.Shown)
	{
		SoftTileTexels[Tile] = 0;
	}
	S.Shown = Mesh ? std::move(Tiles) : std::vector<int32_t>();
	for (const int32_t Tile : S.Shown)
	{
		SoftTileTexels[Tile] = 255;
	}
	const int32 X0 = S.Sx * 16, Y0 = S.Sy * 16;
	uint8* Block = new uint8[16 * 16];
	for (int32 Y = 0; Y < 16; ++Y)
	{
		FMemory::Memcpy(Block + Y * 16, SoftTileTexels.GetData() + (Y0 + Y) * SoftTileW + X0, 16);
	}
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(uint32(X0), uint32(Y0), 0, 0, 16, 16);
	SoftTileTexture->UpdateTextureRegions(0, 1, Region, 16, 1, Block,
		[](uint8* Data, const FUpdateTextureRegion2D* R)
		{
			delete[] Data;
			delete R;
		});
}

void AEIMapActor::UpdateSoftGround()
{
	// gfx_soft_ground (soft_ground_deform): the dense snow tiles the tracks
	// marked (InstallSoftTiles) are patched in split 16 x 16 over the coarse
	// land, which sinks them (SoftTiles). One sector's patch is rebuilt at a
	// time, at most every 50 ms (MESH_INTERVAL_US); the worker extracts and
	// splits the installed tiles, masks them against the installed set and
	// fills the mesh description, the game thread only builds the mesh.
	if (SoftSectorList.empty() || !SoftLayerData || !TerrainData())
	{
		return;
	}
	// AUD-d3073e4: faded tracks give their dense tiles back, as Godot retires an untouched tile after LIFE.
	if (const double WorldNow = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0; WorldNow >= SoftNextRetire)
	{
		SoftNextRetire = WorldNow + 1.0;
		RetireSoftTiles(WorldNow);
	}
	if (SoftPending.IsValid())
	{
		if (!SoftPending.IsReady())
		{
			return;
		}
		const TSharedPtr<FSoftSplit> Ready = SoftPending.Get();
		SoftPending.Reset();
		FSoftSector& S = SoftSectorList[size_t(SoftPendingIndex)];
		SoftPendingIndex = -1;
		// AUD-77f86ba: tiles came or went in or around the sector while the worker ran. Its patch would bring a
		// removed tile back (and sink the coarse land under it again) until the next build: drop it; the sector is
		// dirty and builds again from the current set.
		if (S.Revision != SoftPendingRevision)
		{
			SoftPendingTiles.clear();
			++SoftStale;
			return;
		}
		const double T = FPlatformTime::Seconds();
		UStaticMesh* Mesh = Ready && Ready->bFilled && S.Coarse.IsValid()
			? EIUnreal::BuildMeshFromDescription(this, Ready->Desc, S.Coarse->GetMaterial(0), false, true) : nullptr;
		ShowSoftPatch(S, Mesh, std::move(SoftPendingTiles));
		SoftPendingTiles.clear();
		++SoftBuilds;
		const double Ms = (FPlatformTime::Seconds() - T) * 1000.0;
		SoftBuildMs += Ms;
		SoftBuildMaxMs = FMath::Max(SoftBuildMaxMs, Ms);
		SoftSplitMs += Ready ? Ready->Ms : 0.0;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now < SoftNextBuild)
	{
		return;
	}
	for (size_t Index = 0; Index < SoftSectorList.size(); ++Index)
	{
		FSoftSector& S = SoftSectorList[Index];
		if (!S.bDirty)
		{
			continue;
		}
		S.bDirty = false;
		SoftNextBuild = Now + 0.05;
		// The sector's installed tiles, and the whole installed set for the mask.
		std::vector<int32_t> Mine;
		std::vector<int32_t> All;
		All.reserve(size_t(SoftInstalled.Num()));
		for (const TPair<int32, double>& It : SoftInstalled)
		{
			All.push_back(It.Key);
			if ((It.Key % SoftTileW) / 16 == S.Sx && (It.Key / SoftTileW) / 16 == S.Sy)
			{
				Mine.push_back(It.Key);
			}
		}
		if (Mine.empty())
		{
			ShowSoftPatch(S, nullptr, {});
			continue;
		}
		std::sort(Mine.begin(), Mine.end());
		std::sort(All.begin(), All.end());
		const TSharedPtr<FEIMapData> Keep = Data;
		SoftPendingIndex = int32(Index);
		SoftPendingRevision = S.Revision;
		SoftPendingTiles = Mine;
		SoftPending = Async(EAsyncExecution::ThreadPool,
			[Keep, Lifted = S.Lifted, Tiles = S.Tiles, Soft = *SoftLayerData, TileW = SoftTileW, AtlasCount = SoftAtlasCount,
				Mine = std::move(Mine), All = std::move(All)]()
			{
				const double T = FPlatformTime::Seconds();
				const auto Installed = [&All, TileW](int X, int Y) { return std::binary_search(All.begin(), All.end(), int32_t(Y * TileW + X)); };
				const auto Kept = [&Mine, TileW](int X, int Y) { return std::binary_search(Mine.begin(), Mine.end(), int32_t(Y * TileW + X)); };
				std::vector<int32_t> PatchTiles;
				const ei::MeshArrays Part = ei::surface::extractTiles(Lifted, Tiles, TileW, Kept, PatchTiles);
				const ei::MeshArrays Split = ei::surface::subdivideTiles(Part, PatchTiles, TileW, ei::surface::SoftSubdiv, [](int, int) { return true; });
				std::vector<ei::Vec2> TileUV(PatchTiles.size()), Mask(Split.positions.size());
				for (size_t I = 0; I < PatchTiles.size(); ++I)
				{
					TileUV[I] = {float(PatchTiles[I] % TileW), float(PatchTiles[I] / TileW)};
				}
				for (size_t I = 0; I < Split.positions.size(); ++I)
				{
					// UV2.y 1: a patch vertex (never sunk).
					Mask[I] = {Soft.trackMask({Split.positions[I].x, Split.positions[I].y}, Installed), 1.0f};
				}
				TSharedPtr<FSoftSplit> Out = MakeShared<FSoftSplit>();
				EIUnreal::FMeshInput In;
				In.Positions = &Split.positions;
				In.Normals = &Split.normals;
				In.UV = &Split.uv;
				In.Colors = &Split.colors;
				In.Indices = &Split.indices;
				In.RemapUV = EIUnreal::AtlasRemap(Split, AtlasCount);
				In.UV1 = &TileUV;
				In.UV2 = &Mask;
				Out->bFilled = EIUnreal::FillDescription(Out->Desc, In);
				Out->Triangles = int32(Split.indices.size() / 3);
				Out->Ms = (FPlatformTime::Seconds() - T) * 1000.0;
				return Out;
			});
		return;
	}
}

static std::vector<float> MaterialLevels(const TMap<int32, float>& Offsets);

void AEIMapActor::UpdateContacts(float DeltaSeconds)
{
	if (!ContactTexture || !WaterMaterial || !Data || !Data->Terrain || Data->Terrain->water.empty())
	{
		return;
	}
	const ei::Terrain& T = *Data->Terrain;
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager.Get() : nullptr;
	if (!Cam)
	{
		return;
	}
	const FVector Eye = Cam->GetCameraLocation();
	// AUD-54bf0fd (water_interaction.gd: u.near_screen()): a body off this seat's view takes no slot, so the 16
	// contacts go to the waders in view or just past its edge, not to a crowd behind the camera.
	const FMinimalViewInfo ViewInfo = Cam->GetCameraCacheView();
	double TanX = 1.0, TanY = 1.0;
	EIViewTangents::ForPlayer(PC, ViewInfo, TanX, TanY);
	const int32 W = T.sectorsX * ei::Terrain::SECTOR, H = T.sectorsY * ei::Terrain::SECTOR;
	// A long frame drops the stale history; the units are sampled anew at zero elapsed time (AUD-1e4212b).
	if (ei::water::resumeAfterPause(DeltaSeconds))
	{
		Contacts.Reset();
		WaveField.clear();
	}
	// AUD-6bb614f, AUD-598c66d (water_interaction.gd _admit): a wader is admitted against the drawn liquid, the
	// highest triangle under its root as the map shows it (the material's level offset and, with vertex waves, the
	// shader's sway and rise), and lava by that triangle's materials. The integer cell's level had admitted wakes
	// where the figure was clear of a sloped or swaying surface and missed the drawn shore.
	if (!ContactSurface || ContactSurfaceTerrain != &T)
	{
		ContactSurface = MakeShared<ei::falls::Surface>(T, LavaFlags, MaterialLevels(WaterOffsets));
		ContactSurfaceTerrain = &T;
		ContactPhaseGrid = ei::waves::phaseGrid();
	}
	ContactSurface->setLevels(MaterialLevels(WaterOffsets));
	ContactSurface->setWaves(bVertexWaves ? &Waves : nullptr, &ContactPhaseGrid);
	// Candidates: characters within 55 m whose posed figure crosses the drawn surface.
	struct FCandidate
	{
		AActor* Unit;
		FVector At;  // the body's centre
		float Half, Radius, Score, Level;
		UEIFigureComponent* Figure;
	};
	// CL-542, AUD-b8271d9 (water_interaction.gd shown(), figure_radius): every seat's waders through one adapter,
	// EIUnitView, as the ambient threats read them: a unit and a co-op guest's replica alike, alive, shown and not
	// fogged, at the body's centre and with the figure's own radius. The host had walked its characters with the
	// capsule's radius and a guest its replicas with the record's body radius, and neither left out a dead or
	// fogged body.
	TArray<FCandidate> Bodies;
	TSet<const AActor*> Shown;
	EIUnitView::ForEachPresentation(*GetWorld(), [&](const EIUnitView::Presentation& P)
	{
		if (!P.Visible || !P.Alive || P.Actor->IsHidden())
		{
			return;
		}
		Shown.Add(P.Actor);
		const float Radius = P.Figure && P.Figure->FigureRadius > 0.0f ? P.Figure->FigureRadius : P.Radius / 100.0f;
		Bodies.Add({P.Actor, P.Centre(), P.HalfHeight / 100.0f, Radius, 0.0f, 0.0f, P.Figure});
	});
	TArray<FCandidate> Candidates;
	for (FCandidate& B : Bodies)
	{
		AActor* U = B.Unit;
		const FVector At = B.At;
		const float D2 = float(FVector::DistSquared(At, Eye)) / 10000.0f;
		if (D2 > ei::water::ContactDistance * ei::water::ContactDistance || U->IsHidden()
			|| !EIViewTangents::NearView(ViewInfo, TanX, TanY, At, B.Radius * 100.0, B.Half * 100.0))
		{
			continue;
		}
		const float X = float(At.X / 100.0), Y = float(-At.Y / 100.0);
		if (!ei::water::nearWater(T, X, Y))
		{
			continue;
		}
		const ei::falls::SurfaceHit Hit = ContactSurface->sample({X, Y});
		const int32 CX = FMath::FloorToInt(X), CY = FMath::FloorToInt(Y);
		if (!Hit.valid || CX < 0 || CY < 0 || CX >= W || CY >= H)
		{
			continue;
		}
		const size_t Cell = size_t(CY) * W + CX;
		const int Ground = Cell < T.liquidGround.size() ? T.liquidGround[Cell] : 255;
		const float Level = Hit.height;
		// water_interaction.gd vertical_bounds: the shown parts as posed (a prone or crawling body is low); the
		// capsule only for a body without a figure.
		const float Z = float(At.Z / 100.0);
		float Low = Z - B.Half, High = Z + B.Half;
		FBox Posed(ForceInit);
		if (B.Figure && B.Figure->PartBounds(FString(), Posed) && Posed.IsValid)
		{
			Low = float(Posed.Min.Z / 100.0);
			High = float(Posed.Max.Z / 100.0);
		}
		if (!ei::water::admitContact(Hit.lava, Ground, Low, High, Level))
		{
			continue;
		}
		B.Score = ei::water::candidateScore(D2, Contacts.Contains(U));
		B.Level = Level;
		Candidates.Add(B);
	}
	Candidates.Sort([](const FCandidate& A, const FCandidate& B) { return A.Score < B.Score; });
	// A contact whose owner is no longer shown (dead, hidden, fogged, gone) leaves at once: a fading row would
	// reveal it (water_interaction.gd: "never reveal a hidden or retired actor").
	for (auto It = Contacts.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || !Shown.Contains(It.Key().Get()))
		{
			It.RemoveCurrent();
		}
	}
	TSet<AActor*> Kept;
	for (int32 I = 0; I < Candidates.Num() && I < ei::water::MaxUnits; ++I)
	{
		Kept.Add(Candidates[I].Unit);
	}
	for (int32 I = 0; I < Candidates.Num() && I < ei::water::MaxUnits; ++I)
	{
		AActor* U = Candidates[I].Unit;
		const FVector At = Candidates[I].At;
		const float Half = Candidates[I].Half;
		const ei::Vec3 Root{float(At.X / 100.0), float(-At.Y / 100.0), float(At.Z / 100.0) - Half};
		ei::water::Contact* C = Contacts.Find(U);
		if (!C)
		{
			// All rows used: a fading one makes room for the admitted wader (Godot evicts an old row).
			for (auto It = Contacts.CreateIterator(); It && Contacts.Num() >= ei::water::MaxUnits; ++It)
			{
				if (!Kept.Contains(It.Key().Get()))
				{
					It.RemoveCurrent();
				}
			}
			const float Radius = Candidates[I].Radius;
			C = &Contacts.Add(U, ei::water::newContact(Root, -FMath::DegreesToRadians(float(U->GetActorRotation().Yaw)), Radius, int(U->GetUniqueID())));
		}
		ei::water::advance(*C, Root, Candidates[I].Level, DeltaSeconds);
	}
	ContactInputs.Reset();
	for (AActor* U : Kept)
	{
		ContactInputs.Add(U);
	}
	for (auto It = Contacts.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || (!Kept.Contains(It.Key().Get()) && !ei::water::fadeOut(It.Value(), DeltaSeconds)))
		{
			It.RemoveCurrent();
		}
	}
	int32 N = 0;
	for (const TPair<TWeakObjectPtr<AActor>, ei::water::Contact>& P : Contacts)
	{
		if (N >= ei::water::MaxUnits)
		{
			break;
		}
		const ei::water::Contact& C = P.Value;
		ContactTexels[N] = FLinearColor(C.position.x, C.position.y, C.position.z, C.radius);
		ContactTexels[ei::water::MaxUnits + N] = FLinearColor(C.heading.x, C.heading.y, C.speed, C.motion);
		ContactTexels[2 * ei::water::MaxUnits + N] = FLinearColor(C.presence, C.phase, 0.0f, 0.0f);
		++N;
	}
	WaterContacts = N;
	PeakWaterContacts = FMath::Max(PeakWaterContacts, N);
	UpdateWaveField(Eye);
	if (N > 0)
	{
		// The render thread reads the rows later: a copy, as the next tick rewrites ContactTexels (AUD-931f50c).
		EITextureUpload::Queue(ContactTexture, ContactRegion, ei::water::MaxUnits * sizeof(FLinearColor), sizeof(FLinearColor),
			ContactTexels.GetData(), SIZE_T(ContactTexels.Num()) * sizeof(FLinearColor));
	}
	WaterMaterial->SetScalarParameterValue(TEXT("ContactCount"), float(N));
	WaterMaterial->SetScalarParameterValue(TEXT("ContactPhase"), ei::water::contactPhase(float(Waves.timeTicks()) * 0.055f));
}

// terrain._level: each liquid material's offset from its authored level.
static std::vector<float> MaterialLevels(const TMap<int32, float>& Offsets)
{
	std::vector<float> Levels(ei::water::Materials, 0.0f);
	for (const TPair<int32, float>& O : Offsets)
	{
		if (O.Key >= 0 && O.Key < ei::water::Materials)
		{
			Levels[size_t(O.Key)] = O.Value;
		}
	}
	return Levels;
}

void AEIMapActor::UpdateWaveField(const FVector& Eye)
{
	// gfx_water_waves (water_interaction.gd step, water_wave_field.gd): the
	// contacts stamp the shared field on the wave clock; the window follows
	// the contact nearest the camera.
	if (!bWaterWaves || !WaterMaterial || !Data || !Data->Terrain)
	{
		return;
	}
	const ei::Terrain& T = *Data->Terrain;
	std::vector<ei::water::waves::Source> Sources;
	float CentreX = 0.0f, CentreZ = 0.0f, Nearest = TNumericLimits<float>::Max();
	for (const TPair<TWeakObjectPtr<AActor>, ei::water::Contact>& P : Contacts)
	{
		// The admitted waders alone stamp the field (water_interaction.gd sends its inputs; AUD-b8271d9).
		if (!P.Key.IsValid() || !ContactInputs.Contains(P.Key) || Sources.size() >= size_t(ei::water::MaxUnits))
		{
			continue;
		}
		const ei::water::waves::Source S = ei::water::waves::source(P.Value);
		Sources.push_back(S);
		const float D = float(FVector::DistSquared(P.Key->GetActorLocation(), Eye));
		if (D < Nearest)
		{
			Nearest = D;
			CentreX = S.x;
			CentreZ = S.z;
		}
	}
	const std::vector<float>* Flow = FlowValues.empty() ? nullptr : &FlowValues;
	const auto Sample = [&T, this, Flow](int32 X, int32 Y) { return ei::water::waves::domainCell(T, LavaFlags, Flow, X, Y); };
	// A flood clears the field and a new current resamples its domain (water_wave_field.gd advance, AUD-2f86e83).
	WaveField.follow(MaterialLevels(WaterOffsets), FlowBuilds);
	if (!WaveField.advance(double(Waves.timeTicks()) * 0.055, CentreX, CentreZ, Sources, Sample))
	{
		return;
	}
	if (!WaveField.valid)
	{
		WaterMaterial->SetVectorParameterValue(TEXT("WaveWindow"), FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
		return;
	}
	constexpr int32 S = ei::water::waves::Size;
	if (!WaveTexture)
	{
		WaveTexture = UTexture2D::CreateTransient(S, S, PF_A32B32G32R32F);
		if (!WaveTexture)
		{
			bWaterWaves = false;
			return;
		}
		WaveTexture->SRGB = false;
		WaveTexture->Filter = TF_Bilinear;
		WaveTexture->AddressX = WaveTexture->AddressY = TA_Clamp;
		WaveTexture->CompressionSettings = TC_HDR;
		WaveTexture->UpdateResource();
		WaterMaterial->SetTextureParameterValue(TEXT("WaveField"), WaveTexture);
	}
	// The render thread copies a snapshot and frees it.
	float* Copy = new float[size_t(S) * S * 4];
	FMemory::Memcpy(Copy, WaveField.state.data(), size_t(S) * S * 4 * sizeof(float));
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, S, S);
	WaveTexture->UpdateTextureRegions(0, 1, Region, S * 4 * sizeof(float), 4 * sizeof(float), reinterpret_cast<uint8*>(Copy),
		[](uint8* Src, const FUpdateTextureRegion2D* R)
		{
			delete[] reinterpret_cast<float*>(Src);
			delete R;
		});
	++WaveUploads;
	const float Cell = ei::water::waves::Cell;
	WaterMaterial->SetVectorParameterValue(TEXT("WaveWindow"),
		FLinearColor(float(WaveField.originX) * Cell, float(WaveField.originZ) * Cell, 1.0f / (float(S) * Cell), 1.0f));
}

bool AEIMapActor::TorchGlow()
{
	static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("EINoTorchGlow"));
	return !bOff && EIGraphicsSettings::On("gfx_torch_glow");
}

float AEIMapActor::TorchScatterMax() const
{
	float Max = 0.0f;
	for (const FTorch& T : Torches) if (const UPointLightComponent* L = T.Light.Get()) Max = FMath::Max(Max, L->VolumetricScatteringIntensity);
	return Max;
}

UMaterialInstanceDynamic* AEIMapActor::AddHalo(UPointLightComponent* Light, float RadiusM)
{
	// gfx.gd torch_halo: a camera-facing additive quad at the light, in the
	// warm fire colour (the shader's raw colour values), the light's child.
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/EI/M_EIHalo.M_EIHalo"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	if (!Base || !Plane || !TorchGlow())
	{
		return nullptr;
	}
	const float Size = ei::gfx::haloSize(RadiusM);
	UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base, this);
	M->SetScalarParameterValue(TEXT("Size"), Size);
	M->SetScalarParameterValue(TEXT("Strength"), 0.0f);
	const ei::lights::Rgb C = ei::lights::FireColor;
	M->SetVectorParameterValue(TEXT("Color"), FLinearColor(C.r, C.g, C.b));
	UStaticMeshComponent* Q = NewObject<UStaticMeshComponent>(this);
	Q->SetStaticMesh(Plane);
	Q->SetMaterial(0, M);
	Q->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Q->SetCastShadow(false);
	Q->bReceivesDecals = false;
	Q->SetBoundsScale(Size);  // the material scales the 1 m plane to Size
	Q->SetupAttachment(Light);
	Q->RegisterComponent();
	++TorchHalos;
	return M;
}

bool AEIMapActor::BindLandLightTable(const std::vector<ei::gfx::PassLight>& Pass, TConstArrayView<FLinearColor> Colours)
{
	if (Pass.size() > GetMax2DTextureDimension()) return false;

	// One row per local source, with position and radius beside its display colour.
	TArray<FLinearColor> Texels;
	Texels.Reserve(int32(Pass.size()) * 2);
	for (int32 I = 0; I < int32(Pass.size()); ++I)
	{
		const auto& P = Pass[I];
		if (P.range <= 0.0f) continue;
		Texels.Emplace(P.pos.x * 100.0f, P.pos.y * 100.0f, P.pos.z * 100.0f, P.range * 100.0f);
		Texels.Add(Colours[I]);
	}
	const int32 Count = Texels.Num() / 2;
	if (Count == 0) return false;
	const int64 Size = Texels.Num() * int64(sizeof(FLinearColor));
	if (!VillageLightTexture || VillageLightTexture->GetSizeY() != Count)
	{
		const TConstArrayView64<uint8> Bytes(reinterpret_cast<const uint8*>(Texels.GetData()), Size);
		UTexture2D* Texture = UTexture2D::CreateTransient(2, Count, PF_A32B32G32R32F, NAME_None, Bytes);
		if (!Texture) return false;
		Texture->SRGB = false;
		Texture->UpdateResource();
		VillageLightTexture = Texture;
		TerrainMaterial->SetTextureParameterValue(VillageLightTable, Texture);
	}
	else if (VillageLightTexels != Texels)
	{
		uint8* Copy = static_cast<uint8*>(FMemory::Malloc(Size));
		FMemory::Memcpy(Copy, Texels.GetData(), Size);
		auto* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, 2, Count);
		VillageLightTexture->UpdateTextureRegions(0, 1, Region, 2 * sizeof(FLinearColor), sizeof(FLinearColor), Copy,
			[](uint8* Data, const FUpdateTextureRegion2D* Area) { FMemory::Free(Data); delete Area; });
	}
	VillageLightTexels = MoveTemp(Texels);
	TerrainMaterial->SetScalarParameterValue(VillageLightCount, float(Count));
	return true;
}

void AEIMapActor::UpdateLandLights(const UEIDaylightSubsystem* Day, float DeltaSeconds)
{
	// The land on channel 1 under the raster light (with the sun, fire and spells): map and hero lights reach it through
	// LAND_RASTER_HLSL, their engine copies keep to the figures on channel 0.
	// Not on a phone: the mobile renderer gives each directional light only its first lighting channel
	// (RendererScene.cpp, MobileDirectionalLights[GetFirstLightingChannelFromMask]), so the sun stood on channel 0 alone
	// and a land on channel 1 got no sun at all: dark, sky-lit and green (owner, Suslanger on the Retroid). There the
	// land stays on channel 0 and takes the map and hero lights from the engine, not LAND_RASTER_HLSL's four.
	const bool bRasterLand = Day && Day->bRasterLit && !Day->HasSceneOverride() && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
	if (bRasterLand != bLandRasterChannel)
	{
		bLandRasterChannel = bRasterLand;
		for (const TWeakObjectPtr<UStaticMeshComponent>& Part : LandParts)
		{
			if (UStaticMeshComponent* C = Part.Get())
			{
				C->SetLightingChannels(!bRasterLand, bRasterLand, false);
			}
		}
	}
	if (!TerrainMaterial)
	{
		return;
	}
	PassMapLights.Reset();
	std::vector<ei::gfx::PassLight> Pass;
	std::vector<int64_t> PassKeys;  // each light's identity for the fading places (AUD-78b05c6)
	TArray<FLinearColor> Colours;
	const auto Register = [&](const FVector& At, float RadiusM, const FLinearColor& Colour, int64_t Key = -1)
	{
		Pass.push_back({ei::Vec3{float(At.X) / 100.0f, float(At.Y) / 100.0f, float(At.Z) / 100.0f}, RadiusM});
		Colours.Add(Colour);
		PassKeys.push_back(Key >= 0 ? Key : int64_t(1) << 40 | int64_t(PassKeys.size()));
	};
	if (bRasterLand)
	{
		for (const FMapLight& M : MapLights)
		{
			// Every record registers, so that a chosen index below MapLights.Num() is that record.
			const UPointLightComponent* L = M.Light.Get();
			Register(L ? L->GetComponentLocation() : FVector::ZeroVector, L ? M.RadiusM : 0.0f, FLinearColor(M.Colour[0], M.Colour[1], M.Colour[2]),
				int64_t(PassKeys.size()));
		}
		if (const AEIHeroLights* Hero = AEIHeroLights::Find(this))
		{
			TArray<FVector> Heroes;
			TArray<uint32> HeroKeys;
			Hero->Positions(Heroes, &HeroKeys);
			for (int32 I = 0; I < Heroes.Num(); ++I)
			{
				// A hero's light by its own component: removing an earlier hero shifts the list, not the key.
				Register(Heroes[I], Hero->HeroRadius, FLinearColor(Hero->HeroR, Hero->HeroG, Hero->HeroB), int64_t(1) << 32 | int64_t(HeroKeys[I]));
			}
		}
	}
	// The original terrain shader adds quest light after applying the painted tile colour, under every lighting mode.
	// The land light table holds the lamp rows first (LandLampRows of them) and the quest rows after them.
	// GitHub #293: under Lumen the campaign land is raster-lit on channel 1, so the quest's point light (channel 0)
	// lit the wagon and tent and never the road under them.
	std::vector<ei::gfx::PassLight> Quests;
	TArray<FLinearColor> QuestColours;
	if (bVillageLightMaterial && (bRasterLand || EIRenderLighting::DrawsSampledLighting()))
	{
		if (const auto* Markers = AEIQuestLights::Find(this))
		{
			const uint32 Rgb = ei::play::QuestLightRgb;
			const FLinearColor Colour(((Rgb >> 16) & 255) / 255.f, ((Rgb >> 8) & 255) / 255.f, (Rgb & 255) / 255.f);
			for (const FVector& At : Markers->ShownPoints())
			{
				Quests.push_back({ei::Vec3{float(At.X) / 100.0f, float(At.Y) / 100.0f, float(At.Z) / 100.0f}, ei::play::QuestLightRadius});
				QuestColours.Add(Colour);
			}
		}
	}
	// CL-145: in a storm the sampled palette loses diffuse light (AUD-ac192ee); the quest's colour loses the same share,
	// or on the darkened wet road it washed the camp pale pink (road 114/73/124 against the verified 64/40/76).
	const float QuestOn = Quests.empty() ? 0.0f : EIFullLight() / UE_PI * (Day ? Day->AppliedDiffuseShare : 1.0f);
	// In villages, each pool stays anchored to its source as the camera pans.
	if (bRasterLand && bVillageLightMaterial && Day->Zone.type == "brief")
	{
		// BindLandLightTable leaves out a source of no range, so the lamp rows are the ones it keeps.
		int32 Lamps = 0;
		for (const ei::gfx::PassLight& P : Pass) Lamps += P.range > 0.0f ? 1 : 0;
		std::vector<ei::gfx::PassLight> Rows = Pass;
		Rows.insert(Rows.end(), Quests.begin(), Quests.end());
		TArray<FLinearColor> RowColours = Colours;
		RowColours.Append(QuestColours);
		if (Lamps > 0 && BindLandLightTable(Rows, RowColours))
		{
			TerrainMaterial->SetScalarParameterValue(LandLampRows, float(Lamps));
			TerrainMaterial->SetScalarParameterValue(TEXT("QuestRadiance"), QuestOn);
			bLandLightTableActive = true;
			bPassPlacesReady = false;
			return;
		}
	}
	// Elsewhere the table holds only the quest rows; the raster land keeps its four nearest lamps below.
	if (!Quests.empty() && BindLandLightTable(Quests, QuestColours))
	{
		TerrainMaterial->SetScalarParameterValue(LandLampRows, 0.0f);
		TerrainMaterial->SetScalarParameterValue(TEXT("QuestRadiance"), QuestOn);
		bLandLightTableActive = true;
		if (!bRasterLand)
		{
			// In sampled lighting the physical source supplies only the ordinary illumination of figures.
			bPassPlacesReady = false;
			return;
		}
	}
	else if (bLandLightTableActive)
	{
		TerrainMaterial->SetScalarParameterValue(VillageLightCount, 0.0f);
		TerrainMaterial->SetScalarParameterValue(LandLampRows, 0.0f);
		TerrainMaterial->SetScalarParameterValue(TEXT("QuestRadiance"), 0.0f);
		bLandLightTableActive = false;
	}
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	// The menu has no pawn: from the map's origin its four were the far lamps, none of them the foreground's pool.
	const FVector Focus = PC && PC->GetPawn() ? PC->GetPawn()->GetActorLocation() : PC && PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraLocation() : GetActorLocation();
	const std::vector<int> Chosen = ei::gfx::passLights(Pass, {float(Focus.X) / 100.0f, float(Focus.Y) / 100.0f, float(Focus.Z) / 100.0f});
	// -EILightProbe (CL-568): the land pass's lights and its choice of four whenever the choice changes.
	static const bool bLightProbe = FParse::Param(FCommandLine::Get(), TEXT("EILightProbe"));
	if (bLightProbe)
	{
		static FString LastChoice;
		FString Choice;
		for (const int C : Chosen) Choice += FString::Printf(TEXT("%lld,"), C >= 0 && C < int32(PassKeys.size()) ? (long long)PassKeys[size_t(C)] : -1ll);
		if (Choice != LastChoice)
		{
			LastChoice = Choice;
			UE_LOG(LogTemp, Display, TEXT("EILightProbe pass candidates=%d maplights=%d chosen=%s focus=%.0f,%.0f"), int32(Pass.size()),
				MapLights.Num(), *Choice, Focus.X, Focus.Y);
		}
		if (const AEIRayShadows* Shadows = AEIRayShadows::Find(this))
		{
			static int32 LastShadowChanges = -1;
			if (Shadows->Changes != LastShadowChanges)
			{
				LastShadowChanges = Shadows->Changes;
				UE_LOG(LogTemp, Display, TEXT("EILightProbe shadows changes=%d selections=%d candidates=%d"), Shadows->Changes, Shadows->Selections, Shadows->Candidates);
			}
		}
	}
	static const FName Names[4] = {TEXT("LandLight0"), TEXT("LandLight1"), TEXT("LandLight2"), TEXT("LandLight3")};
	static const FName ColourNames[4] = {TEXT("LandLightC0"), TEXT("LandLightC1"), TEXT("LandLightC2"), TEXT("LandLightC3")};
	ei::gfx::stepPassPlaces(PassPlaces, PassKeys, Chosen, bPassPlacesReady ? DeltaSeconds : ei::gfx::PassFade);
	bPassPlacesReady = true;
	for (int32 I = 0; I < 4; ++I)
	{
		const ei::gfx::PassPlace& Place = PassPlaces[size_t(I)];
		if (Place.light >= 0 && Place.light < int32(Pass.size()))
		{
			const ei::gfx::PassLight& P = Pass[size_t(Place.light)];
			TerrainMaterial->SetVectorParameterValue(Names[I], FLinearColor(P.pos.x * 100.0f, P.pos.y * 100.0f, P.pos.z * 100.0f, P.range * 100.0f));
			FLinearColor Colour = Colours[Place.light];
			Colour.R *= Place.share;
			Colour.G *= Place.share;
			Colour.B *= Place.share;
			TerrainMaterial->SetVectorParameterValue(ColourNames[I], Colour);
			if (Place.light < MapLights.Num())
			{
				PassMapLights.Add(Place.light, Place.share);
			}
		}
		else
		{
			TerrainMaterial->SetVectorParameterValue(Names[I], FLinearColor::Transparent);
		}
	}
}

namespace
{
const FLinearColor AuthoredTorchColor(0.8f, 0.8f, 0.8f);
}

void AEIMapActor::UpdateLights(float DeltaSeconds)
{
	const double Time = GetWorld()->GetTimeSeconds();
	// HALO_SHADER's night: 1 - smoothstep(0.45, 0.78, mean sun colour); the
	// daylight's sun colour is black in caves, so they always glow.
	HaloNight = 0.0f;
	if (const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this); D && D->IsRunning())
	{
		HaloNight = ei::gfx::haloNight(D->SunColor.r, D->SunColor.g, D->SunColor.b);
	}
	// Under Lumen a map light shows what it adds over the day (ei::gfx::mapLightShare). The remake's tracer adds them whole.
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	if (bPathTracedFoliageFill) ApplyPathTracedFoliage(Day, false);
	const bool bDayShare = Day && Day->IsRunning() && EIRenderLighting::EffectiveMode() == 0;
	const float DayUp = bDayShare ? FMath::Max(0.0f, -ei::daylight::sunDirection(Day->ShownHour, Day->bCave).z) : 0.0f;
	UpdateLandLights(Day, DeltaSeconds);
	// The pass's shares only where the land is on the raster channel (UpdateLandLights' decision; not on a phone).
	const auto LightOver = [&](const std::array<float, 3>& Colour)
	{
		return ei::gfx::mapLightOver(Colour, {Day->SunColor.r, Day->SunColor.g, Day->SunColor.b}, {Day->AmbientColor.r, Day->AmbientColor.g, Day->AmbientColor.b}, DayUp);
	};
	for (int32 MapLight = 0; MapLight < MapLights.Num(); ++MapLight)
	{
		const FMapLight& M = MapLights[MapLight];
		if (UPointLightComponent* L = M.Light.Get())
		{
			// The light keeps a byte colour: the brightest channel goes to its intensity.
			const std::array<float, 3> Over = bDayShare ? LightOver(M.Colour) : M.Colour;
			const float Peak = FMath::Max3(Over[0], Over[1], Over[2]);
			// Field raster lights use the same selection for the terrain and figures.
			const float* PassShare = PassMapLights.Find(MapLight);
			L->SetIntensity(M.Intensity * Peak * ei::maplightpass::factor(bDayShare, bLandRasterChannel, bLandLightTableActive, PassShare));
			const float Reach = bDayShare ? ei::gfx::mapLightReach(M.Colour, {Day->SunColor.r, Day->SunColor.g, Day->SunColor.b}, {Day->AmbientColor.r, Day->AmbientColor.g, Day->AmbientColor.b}, DayUp, M.RadiusM, Day->bRasterLit ? M.HeightM : 0.0f) : M.RadiusM;
			const float Radius = FMath::Max(Reach, 0.01f) * EIUnreal::Scale;
			// UE 5.8 only updates the proxy radius for unshadowed lights (EISetLightRadius, AUD-874a0e9).
			EISetLightRadius(*L, Radius);
			// light_code: lin(colour x falloff), a display value. At the engine's linear falloff the lamps' reach stood 3 x too
			// bright at 0.4 of their strength. The remake's tracer has the linear form.
			L->SetLightFalloffExponent(bDayShare ? 2.2f : 1.0f);
			if (Peak > 0.0f)
			{
				L->SetLightColor(FLinearColor(Over[0] / Peak, Over[1] / Peak, Over[2] / Peak), true);
			}
			L->SetLightingChannels(true, !(Day && Day->bRasterLit), false);
		}
	}
	const std::array<float, 3> FireOver = bDayShare ? LightOver({ei::lights::FireColor.r, ei::lights::FireColor.g, ei::lights::FireColor.b}) : std::array<float, 3>{1.0f, 1.0f, 1.0f};
	const float FireShare = FMath::Max3(FireOver[0], FireOver[1], FireOver[2]);
	const bool bDynamicFirelight = EIGraphicsSettings::On("gfx_firelight");
	const bool bTorchGlow = TorchGlow();
	const std::array<float, 3> OriginalFire = {AuthoredTorchColor.R, AuthoredTorchColor.G, AuthoredTorchColor.B};
	const auto OriginalOver = bDayShare ? LightOver(OriginalFire) : OriginalFire;
	const float OriginalIntensity = EIFullLight() * ei::gfx::FlatLightGain * FMath::Max3(OriginalOver[0], OriginalOver[1], OriginalOver[2]);
	for (FTorch& T : Torches)
	{
		const float Flutter = bDynamicFirelight ? ei::lights::fireFlutter(Time, T.Phase) : 1.0f;
		if (UPointLightComponent* L = T.Light.Get())
		{
			if (T.bEnhanced != bDynamicFirelight)
			{
				// CL-710: retire the shadow slot before replacing its saved torch defaults.
				AEIRayShadows::Forget(this, L);
				T.bEnhanced = bDynamicFirelight;
				const float Range = bDynamicFirelight ? FMath::Max(2.0f, T.Range) : T.Range;
				const ei::lights::Rgb Colour = ei::lights::FireColor;
				// CL-123: Godot's 1 / d fire omni as the unitless light of ei::lights::fireIlluminance, not an
				// inverse-square candela light; off, the original max() light at exponent 1 (AddPointLight).
				L->SetUseInverseSquaredFalloff(false);
				L->SetLightFalloffExponent(bDynamicFirelight ? ei::lights::FireFalloffExponent : 1.0f);
				L->SetIntensityUnits(ELightUnits::Unitless);
				L->SetLightColor(bDynamicFirelight ? FLinearColor(ei::lights::srgbToLinear(Colour.r),
					ei::lights::srgbToLinear(Colour.g), ei::lights::srgbToLinear(Colour.b)) : FLinearColor::White);
				L->SetWorldLocation(T.OriginalPosition + FVector(0.0, 0.0,
					bDynamicFirelight ? ei::lights::fireLift(Range) * EIUnreal::Scale : 0.0f));
				EISetLightRadius(*L, Range * EIUnreal::Scale);
				// PATH_SOURCE_RADIUS: the flame's extent, at most 0.24 m (CL-123: it grew with the range).
				L->SetSourceRadius(bDynamicFirelight ? ei::lights::fireSourceRadius(Range) * EIUnreal::Scale : 0.0f);
				AEIRayShadows::SetBaseShadows(*L, bDynamicFirelight);
				L->SetMaxDrawDistance(bDynamicFirelight ? (ei::gfx::LightFadeBegin + ei::gfx::LightFadeLength) * EIUnreal::Scale : 0.0f);
				L->SetMaxDistanceFadeRange(bDynamicFirelight ? ei::gfx::LightFadeLength * EIUnreal::Scale : 0.0f);
			}
			L->SetVolumetricScatteringIntensity(ei::gfx::torchFog(bTorchGlow));
			L->SetIntensity(bDynamicFirelight ? T.Intensity * Flutter * FireShare : OriginalIntensity);
			L->SetLightingChannels(true, bDayShare, false);  // fire lights grass, which is on channel 1 alone under Lumen
		}
		if (UMaterialInstanceDynamic* H = T.Halo.Get())
		{
			// local_lighting.gd: strength 0.55 x FIRE_HALO x the flutter.
			H->SetScalarParameterValue(TEXT("Strength"), bTorchGlow ? ei::gfx::HaloStrength * ei::lights::FireHalo * Flutter * HaloNight : 0.0f);
		}
	}
	if (LavaCells == 0)
	{
		return;
	}
	// Every 0.25 s: the banks round the focus (the view target) within 85 m of the camera.
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager.Get() : nullptr;
	if (Cam && (LavaScanIn -= DeltaSeconds) <= 0.0f)
	{
		LavaScanIn = ei::lights::Scan;
		auto Godot = [](const FVector& U) { return ei::lights::Vec3{float(U.X / 100.0), float(U.Z / 100.0), float(U.Y / 100.0)}; };
		const AActor* Target = Cam->GetViewTarget();
		const FVector Focus = PC->GetPawn() ? PC->GetPawn()->GetActorLocation() : (Target ? Target->GetActorLocation() : Cam->GetCameraLocation());
		std::vector<int> Before;
		for (const ei::lights::LavaSlot& S : LavaPool)
		{
			if (S.active)
			{
				Before.push_back(S.cell);
			}
		}
		const std::vector<std::size_t> Forgotten = ei::lights::syncLavaFading(LavaPool, EIGraphicsSettings::On("gfx_lava_light") ? ei::lights::chooseLava(Lava, Godot(Cam->GetCameraLocation()), {}, Godot(Focus), Before) : decltype(ei::lights::chooseLava(Lava, Godot(Cam->GetCameraLocation()), {}, Godot(Focus), Before))(), LavaFading);
		// _forget_shadow: a slot moved to another bank, or left unchosen, gives up its shadow now (AUD-ba7f906).
		for (const std::size_t Slot : Forgotten)
		{
			if (int32(Slot) < LavaLights.Num())
			{
				AEIRayShadows::Forget(this, LavaLights[int32(Slot)]);
			}
		}
		++LavaScans;
	}
	ei::lights::stepLava(LavaPool, DeltaSeconds);
	const ei::lights::Rgb C = ei::lights::LavaColor;
	LavaLightsShown = 0;
	for (size_t I = 0; I < LavaPool.size(); ++I)
	{
		const ei::lights::LavaSlot& S = LavaPool[I];
		if (int32(I) >= LavaLights.Num())
		{
			// LAVA_RADIUS 6 m, the original's light scale at the pooled energy.
			UPointLightComponent* L = AddPointLight({S.pos.x, -S.pos.z, S.pos.y},
				FLinearColor(ei::lights::srgbToLinear(C.r), ei::lights::srgbToLinear(C.g), ei::lights::srgbToLinear(C.b)), ei::lights::LavaRadius, I < size_t(ei::lights::LavaShadowLimit));
			FlattenLavaLight(L);
			LavaLights.Add(L);
		}
		UPointLightComponent* L = LavaLights[I];
		AEIRayShadows::SetRetired(L, !S.active);  // an unchosen slot burning down casts no shadow
		const float E = ei::lights::lavaLightEnergy(S, Time);
		L->SetWorldLocation(EIUnreal::PosD(ei::Vec3{S.pos.x, -S.pos.z, S.pos.y}));
		L->SetIntensity(EIFullLight() * E);
		L->SetVisibility(E > 0.001f);
		LavaLightsShown += E > 0.001f ? 1 : 0;
	}
	ei::lights::stepLava(LavaFading, DeltaSeconds);
	for (size_t I = 0; I < LavaFading.size() || int32(I) < LavaFadeLights.Num(); ++I)
	{
		const float E = I < LavaFading.size() ? ei::lights::lavaLightEnergy(LavaFading[I], Time) : 0.0f;
		if (int32(I) >= LavaFadeLights.Num())
		{
			LavaFadeLights.Add(AddPointLight({LavaFading[I].pos.x, -LavaFading[I].pos.z, LavaFading[I].pos.y},
				FLinearColor(ei::lights::srgbToLinear(C.r), ei::lights::srgbToLinear(C.g), ei::lights::srgbToLinear(C.b)), ei::lights::LavaRadius));
			FlattenLavaLight(LavaFadeLights.Last());
			AEIRayShadows::SetRetired(LavaFadeLights.Last(), true);  // the old bank's light burns down without a shadow
		}
		UPointLightComponent* L = LavaFadeLights[I];
		if (I < LavaFading.size())
		{
			L->SetWorldLocation(EIUnreal::PosD(ei::Vec3{LavaFading[I].pos.x, -LavaFading[I].pos.z, LavaFading[I].pos.y}));
			L->SetIntensity(EIFullLight() * E);
		}
		L->SetVisibility(E > 0.001f);
	}
}

bool AEIMapActor::NearestWaveWater(const FVector& Near, FVector& Out) const
{
	if (!Data || !Data->Terrain || Data->Terrain->water.empty())
	{
		return false;
	}
	const ei::Terrain& T = *Data->Terrain;
	const int32 W = T.sectorsX * ei::Terrain::SECTOR;
	const int32 H = T.sectorsY * ei::Terrain::SECTOR;
	double Best = TNumericLimits<double>::Max();
	for (int32 Y = 0; Y < H; ++Y)
	{
		for (int32 X = 0; X < W; ++X)
		{
			const size_t I = size_t(Y) * W + X;
			const uint8 Mat = T.waterMat[I];
			// Visible open water: a waving material at least 0.5 m over the ground.
			if (Mat == 255 || Mat >= T.materials.size() || T.materials[Mat].wave <= 0.0f || T.materials[Mat].type == 4
				|| T.water[I] < T.heightAt(X + 0.5f, Y + 0.5f) + 0.5f)
			{
				continue;
			}
			const FVector At((X + 0.5f) * 100.0f, -(Y + 0.5f) * 100.0f, T.water[I] * 100.0f);
			const double D = FVector::DistSquared2D(At, Near);
			if (D < Best)
			{
				Best = D;
				Out = At;
			}
		}
	}
	return Best < TNumericLimits<double>::Max();
}

const ei::Terrain* AEIMapActor::TerrainData() const
{
	return Data ? Data->Terrain.get() : nullptr;
}

const ei::Mob* AEIMapActor::MobData() const
{
	return Data ? &Data->Mob : nullptr;
}

const std::string* AEIMapActor::SideQuestScript(std::string& Id) const
{
	Id = Data ? Data->QuestMob : std::string();
	return Data && !Data->QuestMob.empty() ? &Data->QuestScript : nullptr;
}

FString AEIMapActor::SideQuest() const
{
	return Data ? FString(UTF8_TO_TCHAR(Data->QuestMob.c_str())) : FString();
}

FEIUnitSpawn AEIMapActor::UnitSpawnFor(const ei::MobObject& O) const
{
	const ei::Terrain& T = *Data->Terrain;
	FEIUnitSpawn S;
	S.Template = UTF8_TO_TCHAR(O.templ.c_str());
	S.Texture = UTF8_TO_TCHAR(O.texture.c_str());
	S.Prototype = UTF8_TO_TCHAR(O.prototype.c_str());
	S.Name = UTF8_TO_TCHAR(O.name.c_str());
	S.Nid = int64(O.nid);
	S.Complexion = FVector(O.complexion.x, O.complexion.y, O.complexion.z);
	for (const std::string& P : O.parts)
	{
		S.Parts.Add(UTF8_TO_TCHAR(P.c_str()));
	}
	// CampaignState.map_unit_record: the prototype's kit, the record's own only when its stats import.
	const ei::Database* KitDb = Data->Game.db.get();
	const ei::play::MapUnitKit Kit = KitDb ? ei::play::mapUnitKit(*KitDb, O.prototype, O.armors, O.weapons, ei::play::mobImports(O.stats, O.needImport), O.spells) : ei::play::MapUnitKit();
	const std::vector<std::string>& WornOut = Kit.found ? Kit.armors : O.armors;
	const std::vector<std::string>& HeldOut = Kit.found ? Kit.weapons : O.weapons;
	S.bHasArmors = Kit.found || O.hasArmors;
	for (const std::string& Q : O.quickItems)
	{
		S.QuickItems.Add(UTF8_TO_TCHAR(Q.c_str()));
	}
	for (const std::string& Q : O.questItems)
	{
		S.QuestItems.Add(UTF8_TO_TCHAR(Q.c_str()));
	}
	S.bHasWeapons = Kit.found || O.hasWeapons;
	if (ei::play::mobImports(O.stats, O.needImport))
	{
		S.ImportStats = TArray<int32>(O.stats.data(), int32(O.stats.size()));
		S.bImportSpells = Kit.ownSpells;
		for (const std::string& Spell : Kit.spells) S.ImportSpells.Add(UTF8_TO_TCHAR(Spell.c_str()));
	}
	for (const std::string& A : WornOut)
	{
		S.Armors.Add(UTF8_TO_TCHAR(A.c_str()));
	}
	for (const std::string& W : HeldOut)
	{
		S.Weapons.Add(UTF8_TO_TCHAR(W.c_str()));
	}
	const ei::Vec3 Ground{O.position.x, O.position.y, T.heightAt(O.position.x, O.position.y) + O.position.z};
	S.Location = EIUnreal::PosD(Ground);
	S.ScriptPlacementZ = O.position.z;
	// The .mob quaternion places the model, whose rest direction is EI -Y.
	const ei::Vec3 Facing = ei::rotate(O.rotation, {0, -1, 0});
	S.Yaw = FMath::RadiansToDegrees(FMath::Atan2(-Facing.y, Facing.x));
	S.Side = O.player;
	auto Logic = [&](const ei::MobLogic& L)
	{
		FEIUnitLogic Out;
		Out.LogicModel = int32(L.logicModel);
		Out.Aggression = L.aggression;
		Out.GuardRadius = L.guardRadius < 0.0f ? -1.0f : L.guardRadius * 100.0f;
		Out.HelpRadius = L.helpRadius;
		Out.AlarmCond = L.alarmCond;
		Out.AlarmRaise = L.alarmRaise;
		Out.AlarmUse = L.alarmUse;
		Out.bAlwaysActive = L.alwaysActive;
		// Home: the guard point, else the map position (ai.gd _home).
		const ei::Vec3 HomeEI = L.hasGuardPoint ? L.guardPoint : O.position;
		Out.Home = EIUnreal::PosD({HomeEI.x, HomeEI.y, T.heightAt(HomeEI.x, HomeEI.y)});
		for (const ei::play::PatrolPoint& P : ei::play::patrolRoute(L))
		{
			FEIPatrolPoint& Pt = Out.Patrol.AddDefaulted_GetRef();
			Pt.Location = EIUnreal::PosD({P.at.x, P.at.y, T.heightAt(P.at.x, P.at.y)});
			for (const ei::play::Glance& G : P.glances)
			{
				Pt.Glances.Add(FEIGlance::FromPatrol(G.angle, float(G.ticks), G.turnSpeed, G.rest));
			}
		}
		return Out;
	};
	if (O.logics.empty())
	{
		S.Logics.Add(Logic(O));
	}
	for (const ei::MobLogic& L : O.logics)
	{
		S.Logics.Add(Logic(L));
	}
	const FEIUnitLogic& First = S.Logics[0];
	S.LogicModel = First.LogicModel;
	S.Aggression = First.Aggression;
	S.GuardRadius = First.GuardRadius;
	S.HelpRadius = First.HelpRadius;
	S.Home = First.Home;
	S.Patrol = First.Patrol;
	return S;
}

bool AEIMapActor::TorchFlameAt(const ei::MobObject& O, ei::Vec3& Out) const
{
	if (!Data || !Data->Terrain) return false;
	ei::Vec3 Place = O.position;
	if (const auto Found = Data->Scenery.Objects.find(O.nid); Found != Data->Scenery.Objects.end())
	{
		if (Found->second.bRemoved) return false;
		Place = Found->second.Current;
	}
	Out = {Place.x + O.torchOffset.x, Place.y + O.torchOffset.y, Data->Terrain->heightAt(Place.x, Place.y) + Place.z + O.torchOffset.z};
	return true;
}

void AEIMapActor::BindTorchFire(const ei::MobObject& O, AEIParticles* Particles, int32 Fire, UStaticMeshComponent* Haze)
{
	if (O.nid == 0 || (!Fire && !Haze)) return;
	ei::Vec3 At;
	if (!TorchFlameAt(O, At)) return;
	TorchFires.Add(O.nid, {Particles, Fire, Haze, O.torchStrength, O.torchOffset, At});
}

void AEIMapActor::PlaceTorch(int64 Nid)
{
	if (!Data || !Data->Terrain) return;
	const auto Found = Data->Scenery.Objects.find(Nid);
	if (Found == Data->Scenery.Objects.end()) return;
	const bool bOut = Found->second.bRemoved;
	const ei::Vec3 Place = Found->second.Current;
	const auto Flame = [&](const ei::Vec3& Offset)
	{
		return ei::Vec3{Place.x + Offset.x, Place.y + Offset.y, Data->Terrain->heightAt(Place.x, Place.y) + Place.z + Offset.z};
	};
	for (FTorch& T : Torches)
	{
		UPointLightComponent* L = T.Nid == Nid ? T.Light.Get() : nullptr;
		if (!L) continue;
		// The halo is the light's child and goes with it.
		L->SetVisibility(!bOut, true);
		if (bOut) continue;
		const ei::Vec3 At = Flame(T.Offset);
		T.OriginalPosition = EIUnreal::PosD(At);
		const float Range = T.bEnhanced ? FMath::Max(2.0f, T.Range) : T.Range;
		L->SetWorldLocation(T.OriginalPosition + FVector(0.0, 0.0, T.bEnhanced ? ei::lights::fireLift(Range) * EIUnreal::Scale : 0.0f));
	}
	if (FTorchFire* F = TorchFires.Find(Nid))
	{
		AEIParticles* Particles = F->Particles.Get();
		if (!Particles) return;
		if (bOut)
		{
			// ParticleFx.delete: the emission stops and the last flames die out.
			if (F->Fire) Particles->StopEffect(F->Fire);
			Particles->PlaceHaze(F->Haze.Get(), nullptr);
			TorchFires.Remove(Nid);
			return;
		}
		const ei::Vec3 At = Flame(F->Offset);
		F->At = At;
		if (F->Fire) Particles->MoveEffect(F->Fire, At, 1);
		Particles->PlaceHaze(F->Haze.Get(), &At);
	}
}

bool AEIMapActor::TorchStateForTest(int64 Nid, FVector& Light, bool& bLit, ei::Vec3& Fire, bool& bBurning) const
{
	bool bFound = false;
	bLit = bBurning = false;
	for (const FTorch& T : Torches)
		if (const UPointLightComponent* L = T.Nid == Nid ? T.Light.Get() : nullptr)
		{
			bFound = true;
			Light = T.OriginalPosition;
			bLit = L->IsVisible();
		}
	if (const FTorchFire* F = TorchFires.Find(Nid))
	{
		const AEIParticles* Particles = F->Particles.Get();
		bBurning = Particles && F->Fire && Particles->HasEffect(F->Fire);
		Fire = F->At;
	}
	return bFound;
}

void AEIMapActor::AddTorchLight(const ei::MobObject& O)
{
	if (O.torchStrength <= 0.0f)
	{
		return;
	}
	// AUD-99f648e: where the object stands now (an added torch, or a map built after its scene was restored).
	ei::Vec3 At;
	const bool bShown = TorchFlameAt(O, At);
	if (!bShown)
	{
		At = {O.position.x + O.torchOffset.x, O.position.y + O.torchOffset.y,
			Data->Terrain->heightAt(O.position.x, O.position.y) + O.position.z + O.torchOffset.z};
	}
	// The TORCH record's light (particle_system.gd setup_zone): colour
	// (0.8, 0.8, 0.8) at the fire, radius = size x 10.
	// gfx_firelight (local_lighting.gd apply_particle): the warm fire colour at
	// 1.7 x, raised min(range x 0.1, 0.45) m into the flame, flickering in Tick.
	const float Range = O.torchStrength * 10.0f;
	UPointLightComponent* Fire = AddPointLight(FVector(At.x, At.y, At.z), FLinearColor::White, Range, false, true);
	Fire->SetIntensity(EIFullLight() * ei::gfx::FlatLightGain * AuthoredTorchColor.R);
	// gfx_torch_glow: fire lights scatter strongly in the mist; off, as any light (GitHub #184).
	Fire->SetVolumetricScatteringIntensity(ei::gfx::torchFog(TorchGlow()));
	const float EnhancedRange = FMath::Max(2.0f, Range);
	TorchesUnderLava += UnderLavaEI(At.x, At.y, At.z) ? 1 : 0;
	// CL-123: the unitless centre illuminance (ei::lights::fireIlluminance) of the energy 1 TORCH light x FIRE_ENERGY.
	Torches.Add({Fire, Fire->GetComponentLocation(), Range, EIFullLight() * ei::lights::FireEnergy * ei::lights::FireCentreGain / EnhancedRange,
		ei::lights::firePhase({At.x, At.y, At.z}), UnderLavaEI(At.x, At.y, At.z) ? nullptr : AddHalo(Fire, EnhancedRange), false, O.nid, O.torchOffset});
	if (!bShown) Fire->SetVisibility(false, true);
}

void AEIMapActor::PlaceQuestUnits(int32 AfterMobs)
{
	if (WaitingQuestUnits.empty() || !Data) return;
	// The overlays' records in their order (the zone's object list holds them as merged).
	std::vector<uint32_t> Now;
	for (const auto& [After, Nid] : WaitingQuestUnits)
		if (AfterMobs < 0 || After == AfterMobs) Now.push_back(Nid);
	if (Now.empty()) return;
	for (const ei::MobObject& O : Data->Mob.objects)
		if (O.kind == "UNIT" && std::find(Now.begin(), Now.end(), O.nid) != Now.end())
		{
			FEIUnitSpawn& S = UnitSpawns.Add_GetRef(UnitSpawnFor(O));
			S.bRetired = RetiredQuestUnits.count(O.nid) > 0;
		}
	std::erase_if(WaitingQuestUnits, [AfterMobs](const auto& W) { return AfterMobs < 0 || W.first == AfterMobs; });
}

int32 AEIMapActor::AddMob(const FString& File, ei::Mob& Out, EEIMobLoad LoadMode)
{
	// vm.gd _add_mob: the original AddMob (builtin 0xa0) loads a .mob into
	// the zone once (compared ignoring case), like the zone's own.
	std::vector<std::string> Added;
	// EI-Rebuild LoadMapObjects bypasses LoadMobFile's name list in both directions.
	if (LoadMode == EEIMobLoad::Once)
	{
		for (int32 I = 0; I < AddedMobs.Num(); ++I)
			if (!AddedMobModes.IsValidIndex(I) || AddedMobModes[I] == uint8(EEIMobLoad::Once))
				Added.push_back(TCHAR_TO_UTF8(*AddedMobs[I]));
	}
	const std::string Name = TCHAR_TO_UTF8(*File);
	// AUD-c23426e: a file added before is refused before it is read (the original adds each name once).
	if (!Data || ei::script::mobAdded(Added, Name))
	{
		return INDEX_NONE;
	}
	const ei::Bytes Bytes = Data->Game.readFile("maps/" + Name);
	++AddedMobReads;
	if (Bytes.empty())
	{
		return INDEX_NONE;
	}
	Out = ei::Mob::load(Bytes);
	AddedMobs.Add(File);
	AddedMobModes.Add(uint8(LoadMode));
	if (LoadMode != EEIMobLoad::ObjectsOnly)
		AddedScripts.emplace_back(TCHAR_TO_UTF8(*File.ToLower()), Out.scriptText);
	// Its units, for the game mode to spawn (world.spawn_unit): a NID the zone
	// already has gets a fresh runtime id (world.gd new_uid), the same on a
	// reload, which adds the same files in the same order.
	std::vector<int64_t> Taken;
	for (const FEIUnitSpawn& S : UnitSpawns)
	{
		Taken.push_back(S.Nid);
	}
	for (const ei::MobObject& O : Data->Mob.objects)
	{
		Taken.push_back(int64_t(O.nid));
	}
	const int32 First = UnitSpawns.Num();
	ei::Mob New;
	New.diplomacy = Out.diplomacy;
	for (const ei::MobObject& O : Out.objects)
	{
		if (O.kind == "UNIT" && !O.templ.empty())
		{
			FEIUnitSpawn S = UnitSpawnFor(O);
			if (std::find(Taken.begin(), Taken.end(), int64_t(S.Nid)) != Taken.end())
			{
				S.Nid = LastRuntimeId = ei::script::distinctId(LastRuntimeId, Taken);
				++RenumberedUnits;
			}
			Taken.push_back(S.Nid);
			if (!O.questInfo.empty()) AddedQuestUnits.emplace_back(S.Nid, O.questInfo);
			UnitSpawns.Add(S);
			New.objects.push_back(O);
		}
	}
	// world.gd add_mob_objects: the objects with a template and a NID the zone
	// does not know yet (levers, magic traps, scenery, torches).
	std::set<uint32_t> Have;
	for (const ei::MobObject& O : Data->Mob.objects)
	{
		Have.insert(O.nid);
	}
	// Units and scenery share the script identity space: a prop with an earlier or this file's unit's ID would make
	// the reload's identity plan refuse the zone (AUD-a192bc9), so it is skipped as a known object's is.
	for (const int64_t Nid : Taken)
	{
		Have.insert(uint32_t(Nid));
	}
	for (const ei::MobObject& O : Out.objects)
	{
		// A magic trap is set up from its logic record whatever its model (0x5927c0's type-7 branch, AUD-6bb464f).
		if (ei::mobObjectSetUp(O) && Have.insert(O.nid).second)
		{
			New.objects.push_back(O);
			Data->Mob.objects.push_back(O);
		}
	}
	Data->Scenery.RecordKeys=ei::scenery::recordKeys(Data->Mob);
	AddQueryObjects(New, {});
	if (UEIGridNav* GridNav = UEIGridNav::Get(this))
	{
		for (const ei::MobObject& O : New.objects)
		{
			if (O.kind != "UNIT" && !O.templ.empty())
			{
				GridNav->ObjectAdded(O, Data->QueryModels[O.templ]);
			}
		}
	}
	{
		TGuardValue<bool> AddedMobGuard(bPlacingAddedMob, true);
		SpawnLevers();
	}
	if (UEITrapSubsystem* Traps = UEITrapSubsystem::Get(this))
	{
		Traps->AddFromMob(New, *Data->Terrain);
	}
	PlaceAddedScenery(New);
	for (const ei::MobObject& O : New.objects)
	{
		if (O.kind == "TORCH")
		{
			AddTorchLight(O);
		}
	}
	// The caller sees the units and the objects that joined, and the script.
	Out.objects = std::move(New.objects);
	return First;
}

double AEIMapActor::QuantizedHeightAtEI(float X, float Y) const
{
	return Data ? Data->QueryHeights.query(X,Y) : 0.0;
}

bool AEIMapActor::StandsOnFloor(const FVector& Impact) const
{
	if (bArenaCoordinates || !Data || Data->QueryHeights.width() <= 0) return true;
	return Impact.Z <= Data->QueryHeights.query(Impact.X / 100.0, -Impact.Y / 100.0) * 100.0 + 50.0;
}

void AEIMapActor::AddQueryObjects(const ei::Mob& Mob, const std::vector<ei::PlacedPart>& Parts)
{
	if (!Data) return;
	// Reuse the immutable models already decoded for placed parts. Added .mob
	// files resolve only templates this map has not seen before.
	if (!Parts.empty())
	{
		std::unordered_map<const ei::Fig*,std::shared_ptr<const ei::FigModel>> Owners;
		for (const auto& Model : Data->Models) if (Model)
			for (const auto& Part : Model->parts) if (Part.hasFig) Owners.emplace(&Part.fig,Model);
		for (const auto& Part : Parts) if (!Part.isUnit && Part.fig)
			if (const auto Found = Owners.find(Part.fig); Found != Owners.end()) Data->QueryModels.emplace(Part.templ,Found->second);
	}
	for (const auto& Record : Mob.objects)
	{
		if (Record.kind == "UNIT" || Record.templ.empty()) continue;
		auto& Model = Data->QueryModels[Record.templ];
		if (!Model) Model = std::make_shared<ei::FigModel>(Data->Game.model(Record.templ));
		Data->QueryScriptKeys[int64(Record.nid)]=Data->QueryHeights.addObject(Record,Model);
	}
	Stats.Add(TEXT("quantized_floor_cells"), double(Data->QueryHeights.floorCells()));
	Stats.Add(TEXT("quantized_floor_objects"), double(Data->QueryHeights.objects()));
}

ei::Vec3 AEIMapActor::MovedObjectPosition(int64 Nid,const ei::Vec3& Position) const
{
 return Data ? ei::catacomb::movedPosition(Data->CatacombMoves,Nid,Position) : Position;
}

bool AEIMapActor::SetQueryObjectPosition(int64 Nid, const ei::Vec3& Position)
{
 if(!Data)return true;ei::navheight::ObjectChange Change;Change.nid=Nid;Change.position=MovedObjectPosition(Nid,Position);
 if(!ApplySceneryChanges({Change}))return false;
 if (UEIGridNav* GridNav = UEIGridNav::Get(this)) GridNav->ObjectMoved(Nid, *Change.position);
 Data->QueryHeights.moveObject(Data->QueryScriptKeys.count(Nid)?Data->QueryScriptKeys.at(Nid):Nid,*Change.position);Data->ScriptSceneChanges[Nid]=Change;Stats.Add(TEXT("quantized_object_refreshes"),double(Data->QueryHeights.objectRefreshes()));return true;
}

bool AEIMapActor::RemoveQueryObject(int64 Nid)
{
 if(!Data)return true;ei::navheight::ObjectChange Change;Change.nid=Nid;Change.removed=true;
 if(!ApplySceneryChanges({Change}))return false;if (UEIGridNav* GridNav = UEIGridNav::Get(this)) GridNav->ObjectRemoved(Nid);Data->QueryHeights.removeObject(Data->QueryScriptKeys.count(Nid)?Data->QueryScriptKeys.at(Nid):Nid);Data->ScriptSceneChanges[Nid]=Change;return true;
}

bool AEIMapActor::NavGridSources(ei::nav::CellSource& Cells, std::vector<ei::nav::ObjectSource>& Objects) const
{
	if (!Data || !Data->Terrain)
	{
		return false;
	}
	// The file's bytes restore each record's authored rotation while the mob is
	// the file's own: a merged side quest or a fixture has other records.
	// The base map's records keep their authored rotations with a side quest merged too, and the quest's records
	// take theirs from its own .mob; before, an active quest dropped the recovery for every object (AUD-0c1192d).
	const ei::Bytes File = !SceneryFactory && !Data->MobFile.empty() ? Data->Game.readFile("maps/" + Data->MobFile + ".mob") : ei::Bytes();
	const ei::Bytes QuestFile = !SceneryFactory && !Data->QuestMob.empty() ? Data->Game.readFile("maps/" + Data->QuestMob + ".mob") : ei::Bytes();
	Objects = ei::nav::mapObjects(Data->Mob,
		[this](const std::string& Templ) -> std::shared_ptr<const ei::FigModel>
		{
			auto& Model = Data->QueryModels[Templ];
			if (!Model) Model = std::make_shared<ei::FigModel>(Data->Game.model(Templ));
			return Model;
		}, File.empty() ? nullptr : &File, QuestFile.empty() ? nullptr : &QuestFile);
	Cells = ei::nav::cellSource(*Data->Terrain, Data->Game.tiledesc);
	return true;
}

void AEIMapActor::SetQueryObjectMorph(int64 Nid, float Morph)
{
	// Grid relocation can immediately query standing support for a displaced unit.
	if (Data) Data->QueryHeights.morphObject(Data->QueryScriptKeys.count(Nid)?Data->QueryScriptKeys.at(Nid):Nid,Morph);
	if (UEIGridNav* GridNav = UEIGridNav::Get(this)) GridNav->ObjectMorph(Nid, Morph);
}

std::vector<ei::navheight::ObjectChange> AEIMapActor::QuerySceneChanges() const
{
	std::vector<ei::navheight::ObjectChange> Out;
	if (Data) for (const auto& Pair : Data->ScriptSceneChanges) Out.push_back(Pair.second);
	return Out;
}

bool AEIMapActor::RestoreQuerySceneChanges(const std::vector<ei::navheight::ObjectChange>& Changes)
{
	if(!Data)return true;auto Adapted=Changes;
	for(auto& Change:Adapted)if(Change.position)Change.position=MovedObjectPosition(Change.nid,*Change.position);
	if(!ApplySceneryChanges(Adapted))return false;
	for(const auto& Change:Adapted){if (UEIGridNav* GridNav = UEIGridNav::Get(this)){if(Change.removed)GridNav->ObjectRemoved(Change.nid);else if(Change.position)GridNav->ObjectMoved(Change.nid,*Change.position);}
		const int64 Key=Data->QueryScriptKeys.count(Change.nid)?Data->QueryScriptKeys.at(Change.nid):Change.nid;if(Change.removed)Data->QueryHeights.removeObject(Key);else if(Change.position)Data->QueryHeights.moveObject(Key,*Change.position);Data->ScriptSceneChanges[Change.nid]=Change;}return true;
}

#if WITH_DEV_AUTOMATION_TESTS
const ei::GameData* AEIMapActor::OwnedGameDataForTest() const{return Data ? &Data->Game : nullptr;}

void AEIMapActor::InitializeQueryFixture(std::unique_ptr<ei::Terrain> Terrain, const ei::Mob& Mob,
	const std::map<std::string,std::shared_ptr<const ei::FigModel>>& Models)
{
	Data = MakeShared<FEIMapData>();
	Data->Terrain = std::move(Terrain); Data->Mob = Mob; Data->QueryModels = Models;Data->Scenery.RecordKeys=ei::scenery::recordKeys(Mob);
	Data->QueryHeights.build(*Data->Terrain);
	AddQueryObjects(Mob,{});
}
#endif

void AEIMapActor::PlaceAddedScenery(const ei::Mob& Extra)
{
	// world.gd add_mob_objects never joins map.object_nodes: no see-through number for these.
	TGuardValue<bool> AddedMobGuard(bPlacingAddedMob, true);
	// map.place_object for the added scenery: each part its own static
	// component at its rest transform, colliding like the zone's (the navmesh
	// round it updates); levers draw themselves, units are spawned.
	ei::Mob Scenery;
	for (const ei::MobObject& O : Extra.objects)
	{
		if (O.kind != "UNIT" && !O.templ.empty())  // a model-free trap has nothing to show; a lever is bound cache-only below
		{
			Scenery.objects.push_back(O);
		}
	}
	int32 Missing = 0;
	std::vector<ei::PlacedUnit> NoUnits;
	const std::vector<ei::PlacedPart> Parts = ei::placeObjects(Data->Game, *Data->Terrain, Scenery, Data->Models, &Missing, &NoUnits);
	TArray<FString> Names;
	for (const ei::PlacedPart& P : Parts)
	{
		Names.AddUnique(UTF8_TO_TCHAR(P.texture.c_str()));
	}
	PrepareFigureImages(Names);
	std::map<std::string,ei::wind::SwayCount> AddedSway;std::set<std::string> Counted;std::map<std::string,ei::Image> Images;
	if(bWind)for(const auto& P:Parts)if(P.fig && P.templ.rfind("nafl",0)==0 && Counted.insert(P.templ+"|"+P.texture+"|"+P.part).second)
	{
		auto Found=Images.find(P.texture);if(Found==Images.end())Found=Images.emplace(P.texture,Data->Game.loadImage(P.texture)).first;
		const auto Built=ei::fig::build(*P.fig,P.complexion);ei::wind::countCutOut(AddedSway[P.templ+"|"+P.texture],Found->second,Built.uv,Built.indices);
	}
	std::set<int64> AddedNids;TArray<FBox2D> Dirty;
	for (const ei::PlacedPart& P : Parts)
	{
		if (P.isUnit || !P.fig)
		{
			continue;
		}
		if (const ei::MobObject& Lever = Scenery.objects[size_t(P.object)]; Lever.kind == "LEVER")
		{
			// As the zone's levers: AEILever draws and collides itself, and SetCP and removal reach it through the
			// cache-only binding (AUD-d616d73).
			RegisterSceneryPart(P,Lever,nullptr,false,0,ei::scenery::bounds(ei::fig::build(*P.fig,P.complexion)),int64(Lever.nid),true);
			continue;
		}
		ei::FigMesh Built = ei::fig::build(*P.fig, P.complexion, EIRenderLighting::FigureZeroNormal(P.templ.rfind("nafl", 0) == 0));
		ei::gfx::alignNormals(Built.positions, Built.normals, Built.indices);
		const auto& Record=Scenery.objects[size_t(P.object)];
		const auto Sway=AddedSway.find(P.templ+"|"+P.texture);const bool bSways=Sway!=AddedSway.end() && ei::wind::sways(Sway->second);
		UMaterialInstanceDynamic* Material = bSways?FoliageMaterial(UTF8_TO_TCHAR(P.texture.c_str())):FigureMaterial(UTF8_TO_TCHAR(P.texture.c_str()));
		const float Stiff=Record.name.size()>=6 && FCString::Strnicmp(UTF8_TO_TCHAR(Record.name.c_str()),TEXT("cactus"),6)==0?1.f:0.f;
		ei::scenery::Geometry Geometry;
		const auto Bounds=ei::scenery::append(Geometry,Built,ei::scenery::localAt(P,P.objectPosition),bSways,Stiff,bGroundContact);
		EIUnreal::FMeshInput In;
		In.bUVTangents = Data->ReliefMaterials.Contains(Material);
		In.Positions = &Geometry.Mesh.positions;
		In.Normals = &Geometry.Mesh.normals;
		In.UV = &Geometry.Mesh.uv;
		In.Indices = &Geometry.Mesh.indices;
		if(bSways){In.UV1=&Geometry.Root;In.UV2=&Geometry.Height;}In.UV3=&Geometry.Contact;
		UStaticMesh* Mesh = EIUnreal::BuildMesh(this, In, Material, bCollision);
		if (!Mesh)
		{
			continue;
		}
		Meshes.Add(Mesh);
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
		C->SetMobility(EComponentMobility::Static);
		C->SetStaticMesh(Mesh);
		C->bReceivesDecals = P.part.rfind("base", 0) == 0;  // a floor takes the ground marks (CL-529)
		if (bCollision)
		{
			C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			if (P.part.rfind("crown", 0) == 0 || P.part.rfind("empty", 0) == 0)
			{
				C->SetCanEverAffectNavigation(false);
				C->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
				SightPass.Add(C);
			}
		}
		else
		{
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
		C->SetupAttachment(RootComponent);
		C->SetRelativeLocation(EIUnreal::PosD(P.objectPosition));
		C->RegisterComponent();
		AddInstanceComponent(C);
		RegisterSceneryPart(P,Record,Material,bSways,Stiff,Bounds,int64(Record.nid));
		auto& Binding=Data->Scenery.Objects[int64(Record.nid)];Binding.bPromoted=true;
		Binding.Dynamic.push_back({C});AddedNids.insert(int64(Record.nid));
		if(Bounds.valid){FBox2D Region(ForceInit);for(int Corner=0;Corner<8;++Corner){const auto At=ei::rotate(P.rotation,{Corner&1?Bounds.high.x:Bounds.low.x,Corner&2?Bounds.high.y:Bounds.low.y,Corner&4?Bounds.high.z:Bounds.low.z});Region+=FVector2D(P.position.x+At.x,P.position.y+At.y);}Dirty.Add(Region.ExpandBy(ei::grass::SceneryRadius+ei::grass::Pressure::Push));}
		++AddedSceneryParts;
	}
	for(int64 Nid:AddedNids)RefreshSceneryCaches(Nid);
	if(!AddedNids.empty()){UploadSceneryCover();NotifySceneryChanged(Dirty);}
}

void AEIMapActor::MergeSideQuest(const FString& Terrain, const FString& MobName)
{
	// Session: the active side quest that plays in this zone has its .mob's
	// new units and objects added (spawn_units / add_mob_objects: not a known
	// NID, not an object without a template) and its script merged by the
	// VM. The quest is the campaign's active one for this map (EISideQuests,
	// SideQuests.active_in); -EISideQuest=<id> forces one (smoke runs).
	Data->QuestMob.clear();
	Data->QuestScript.clear();
	Data->TrapDiplomacy.clear();
	QuestLevers.Reset();
	RetiredQuestLevers.Reset();
	WaitingQuestUnits.clear();
	RetiredQuestUnits.clear();
	QuestOverlays.Reset();
	QuestUnitsAfterMobs = 0;
	std::map<uint32_t, uint32_t> MovedQuestIds;
	FString Quest;
	if (!FParse::Value(FCommandLine::Get(), TEXT("EISideQuest="), Quest) || Quest.IsEmpty())
	{
		// AUD-66cd140: by the zone's terrain, which the quest's #res names (its .mob may be named otherwise).
		Quest = EISideQuests::ActiveForMap(this, Terrain, MobName);
		if (const UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(this); Lmp && Lmp->Active()) Quest = Lmp->QuestForMob(this, MobName);
	}
	// CL-322 / CL-730: every overlay a restored zone's rows hold keeps its records' places; only Quest plays.
	const std::vector<ei::savedlayout::QuestOverlay> Overlays = EISideQuests::OverlaysForMap(this, Quest);
	if (Overlays.empty())
	{
		return;
	}
	// CL-729: a quest unit whose NID one of the zone's AddMob files also uses (gz7g's ambush brigand 1000084 and
	// z7q1's GoGo) moves to a fresh NID, and the quest script's references follow (ei::sidequests::questIdRemap). The
	// quest maps were made for the multiplayer maps, which add none of these files. Units only: the host decides a
	// unit's id and a guest sees it as a replica, while objects keep the one rule on every seat (a NID the zone has).
	std::set<uint32_t> Have, Added;
	for (const ei::MobObject& O : Data->Mob.objects) Have.insert(O.nid);
	for (const std::string& File : ei::sidequests::addMobFiles(Data->Mob.scriptText))
	{
		const ei::Bytes Bytes = Data->Game.readFile("maps/" + File);
		if (Bytes.empty()) continue;
		for (const ei::MobObject& O : ei::Mob::load(Bytes).objects)
		{
			if (!Have.count(O.nid)) Added.insert(O.nid);
		}
	}
	ei::Mob Q;
	std::string Id;
	int32 Units = 0, Objects = 0, RetiredOverlays = 0;
	std::set<std::string> RetiredIds;
	for (const ei::savedlayout::QuestOverlay& Overlay : Overlays)
	{
		// Only map.txt is needed: open the archive's index, not the whole .mq (load audit, third sweep).
		std::unique_ptr<ei::ResArchive> Arc = EISideQuests::OpenArchive(Data->Game, Overlay.id);
		const ei::Bytes MapTxt = Arc ? Arc->read(Overlay.id + "/map.txt") : ei::Bytes();
		const std::string Zone = ei::play::sideQuestMap(std::string(MapTxt.begin(), MapTxt.end()));
		if (!ei::sidequests::questPlaysOn(Zone, TCHAR_TO_UTF8(*Terrain), TCHAR_TO_UTF8(*MobName)) && !EILmp::Active(this))
		{
			UE_LOG(LogEIMap, Warning, TEXT("side quest %s plays on '%s', not %s"), UTF8_TO_TCHAR(Overlay.id.c_str()), UTF8_TO_TCHAR(Zone.c_str()), *Terrain);
			continue;
		}
		ei::Mob M = ei::Mob::load(Data->Game.readFile("maps/" + Overlay.id + ".mob"));
		std::map<uint32_t, uint32_t> Moved;
		if (Overlay.moved)
		{
			std::vector<uint32_t> QuestUnits;
			for (const ei::MobObject& O : M.objects)
			{
				if (O.kind == "UNIT") QuestUnits.push_back(O.nid);
			}
			Moved = ei::sidequests::questIdRemap(QuestUnits, Added);
			for (const auto& [From, To] : Moved) Added.insert(To);  // the next overlay's fresh ids follow these
			for (ei::MobObject& O : M.objects)
			{
				const auto It = O.kind == "UNIT" ? Moved.find(O.nid) : Moved.end();
				if (It != Moved.end()) O.nid = It->second;
			}
		}
		for (const ei::MobObject& O : M.objects)
		{
			// PAR-605b312: a model-less magic trap too, as AddMob (before: dropped here). A retired quest keeps only its
			// unit records' places (Godot drops its units and objects once the quest no longer plays).
			if (Have.count(O.nid) || (O.kind != "UNIT" && (Overlay.retired || !ei::mobObjectSetUp(O))))
			{
				continue;
			}
			Data->Mob.objects.push_back(O);
			Have.insert(O.nid);
			if (O.kind == "MAGIC_TRAP") Data->TrapDiplomacy[O.nid] = M.diplomacy;
			if (O.kind != "UNIT")
			{
				++Objects;
				continue;
			}
			if (Overlay.retired) RetiredQuestUnits.insert(O.nid);
			else ++Units;
			// CL-324: the restored rows put the saved AddMob files' units first; the quest's wait for PlaceQuestUnits.
			if (!O.templ.empty() && Overlay.after > 0) WaitingQuestUnits.push_back({Overlay.after, O.nid});
		}
		FEISavedQuestOverlay& Saved = QuestOverlays.AddDefaulted_GetRef();
		Saved.Id = UTF8_TO_TCHAR(Overlay.id.c_str());
		Saved.AfterMobs = Overlay.after;
		Saved.bMovedIds = Overlay.moved;
		if (Overlay.retired)
		{
			++RetiredOverlays;
			RetiredIds.insert(ei::lower(Overlay.id));
			continue;
		}
		M.scriptText = ei::sidequests::remapObjectIds(M.scriptText, Moved);
		MovedQuestIds = Moved;
		Stats.Add(TEXT("side_quest_moved_ids"), double(Moved.size()));
		QuestUnitsAfterMobs = Overlay.after;
		Q = std::move(M);
		Id = Overlay.id;
	}
	Stats.Add(TEXT("side_quest_retired"), double(RetiredOverlays));
	// CL-732 (Q-184 A): a retired quest's marked levers go back to the campaign map's records (its own state, not
	// cycling, usable). The record already is the campaign's (no merged quest changes it); the arrival applies the
	// state and permission over the saved rows the quest's use left (AEIPlayGameMode::RestoreSnapshot).
	if (!RetiredIds.empty())
	{
		const ei::Bytes LmpLevers = Data->Game.readFile("maps/" + std::string(TCHAR_TO_UTF8(*MobName.ToLower())) + "-lmp.mob");
		for (const ei::MobObject& O : LmpLevers.empty() ? std::vector<ei::MobObject>() : ei::Mob::load(LmpLevers).objects)
		{
			if (O.kind != "LEVER" || !RetiredIds.count(ei::lower(O.questInfo)) || ei::lower(O.questInfo) == ei::lower(Id)) continue;
			for (const ei::MobObject& Own : Data->Mob.objects)
			{
				if (Own.nid == O.nid && Own.kind == "LEVER") RetiredQuestLevers.Add({int64(O.nid), Own.leverState});
			}
		}
		Stats.Add(TEXT("side_quest_retired_levers"), double(RetiredQuestLevers.Num()));
	}
	Stats.Add(TEXT("side_quest_retired_units"), double(RetiredQuestUnits.size()));
	if (Id.empty())
	{
		UE_LOG(LogEIMap, Display, TEXT("no side quest plays on %s: %d retired overlays keep %d unit records"), *Terrain, RetiredOverlays,
			int32(RetiredQuestUnits.size()));
		Stats.Add(TEXT("side_quest_merged"), 0.0);
		return;
	}
	Quest = UTF8_TO_TCHAR(Id.c_str());
	// side_quests.gd _lmp_bindings (AUD-4006131): the names the quest takes from its zone's multiplayer map are
	// declared and bound on this zone too, and the objects only that map has are added. Every seat builds its
	// map here, so the guest's scenery has them as the host's does.
	const ei::Bytes LmpFile = Data->Game.readFile("maps/" + std::string(TCHAR_TO_UTF8(*MobName.ToLower())) + "-lmp.mob");
	const ei::Mob Lmp = LmpFile.empty() ? ei::Mob() : ei::Mob::load(LmpFile);
	const ei::script::LmpBindings Bound = Lmp.scriptText.empty() ? ei::script::LmpBindings{Q.scriptText, {}}
		: ei::script::lmpBindings(Q.scriptText, Data->Mob.scriptText, Lmp.scriptText);
	int32 LmpObjects = 0;
	for (const ei::MobObject& O : Lmp.objects)
	{
		if (!ei::mobObjectSetUp(O) || Have.count(O.nid)
			|| std::find(Bound.objects.begin(), Bound.objects.end(), O.nid) == Bound.objects.end()) continue;
		Data->Mob.objects.push_back(O);
		Have.insert(O.nid);
		if (O.kind == "MAGIC_TRAP") Data->TrapDiplomacy[O.nid] = Lmp.diplomacy;
		++Objects;
		++LmpObjects;
	}
	// side_quests.gd prepare_levers (AUD-94c3446): the LMP map's levers marked for this quest cycle as there
	// (z19q3's teleport panels TCP-A / TCP-B, off and non-cycling on the campaign map for q72h). Their start
	// state is applied when the quest's script starts (UEIScriptSubsystem), after any saved lever rows.
	for (const ei::MobObject& O : Lmp.objects)
	{
		if (O.kind != "LEVER" || FString(UTF8_TO_TCHAR(O.questInfo.c_str())).ToLower() != Quest.ToLower()) continue;
		for (ei::MobObject& Own : Data->Mob.objects)
		{
			if (Own.nid != O.nid || Own.kind != "LEVER") continue;
			Own.leverCycled = O.leverCycled;
			QuestLevers.Add({int64(O.nid), O.leverState});
		}
	}
	Data->QuestMob = Id;
	// The bindings bring declarations from the zone's multiplayer map too (z7q1's GoGo = GetObjectByID( "1000084" )).
	Data->QuestScript = ei::sidequests::remapObjectIds(Bound.text, MovedQuestIds);
	UE_LOG(LogEIMap, Display, TEXT("side quest %s merged on %s: %d units, %d objects, %d moved ids, %d units wait for the saved AddMob files, %d retired overlays"),
		*Quest, *Terrain, Units, Objects, int32(Stats.FindRef(TEXT("side_quest_moved_ids"))), int32(WaitingQuestUnits.size()), RetiredOverlays);
	Stats.Add(TEXT("side_quest_merged"), 1.0);
	Stats.Add(TEXT("side_quest_lmp_objects"), double(LmpObjects));
	Stats.Add(TEXT("side_quest_units"), double(Units));
	Stats.Add(TEXT("side_quest_objects"), double(Objects));
}

int32 AEIMapActor::WaterCellAt(const FVector& Location, float ClassHeight) const
{
	if (!Data || !Data->Terrain)
	{
		return ei::play::Dry;
	}
	const ei::Terrain& T = *Data->Terrain;
	const FVector2D Local = TerrainLocalEI(Location.X / 100.0f, -Location.Y / 100.0f);
	const float X = float(Local.X), Y = float(Local.Y);
	const float Level = T.waterAt(X, Y);
	const float Alt = T.maxAltitude > 0.0f ? 511.0f / T.maxAltitude : 1.0f;
	return std::isfinite(Level) ? ei::play::waterCell(Level - T.heightAt(X, Y), ClassHeight, Alt) : ei::play::Dry;
}

int32 AEIMapActor::FeetWaterCellAt(const FVector& Feet, float ClassHeight) const
{
	constexpr float ContactTolerance = 0.2f;  // as the grid motor's standing floor, in metres
	if (AuthoredFloorNearEI(float(Feet.X / 100.0), float(-Feet.Y / 100.0), float(Feet.Z / 100.0), ContactTolerance))
	{
		return ei::play::Dry;
	}
	return WaterCellAt(Feet, ClassHeight);
}

int32 AEIMapActor::WaterBandAt(const FVector& Location) const
{
	if (!Data || !Data->Terrain)
	{
		return 0;
	}
	const ei::Terrain& T = *Data->Terrain;
	const FVector2D Local = TerrainLocalEI(Location.X / 100.0f, -Location.Y / 100.0f);
	const float X = float(Local.X), Y = float(Local.Y);
	const float Level = T.waterAt(X, Y);
	const float Alt = T.maxAltitude > 0.0f ? 511.0f / T.maxAltitude : 1.0f;
	return std::isfinite(Level) ? ei::play::waterBand(Level - T.heightAt(X, Y), Alt) : 0;
}

void AEIMapActor::BuildWaterNavigation()
{
	if (!bBuildNavigation) return;
	// The remake's movement grid closes water from each class's height and
	// makes deep wading costly (nav_grid.gd). Here all water becomes
	// UEINavArea_Deep<band> boxes (band 1 at a standing human's wading depth
	// UEINavArea_Wade) from the surface down below the bed; each class's
	// query filter excludes the bands that close it.
	const ei::Terrain& T = *Data->Terrain;
	if (T.water.empty())
	{
		return;
	}
	const int32 W = T.sectorsX * ei::Terrain::SECTOR, H = T.sectorsY * ei::Terrain::SECTOR;
	TArray<int32> Cells;
	Cells.SetNumZeroed(W * H);
	for (int32 Y = 0; Y < H; ++Y)
	{
		for (int32 X = 0; X < W; ++X)
		{
			// 1..7: the band; 8: band 1 at wading depth for a standing human; 0: dry.
			const FVector At = FVector((X + 0.5f) * 100.0f, -(Y + 0.5f) * 100.0f, 0.0f) + (bArenaCoordinates ? GetActorLocation() : FVector::ZeroVector);
			const int32 Band = WaterBandAt(At);
			Cells[Y * W + X] = Band == 1 && WaterCellAt(At) == ei::play::Wading ? 8 : Band;
		}
	}
	int32 Boxes = 0, DeepBoxes = 0;
	for (const int32 Kind : {1, 2, 3, 4, 5, 6, 7, 8})
	{
		for (const ei::play::CellRect& R : ei::play::mergeCells(W, H, [&](int X, int Y) { return Cells[Y * W + X] == Kind; }))
		{
			float Top = -1e9f, Bottom = 1e9f;
			for (int32 Y = R.y0; Y < R.y1; ++Y)
			{
				for (int32 X = R.x0; X < R.x1; ++X)
				{
					Top = FMath::Max(Top, T.water[size_t(Y) * W + X]);
					Bottom = FMath::Min(Bottom, T.heightAt(X + 0.5f, Y + 0.5f));
				}
			}
			UBoxComponent* Box = NewObject<UBoxComponent>(this);
			Box->SetMobility(EComponentMobility::Static);
			Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Box->SetCanEverAffectNavigation(true);
			Box->bDynamicObstacle = true;
			Box->SetAreaClassOverride(EINav::WaterArea(Kind == 8 ? 1 : Kind, Kind == 8));
			DeepBoxes += Kind >= 3 && Kind <= 7;  // closed to standing humans
			const FVector Min((R.x0) * 100.0f, -(R.y1) * 100.0f, (Bottom - 1.0f) * 100.0f);
			const FVector Max((R.x1) * 100.0f, -(R.y0) * 100.0f, (Top + 0.5f) * 100.0f);
			Box->SetBoxExtent((Max - Min) * 0.5f, false);
			Box->SetWorldLocation((Max + Min) * 0.5f);
			Box->SetupAttachment(RootComponent);
			Box->RegisterComponent();
			AddInstanceComponent(Box);
			NavBoxes.Add(Box);
			++Boxes;
		}
	}
	Stats.Add(TEXT("water_nav_boxes"), double(Boxes));
	Stats.Add(TEXT("water_nav_deep_boxes"), double(DeepBoxes));
}

void AEIMapActor::BuildGroundNavigation()
{
	if (!bBuildNavigation) return;
	// nav_grid.gd prices each dry cell by its ground's tiledesc.reg CostMul
	// through the step cost table (ei::play::stepWeight). Here dry 1 m cells
	// of the same weight merge into UEINavArea_Ground<weight> boxes over the
	// ground (none for a road cell's weight 1); water keeps its bands.
	const ei::Terrain& T = *Data->Terrain;
	if (T.ground.empty())
	{
		return;
	}
	const int32 W = T.sectorsX * ei::Terrain::SECTOR, H = T.sectorsY * ei::Terrain::SECTOR;
	float WeightOf[256];
	for (int32 G = 0; G < 256; ++G)
	{
		WeightOf[G] = ei::play::stepWeight(ei::play::groundCostMul(Data->Game.tiledesc, G), 1024);
	}
	// 0: water or weight 1; else the area's index + 1 (UNavArea_Null, 2, 5, 16, 35).
	TArray<TSubclassOf<UNavArea>> Areas;
	TArray<uint8> Cells;
	Cells.SetNumZeroed(W * H);
	TMap<int32, int32> UnderWater;  // ground type -> water cells (smoke)
	for (int32 Y = 0; Y < H; ++Y)
	{
		for (int32 X = 0; X < W; ++X)
		{
			const uint8 G = T.ground[size_t(Y) * W + X];
			if (WaterBandAt(FVector((X + 0.5f) * 100.0f, -(Y + 0.5f) * 100.0f, 0.0f)) != 0)
			{
				++UnderWater.FindOrAdd(G);
				continue;
			}
			const TSubclassOf<UNavArea> Area = EINav::GroundArea(WeightOf[G]);
			if (Area)
			{
				Cells[Y * W + X] = uint8(Areas.AddUnique(Area) + 1);
			}
		}
	}
	int32 Boxes = 0, Closed = 0;
	TArray<FString> PerArea;
	for (int32 K = 0; K < Areas.Num(); ++K)
	{
		int32 AreaBoxes = 0, AreaCells = 0;
		for (const ei::play::CellRect& R : ei::play::mergeCells(W, H, [&](int X, int Y) { return Cells[Y * W + X] == K + 1; }))
		{
			float Top = -1e9f, Bottom = 1e9f;
			for (int32 Y = R.y0; Y <= R.y1; ++Y)
			{
				for (int32 X = R.x0; X <= R.x1; ++X)
				{
					const float Z = T.heightAt(float(X), float(Y));
					Top = FMath::Max(Top, Z);
					Bottom = FMath::Min(Bottom, Z);
				}
			}
			AreaCells += (R.x1 - R.x0) * (R.y1 - R.y0);
			UBoxComponent* Box = NewObject<UBoxComponent>(this);
			Box->SetMobility(EComponentMobility::Static);
			Box->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Box->SetCanEverAffectNavigation(true);
			Box->bDynamicObstacle = true;
			Box->SetAreaClassOverride(Areas[K]);
			const FVector Min(R.x0 * 100.0f, -R.y1 * 100.0f, (Bottom - 1.0f) * 100.0f);
			const FVector Max(R.x1 * 100.0f, -R.y0 * 100.0f, (Top + 1.0f) * 100.0f);
			Box->SetBoxExtent((Max - Min) * 0.5f, false);
			Box->SetWorldLocation((Max + Min) * 0.5f);
			Box->SetupAttachment(RootComponent);
			Box->RegisterComponent();
			AddInstanceComponent(Box);
			NavBoxes.Add(Box);
			++AreaBoxes;
		}
		Boxes += AreaBoxes;
		Closed += Areas[K] == UNavArea_Null::StaticClass() ? AreaCells : 0;
		PerArea.Add(FString::Printf(TEXT("%s:%d/%d"), *Areas[K]->GetName(), AreaCells, AreaBoxes));
	}
	FString Water;
	for (const TPair<int32, int32>& G : UnderWater)
	{
		Water += FString::Printf(TEXT("%d:%d "), G.Key, G.Value);
	}
	Stats.Add(TEXT("ground_nav_boxes"), double(Boxes));
	Stats.Add(TEXT("ground_nav_closed_cells"), double(Closed));
	GroundNavAreas = FString::Join(PerArea, TEXT(" "));
	GroundUnderWater = Water.TrimEnd();
}

const AEIMapActor* AEIMapActor::Find(const UObject* Context)
{
	const AEIUnit* Unit = Cast<AEIUnit>(Context);
	if (!Unit) if (auto C = Cast<AController>(Context)) Unit = Cast<AEIUnit>(C->GetPawn());
	if (!Unit) if (auto C = Cast<UActorComponent>(Context)) Unit = Cast<AEIUnit>(C->GetOwner());
	if (auto ArenaMap = EIArenaHooks::MapFor(Unit)) return ArenaMap;
	UWorld* World = Context ? Context->GetWorld() : nullptr;
	if (!World) return nullptr;  // The iterator constructor requires a world.
	// Arena units above always resolve their own board. Never hold a world or
	// its map alive, and never reuse a retired/destroying map across travel.
	const bool bCache = CVarEIMapLookupCache.GetValueOnGameThread() != 0;
	if (bCache && EIMapLookupWorld.Get() == World)
	{
		if (const AEIMapActor* Cached = EIMapLookupActor.Get(); Cached && Cached->GetWorld() == World && !Cached->IsActorBeingDestroyed()) return Cached;
	}
#if WITH_DEV_AUTOMATION_TESTS
	++EIMapLookupTraversals;
#endif
	for (TActorIterator<AEIMapActor> It(World); It; ++It)
	{
		if (bCache) { EIMapLookupWorld = World; EIMapLookupActor = *It; }
		return *It;
	}
	// A negative result is not cached: a map may be spawned later this frame.
	if (bCache) { EIMapLookupWorld.Reset(); EIMapLookupActor.Reset(); }
	return nullptr;
}

#if WITH_DEV_AUTOMATION_TESTS
uint64 AEIMapActor::LookupTraversalCount() { return EIMapLookupTraversals; }
bool AEIMapActor::SceneryPositionForTest(int64 Nid, ei::Vec3& Out) const
{
	const auto Found = Data ? Data->Scenery.Objects.find(Nid) : decltype(Data->Scenery.Objects)::const_iterator();
	if (!Data || Found == Data->Scenery.Objects.end()) return false;
	Out = Found->second.Current;
	return true;
}
#endif

float AEIMapActor::SightRay(const FVector& A, const FVector& B) const
{
	if (bArenaCoordinates)
	{
		const FVector Origin = GetActorLocation();
		return CrownSpans.ray({float((A.X-Origin.X)/100),float(-(A.Y-Origin.Y)/100),float((A.Z-Origin.Z)/100)},
			{float((B.X-Origin.X)/100),float(-(B.Y-Origin.Y)/100),float((B.Z-Origin.Z)/100)});
	}
	return CrownSpans.ray({float(A.X / 100.0), float(-A.Y / 100.0), float(A.Z / 100.0)}, {float(B.X / 100.0), float(-B.Y / 100.0), float(B.Z / 100.0)});
}

void AEIMapActor::IgnoreSightPass(FCollisionQueryParams& Params) const
{
	for (const TWeakObjectPtr<UPrimitiveComponent>& C : SightPass)
	{
		if (C.IsValid())
		{
			Params.AddIgnoredComponent(C.Get());
		}
	}
}

float AEIMapActor::HeightAtEI(float X, float Y) const
{
	const FVector2D Local = TerrainLocalEI(X,Y);
	return Data && Data->Terrain ? Data->Terrain->heightAt(float(Local.X), float(Local.Y)) + (bArenaCoordinates ? float(GetActorLocation().Z/100) : 0.0f) : 0.0f;
}

float AEIMapActor::DrawnGroundAtEI(float X, float Y, float Z) const
{
	// The build's lift of the authored land vertices (soft_surface thickness), on the land only.
	if (!bSoftDrawn || !SoftLayerData || FMath::Abs(Z - HeightAtEI(X, Y)) > 0.05f) return Z;
	const FVector2D Local = TerrainLocalEI(X, Y);
	const float Base = bArenaCoordinates ? float(GetActorLocation().Z / 100) : 0.0f;
	return Z + SoftLayerData->surface({float(Local.X), float(Local.Y)}, Z - Base).thickness;
}

void AEIMapActor::FlattenLavaLight(UPointLightComponent* L)
{
	// GitHub #237: local_lighting.gd _new_lava omni_attenuation 0, flat over LAVA_RADIUS
	// (ei::lights::lavaIlluminance): unitless, the illuminance at the centre is full light x energy.
	if (!L)
	{
		return;
	}
	L->bUseInverseSquaredFalloff = false;
	L->SetLightFalloffExponent(ei::lights::LavaFalloffExponent);
	L->SetIntensityUnits(ELightUnits::Unitless);
	// GitHub #267: the light stands 0.5 m over the glossy lava, and at full specular its highlight showed as a small
	// glowing point in the lava (LiA's Wormface cave, zone4), which the original does not show (GitHub #237 reads its
	// lava as opaque and unlit by such points). local_lighting.gd _new_lava gives them light_specular LOCAL_SPECULAR.
	L->SetSpecularScale(0.0f);  // LOCAL_SPECULAR (0.012) still left a faint point
	++LavaFlatLights;
}

bool AEIMapActor::UnderLavaEI(float X, float Y, float Z) const
{
	if (!Data || !Data->Terrain)
	{
		return false;
	}
	const FVector2D Local = TerrainLocalEI(X, Y);
	const float Lift = bArenaCoordinates ? float(GetActorLocation().Z / 100) : 0.0f;
	return ei::water::underLava(*Data->Terrain, LavaFlags, {float(Local.X), float(Local.Y), Z - Lift});
}

std::optional<double> AEIMapActor::AuthoredFloorRayFraction(const FVector& Start, const FVector& End) const
{
	if (!Data) return std::nullopt;
	const FVector Origin = bArenaCoordinates ? GetActorLocation() : FVector::ZeroVector;
	const auto ToLocalEI = [&Origin](const FVector& Point)
	{
		const FVector Local = (Point - Origin) / 100.0;
		return ei::Vec3{float(Local.X), float(-Local.Y), float(Local.Z)};
	};
	return Data->QueryHeights.floorRayFraction(ToLocalEI(Start), ToLocalEI(End));
}

float AEIMapActor::StandableHeightAtEI(float X, float Y) const
{
	const float Terrain = HeightAtEI(X, Y);
	if (!Data) return Terrain;
	const FVector2D Local = TerrainLocalEI(X, Y);
	const float OriginZ = bArenaCoordinates ? float(GetActorLocation().Z / 100.0) : 0.0f;
	return Data->QueryHeights.walkableHeight(float(Local.X), float(Local.Y), Terrain - OriginZ) + OriginZ;
}

float AEIMapActor::GridStepGroundZ(const FVector& FromFeet, const FVector& At) const
{
	const float Terrain = HeightAtEI(float(At.X / 100.0), float(-At.Y / 100.0));
	if (!Data) return Terrain * 100.0f;
	const FVector Origin = bArenaCoordinates ? GetActorLocation() : FVector::ZeroVector;
	const ei::Vec3 From = EIUnreal::ToEI(FromFeet - Origin), To = EIUnreal::ToEI(At - Origin);
	const float OriginZ = float(Origin.Z / 100.0);
	return (Data->QueryHeights.walkableHeightForStep(From, To.x, To.y, Terrain - OriginZ) + OriginZ) * 100.0f;
}

uint64 AEIMapActor::AuthoredFloorRevision() const
{
	return Data ? Data->QueryHeights.floorRevision() : 0;
}

std::optional<ei::navheight::FloorContact> AEIMapActor::AuthoredFloorNearEI(float X, float Y, float Z, float Tolerance) const
{
	if (!Data) return std::nullopt;
	const FVector2D Local = TerrainLocalEI(X, Y);
	const float OriginZ = bArenaCoordinates ? float(GetActorLocation().Z / 100.0) : 0.0f;
	auto Floor = Data->QueryHeights.nearestFloor(float(Local.X), float(Local.Y), Z - OriginZ, Tolerance);
	if (!Floor) return std::nullopt;
	Floor->height += OriginZ;
	return Floor->height >= HeightAtEI(X, Y) ? Floor : std::nullopt;
}

std::optional<float> AEIMapActor::AuthoredFloorHeightAtEI(float X, float Y, ei::navheight::FloorSurface Surface) const
{
	if (!Data) return std::nullopt;
	const FVector2D Local = TerrainLocalEI(X, Y);
	auto Height = Data->QueryHeights.floorHeight(float(Local.X), float(Local.Y), Surface);
	if (Height && bArenaCoordinates) *Height += float(GetActorLocation().Z / 100.0);
	return Height;
}

FVector2D AEIMapActor::TerrainLocalEI(float X,float Y) const
{
	return bArenaCoordinates ? FVector2D(X-GetActorLocation().X/100,Y+GetActorLocation().Y/100) : FVector2D(X,Y);
}

FVector2D AEIMapActor::SizeEI() const
{
	if (!Data || !Data->Terrain)
	{
		return FVector2D::ZeroVector;
	}
	return FVector2D(Data->Terrain->sectorsX * ei::Terrain::SECTOR, Data->Terrain->sectorsY * ei::Terrain::SECTOR);
}

bool AEIMapActor::LoadHeights(const FString& GameRoot, const FString& MapName, FString& OutError)
{
	const double Start = FPlatformTime::Seconds();
	Data = MakeShared<FEIMapData>();
	Data->Game.root = TCHAR_TO_UTF8(*GameRoot);
	std::unique_ptr<ei::ResArchive> Mpr = ei::ResArchive::open(Data->Game.findFile("maps/" + std::string(TCHAR_TO_UTF8(*MapName.ToLower())) + ".mpr"));
	Data->Terrain = Mpr ? ei::Terrain::load(*Mpr, TCHAR_TO_UTF8(*MapName.ToLower()), false) : nullptr;
	if (!Data->Terrain)
	{
		OutError = FString::Printf(TEXT("Cannot read maps/%s.mpr under %s"), *MapName, *GameRoot);
		return false;
	}
	Stats.Add(TEXT("heights_ms"), Ms(Start));
	return true;
}

void AEIMapActor::PrefetchStartAtlas(const UObject* Context, const FString& MapName)
{
	if (EIServer::Requested()) return;
	if (FParse::Param(FCommandLine::Get(), TEXT("EINoStartPrefetch")) || MapName.IsEmpty()) return;
	UEIGameDataSubsystem* Shared = UEIGameDataSubsystem::Get(Context);
	if (!Shared || !Shared->IsOpen()) return;
	const FString Key = KeptMapKey(MapName, Shared->Game().root);
	if (!Key.StartsWith(TEXT("zone|")) || KeptMaps().Contains(Key)) return;
	FEIAtlasPrefetch Prefetch;
	Prefetch.Key = Key;
	// Read here: the options and the feature level belong to the game thread.
	Prefetch.bTransitions = EIGraphicsSettings::Value("gfx_terrain") > 0 && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
	Prefetch.StartedAt = FPlatformTime::Seconds();
	// The open archives and database, as LoadMap shares them (CanShareMapData).
	const TSharedRef<ei::GameData> Game = MakeShared<ei::GameData>();
	Game->share(Shared->Game());
	const std::string Map = TCHAR_TO_UTF8(*MapName.ToLower());
	const bool bTransitions = Prefetch.bTransitions;
	Prefetch.Result = Async(EAsyncExecution::ThreadPool, [Game, Map, bTransitions]() -> TSharedPtr<FEIPreparedTerrainAtlas>
	{
		const std::unique_ptr<ei::ResArchive> Mpr = ei::ResArchive::open(Game->findFile("maps/" + Map + ".mpr"));
		const std::unique_ptr<ei::Terrain> Terrain = Mpr ? ei::Terrain::load(*Mpr, Map) : nullptr;
		if (!Terrain) return nullptr;
		const TSharedPtr<FEIPreparedTerrainAtlas> Atlas = MakeShared<FEIPreparedTerrainAtlas>();
		double TransitionMs = 0.0;
		PrepareTerrainAtlas(*Atlas, *Game, *Terrain, FMath::Max(1, Terrain->texturesCount), TransitionMs, bTransitions, false);
		return Atlas;
	});
	AtlasPrefetch() = MoveTemp(Prefetch);
}

void AEIMapActor::AddTerrainHull(UStaticMesh* Hull)
{
	UStaticMeshComponent* H = NewObject<UStaticMeshComponent>(this);
	H->SetMobility(EComponentMobility::Static);
	H->SetStaticMesh(Hull);
	H->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
	H->SetVisibility(false);
	H->SetHiddenInGame(true);
	H->SetCastShadow(false);
	H->SetupAttachment(RootComponent);
	H->RegisterComponent();
	AddInstanceComponent(H);
}

FString AEIMapActor::LoadTerrainMeshes(const FString& MapName, const AEIMapActor* ArenaAtlasSource)
{
	const ei::Terrain& Terrain = *Data->Terrain;
	if (EIServer::Requested())
	{
		// Detailed cliffs and snow use the authored triangles for collisions.
		// Cook those same hulls without an atlas, shader inputs or water meshes.
		if (!bCollision) return {};
		TArray<UStaticMesh*> Hulls;
		int32 Needed = 0;
		EIUnreal::BeginPhysicsCooks();
		for (const ei::TerrainSector& Sector : Terrain.sectors)
		{
			if (Sector.land.empty()) continue;
			++Needed;
			EIUnreal::FMeshInput In;
			In.Positions = &Sector.land.positions;
			In.Normals = &Sector.land.normals;
			In.UV = &Sector.land.uv;
			In.Indices = &Sector.land.indices;
			if (UStaticMesh* Hull = EIUnreal::BuildMesh(this, In, nullptr, true))
			{
				Meshes.Add(Hull);
				Hulls.Add(Hull);
			}
		}
		EIUnreal::FinishPhysicsCooks();
		int32 Cooked = 0;
		for (UStaticMesh* Hull : Hulls)
			if (EIUnreal::HasCookedTriangles(Hull)) {AddTerrainHull(Hull); ++Cooked;}
		Stats.Add(TEXT("terrain_build_cooked_meshes"), Cooked);
		Stats.Add(TEXT("terrain_build_cook_failures"), Needed - Cooked);
		UE_LOG(LogEIMap, Display, TEXT("Server terrain %s: %d/%d collision sectors"), *MapName, Cooked, Needed);
		return {};
	}
	double T = FPlatformTime::Seconds();
	const int32 AtlasCount = FMath::Max(1, Terrain.texturesCount);
	TSharedPtr<FEIPreparedTerrainAtlas> Atlas;
	const bool bSameCourtyard = bArenaCoordinates && ArenaAtlasSource && ArenaAtlasSource->bArenaCoordinates && ArenaAtlasSource->Data
		&& ArenaAtlasSource->Data->Game.root == Data->Game.root && ArenaAtlasSource->Data->Terrain
		&& ArenaAtlasSource->Data->Terrain->prefix == Terrain.prefix;
	// A map built from its own terrain (TerrainFactory) is not the archive's: nothing to share.
	// Courtyards all have the one factory's terrain: the first of a world is kept (CL-574), the others take its atlas.
	const FString KeepKey = bSameCourtyard || bReferenceOnly || (TerrainFactory && !bArenaCoordinates) ? FString()
		: KeptMapKey(bArenaCoordinates ? TEXT("courtyard ") + MapName : MapName, Data->Game.root);
	const FEIKeptMap* Kept = KeepKey.IsEmpty() ? nullptr : KeptMaps().Find(KeepKey);
	if (bSameCourtyard)
		Atlas = ArenaAtlasSource->Data->PreparedAtlas;
	else if (Kept && Kept->Atlas && Kept->Atlas->Texture.IsValid())
		Atlas = Kept->Atlas;
	if (bSameCourtyard && ArenaAtlasSource->Data->SharedFigureTextures)
		Data->SharedFigureTextures = ArenaAtlasSource->Data->SharedFigureTextures;
	else if (bArenaCoordinates || !KeepKey.IsEmpty())
		Data->SharedFigureTextures = Kept && Kept->Figures ? Kept->Figures : MakeShared<TMap<FString, FEISharedFigureTexture>>();
	KeptMapUses += Kept ? 1 : 0;
	// gfx_terrain Original draws the plain tile; the ES3.1 shader returns before the transition paths.
	const bool bTerrainTransitions = EIGraphicsSettings::Value("gfx_terrain") > 0 && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
	// LDP-e42b6a8: the start zone's atlas prepared under the intro film (PrefetchStartAtlas). A zone load ends any other.
	bool bPrefetched = false;
	double PrefetchWaitMs = 0.0;
	if (TOptional<FEIAtlasPrefetch>& Prefetch = AtlasPrefetch(); Prefetch.IsSet() && KeepKey.StartsWith(TEXT("zone|")))
	{
		if (!Atlas && Prefetch->Key == KeepKey && Prefetch->bTransitions == bTerrainTransitions)
		{
			const double Wait = FPlatformTime::Seconds();
			const TSharedPtr<FEIPreparedTerrainAtlas> Ready = Prefetch->Result.Get();
			PrefetchWaitMs = Ms(Wait);
			if (Ready)
			{
				FinishTerrainAtlasTexture(*Ready);
				if (Ready->Texture.IsValid())
				{
					Atlas = Ready;
					bPrefetched = true;
				}
			}
		}
		Prefetch.Reset();
	}
	Stats.Add(TEXT("terrain_atlas_prefetched"), bPrefetched ? 1.0 : 0.0);
	Stats.Add(TEXT("terrain_atlas_prefetch_wait_ms"), PrefetchWaitMs);
	if (bPrefetched) Stats.Add(TEXT("terrain_atlas_texture_ms"), Atlas->TextureMs);
	// A kept or shared atlas prepared without the transitions is built again for a load that wants them.
	const bool bBuildAtlas = !Atlas || !Atlas->Texture.IsValid() || (bTerrainTransitions && !Atlas->bTransitions);
	double TransitionBuildMs = 0.0;
	if (bBuildAtlas)
	{
		Atlas = MakeShared<FEIPreparedTerrainAtlas>();
		PrepareTerrainAtlas(*Atlas, Data->Game, Terrain, AtlasCount, TransitionBuildMs, bTerrainTransitions);
	}
	if (bArenaCoordinates || !KeepKey.IsEmpty()) Data->PreparedAtlas = Atlas;
	const ei::Image& Packed = Atlas->Packed;
	const auto& Field = Atlas->Transitions;
	const int32 AtlasSource = Atlas->SourceSize;
	const bool bMaterialHeights = Atlas->bMaterialHeights;
	Stats.Add(TEXT("terrain_atlas_builds"), bBuildAtlas ? 1.0 : 0.0);
	Stats.Add(TEXT("terrain_atlas_transitions"), Atlas->bTransitions ? 1.0 : 0.0);
	Stats.Add(TEXT("terrain_atlas_prepare_ms"), Ms(T));
	if (bBuildAtlas)
	{
		Stats.Add(TEXT("terrain_atlas_load_ms"), Atlas->LoadMs);
		Stats.Add(TEXT("terrain_atlas_upscale_ms"), Atlas->UpscaleMs);
		Stats.Add(TEXT("terrain_atlas_upscale_layer_max_ms"), Atlas->UpscaleLayerMaxMs);
		Stats.Add(TEXT("terrain_atlas_layers"), double(AtlasCount));
		Stats.Add(TEXT("terrain_atlas_heights_ms"), Atlas->HeightsMs);
		Stats.Add(TEXT("terrain_atlas_mips_ms"), Atlas->MipsMs);
		Stats.Add(TEXT("terrain_atlas_texture_ms"), Atlas->TextureMs);
	}
	Stats.Add(TEXT("terrain_atlas_px"), double(AtlasSource));
	Stats.Add(TEXT("terrain_atlas_drawn_px"), double(Atlas->DrawnSize));
	// terrain.gd atlases: filter_linear_mipmap_anisotropic (q_aniso).
	UTexture2D* AtlasTexture = Atlas->Texture.Get();
	Textures.Add(AtlasTexture);
	UMaterialInstanceDynamic* LandMaterial = UMaterialInstanceDynamic::Create(Base(TerrainPath), this);
	const FVector TerrainOrigin = bArenaCoordinates ? GetActorLocation() : FVector::ZeroVector;
	LandMaterial->SetVectorParameterValue(TEXT("TerrainOrigin"), FLinearColor(TerrainOrigin.X,TerrainOrigin.Y,TerrainOrigin.Z,0));
	LandMaterial->SetScalarParameterValue(TEXT("ArenaWinter"), bArenaCoordinates ? 1.f : 0.f);
	// A board's map actor does not tick (below, Tick has the campaign's): the arena's one sun is set here.
	if (bArenaCoordinates)
	{
		const FEIDaylightScene Scene;
		LandMaterial->SetVectorParameterValue(TEXT("ArenaToSun"), FLinearColor(Scene.ToSun[0], -Scene.ToSun[1], Scene.ToSun[2], Scene.ToSun[2]));
		LandMaterial->SetVectorParameterValue(TEXT("ArenaSunLight"), FLinearColor(Scene.Sun.r, Scene.Sun.g, Scene.Sun.b));
		LandMaterial->SetVectorParameterValue(TEXT("ArenaAmbientLight"), FLinearColor(Scene.Ambient.r, Scene.Ambient.g, Scene.Ambient.b, ei::gfx::ArenaShadow));
		LandMaterial->SetScalarParameterValue(TEXT("ArenaRadiance"), EIFullLight() / UE_PI);
	}
	LandMaterial->SetTextureParameterValue(TexParam, AtlasTexture);
    LandMaterial->SetScalarParameterValue(TEXT("AtlasSize"),float(Terrain.textureSize));
    LandMaterial->SetScalarParameterValue(TEXT("TileSize"),float(Terrain.tileSize));
    LandMaterial->SetScalarParameterValue(TEXT("AtlasCount"),float(AtlasCount));
	// gfx_terrain_surface (TerrainSurfaceMaps): the painted slope without the
	// broad painted shading, roughness and sand weight, derived from the atlas
	// in its own layout at load (ei::surface::relief), rows in parallel.
	if (!FParse::Param(FCommandLine::Get(), TEXT("EINoTerrainSurface")) && EIGraphicsSettings::On("gfx_terrain_surface") && Packed.valid() && Terrain.textureSize > 0)
	{
		const double R = FPlatformTime::Seconds();
		// CL-574: a load sharing this atlas for the same tile types takes the relief already built from it.
		UTexture2D* ReliefTexture = Atlas->ReliefTileTypes == Terrain.tileTypes ? Atlas->Relief.Get() : nullptr;
		Stats.Add(TEXT("terrain_surface_shared"), ReliefTexture ? 1.0 : 0.0);
		if (!ReliefTexture)
		{
			const int32 PerRow = 8;  // the land shader's 8 x 8 slots (EITr::tile)
			ei::Image Relief;
			Relief.width = Packed.width;
			Relief.height = Packed.height;
			Relief.mips.emplace_back(size_t(Packed.width) * Packed.height * 4, uint8_t(0));
			const int32 Chunk = 32, Chunks = (Packed.height + Chunk - 1) / Chunk;
			ParallelFor(Chunks, [&](int32 I)
			{
				ei::surface::relief::buildRows(Packed, PerRow, Terrain.tileTypes, Relief.mips[0], I * Chunk, (I + 1) * Chunk, bMaterialHeights);
			});
			ei::surface::extendTileEdges(Relief);
			ei::mmp::generateMips(Relief);
			ReliefTexture = EIUnreal::MakeTexture(Relief, false, true, true);
			if (ReliefTexture)
			{
				Atlas->Relief = ReliefTexture;
				Atlas->ReliefTileTypes = Terrain.tileTypes;
			}
		}
		if (ReliefTexture)
		{
			Textures.Add(ReliefTexture);
			LandMaterial->SetTextureParameterValue(TEXT("Relief"), ReliefTexture);
			LandMaterial->SetScalarParameterValue(TEXT("ReliefOn"), 1.0f);
		}
		Stats.Add(TEXT("terrain_surface_ms"), Ms(R));
		Stats.Add(TEXT("terrain_surface_sand_slots"), double(std::count(Terrain.tileTypes.begin(), Terrain.tileTypes.end(), ei::surface::ground::Sand)));
	}
	WaterMaterial = UMaterialInstanceDynamic::Create(Base(WaterPath), this);
	WaterMaterial->SetTextureParameterValue(TexParam, AtlasTexture);
	// The baked noise textures (ei::gfx::noiseNormalMap): the terrain's macro
	// field (MacroNoise, the puddle mask) and the water's two ripple layers
	// (WaveANoise / WaveBNoise), linear and repeating.
	int32 ProceduralBuilt = 0, ProceduralAsked = 0;
	double ProceduralMs = 0.0;
	auto Pattern = [this, &ProceduralBuilt, &ProceduralAsked, &ProceduralMs](ETerrainPattern Kind, int32 Size, float Frequency,
		int32 Octaves, float Bump, uint32 Seed)
	{
		++ProceduralAsked;
		UTexture2D* T = TerrainPattern(Kind, Size, ei::gfx::noiseCells(Size, Frequency), Octaves, Bump, Seed,
			ProceduralBuilt, ProceduralMs);
		Textures.Add(T);
		return T;
	};
	LandMaterial->SetTextureParameterValue(TEXT("Macro"), Pattern(ETerrainPattern::Normal, 256, 0.015f, 3, 6.0f, 0x6d616372));
	const int32 TerrainDetail = EIGraphicsSettings::Value("gfx_terrain");
	// terrain_cliff.gd only replaces authored slopes in the enhanced terrain modes.
	const bool bCliffDetail = EIGraphicsSettings::On("gfx_terrain_cliffs")
		&& !FParse::Param(FCommandLine::Get(), TEXT("EINoCliffs"));
	const bool bSteepMeansEnabled = bCliffDetail && !FParse::Param(FCommandLine::Get(), TEXT("EINoSteepMeans"));
	// DetailNormalNoise: 512 px, 0.02, 5 octaves, bump 3 (gfx_terrain Detailed).
	LandMaterial->SetTextureParameterValue(TEXT("Detail"),
		Pattern(ETerrainPattern::Normal, 512, 0.02f, 5, TerrainDetail >= 1 ? 3.0f : 0.0f, 0x67726e64));
	// gfx_caustics: the bed mask (ei::water::causticBed, read exactly) and the
	// cellular pattern (CausticPattern: 256 px, 0.035 -> 9 cells, seed 73621).
	const ei::water::CausticBed Bed = EIGraphicsSettings::On("gfx_water_caustics") ? ei::water::causticBed(Terrain) : ei::water::CausticBed();
	CausticBedBase = CausticBedShown = Bed;
	if (Bed.width > 0 && Bed.height > 0)
	{
		if (UTexture2D* B = UTexture2D::CreateTransient(Bed.width, Bed.height, PF_A32B32G32R32F))
		{
			B->SRGB = false;
			B->Filter = TF_Nearest;
			B->CompressionSettings = TC_HDR;
			FTexture2DMipMap& Mip = B->GetPlatformData()->Mips[0];
			float* Out = static_cast<float*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
			FMemory::Memcpy(Out, Bed.texels.data(), Bed.texels.size() * sizeof(float) * 4);
			Mip.BulkData.Unlock();
			B->UpdateResource();
			Textures.Add(B);
			CausticBedTexture = B;
			LandMaterial->SetTextureParameterValue(TEXT("CausticBed"), B);
			LandMaterial->SetVectorParameterValue(TEXT("CausticBedSize"), FLinearColor(float(Bed.width), float(Bed.height), 0.0f, 0.0f));
		}
		CausticTiles = Bed.admitted;
	}
	LandMaterial->SetTextureParameterValue(TEXT("CausticPattern"), Pattern(ETerrainPattern::Cellular, 256, 0.035f, 0, 0.0f, 73621));
	ei::cliffs::Field CliffField;
	// Steep land outside the wall projection shows its tile's mean colour (the material's SteepMeans, per land
	// tile; ei::surface::tileMeans): its own projection stretches the picture into streaks there, and a side
	// projection of snow or ice repeats its painted shapes as spots (slope-textures-2026-11-12.md).
	// -EINoSteepMeans: the stretched picture, as before.
	bool bSteepMeans = false;
	// gfx_terrain_transitions: the natural pair / junction field
	// (terrain_transitions.gd, ei::transitions::build): TransitionTiles holds the
	// rows then the junction rows, TerrainTiles the land code and ground type per
	// tile; the shader stays inert while TransitionSize.x is 0.
	{
		T = FPlatformTime::Seconds();
		auto FloatTexture = [this](int32 W, int32 H, const float* Texels)
		{
			UTexture2D* X = UTexture2D::CreateTransient(W, H, PF_A32B32G32R32F);
			if (!X)
			{
				return X;
			}
			X->SRGB = false;
			X->Filter = TF_Nearest;
			X->CompressionSettings = TC_HDR;
			FTexture2DMipMap& Mip = X->GetPlatformData()->Mips[0];
			FMemory::Memcpy(Mip.BulkData.Lock(LOCK_READ_WRITE), Texels, size_t(W) * H * sizeof(float) * 4);
			Mip.BulkData.Unlock();
			X->UpdateResource();
			Textures.Add(X);
			return X;
		};
		// TerrainTiles also drives the tile edge blending and the ground traits,
		// so it is uploaded whenever the grid exists; the rows only with
		// admitted transitions (TransitionSize.z bit 2).
		if (Field.width > 0 && Field.landTile.size() == size_t(Field.width) * Field.height)
		{
			const bool bRows = Field.hasTexture() && TerrainDetail >= 2;
			const std::vector<ei::transitions::Float4> Rows = bRows ? Field.texture() : std::vector<ei::transitions::Float4>(1);
			std::vector<float> Info(size_t(Field.width) * Field.height * 4, 0.0f);
			for (size_t I = 0; I < Field.landTile.size(); ++I)
			{
				Info[I * 4] = float(Field.landTile[I]);
				Info[I * 4 + 1] = float(Field.tileGround[I]);
			}
			UTexture2D* TilesTexture = bRows ? FloatTexture(Field.width, Field.textureHeight(), &Rows[0].r) : FloatTexture(1, 1, &Rows[0].r);
			UTexture2D* InfoTexture = FloatTexture(Field.width, Field.height, Info.data());
			const bool bMeansShared = !Atlas->SlotMeans.empty();
			if (bSteepMeansEnabled && !bMeansShared) Atlas->SlotMeans = ei::surface::tileMeans(Packed, 8);
			Stats.Add(TEXT("terrain_means_shared"), bMeansShared ? 1.0 : 0.0);
			const std::vector<float> SlotMeans = bSteepMeansEnabled ? Atlas->SlotMeans : std::vector<float>{};
			if (!SlotMeans.empty())
			{
				std::vector<float> Means(size_t(Field.width) * Field.height * 4, 0.0f);
				for (size_t I = 0; I < Field.landTile.size(); ++I)
				{
					const int32 Code = int32(Field.landTile[I]);
					const size_t Slot = size_t((Code >> 6) & 255) * 64 + size_t(Code & 63);
					if (Code >= 0 && (Slot + 1) * 3 <= SlotMeans.size())
					{
						Means[I * 4] = SlotMeans[Slot * 3];
						Means[I * 4 + 1] = SlotMeans[Slot * 3 + 1];
						Means[I * 4 + 2] = SlotMeans[Slot * 3 + 2];
					}
				}
				if (UTexture2D* MeansTexture = FloatTexture(Field.width, Field.height, Means.data()))
				{
					LandMaterial->SetTextureParameterValue(TEXT("SteepMeans"), MeansTexture);
					bSteepMeans = true;
				}
			}
			if (TilesTexture && InfoTexture)
			{
				LandMaterial->SetTextureParameterValue(TEXT("Atlas"), AtlasTexture);
				LandMaterial->SetScalarParameterValue(TEXT("AtlasCount"), float(AtlasCount));
				LandMaterial->SetTextureParameterValue(TEXT("TransitionTiles"), TilesTexture);
				LandMaterial->SetTextureParameterValue(TEXT("TerrainTiles"), InfoTexture);
				LandMaterial->SetVectorParameterValue(TEXT("TransitionSize"),
					FLinearColor(float(Field.width), float(Field.height), (Field.junctions > 0 ? 1.0f : 0.0f) + (bRows ? 2.0f : 0.0f),
						bMaterialHeights ? 1.0f : 0.0f));
				LandMaterial->SetScalarParameterValue(TEXT("TerrainDetail"), float(TerrainDetail));
				// -EITransitionDebug: the plain tile_sample path, which must reproduce the base terrain. -EISteepDebug: the land
				// in false colour by its steep treatment (red the wall rock's projection, green the steep fill, blue the
				// stretch the plain tile keeps there: 1 / up - 1, full at 60 degrees).
				LandMaterial->SetScalarParameterValue(TEXT("TransitionDebug"), FParse::Param(FCommandLine::Get(), TEXT("EITransitionDebug")) ? 1.0f
					: FParse::Param(FCommandLine::Get(), TEXT("EISteepDebug")) ? 2.0f : 0.0f);
			}
		}
		// terrain.gd _surface_cell_image: per 1 m cell the liquid height (or
		// -10000), ground type, liquid ground type, and the bed absorption of
		// the cell's liquid material (ei::water::bedAbsorption of its alpha;
		// terrain.gd _underwater), 0 without one.
		const int32 CW = Terrain.sectorsX * 32, CH = Terrain.sectorsY * 32;
		if (CW > 0 && CH > 0 && Terrain.ground.size() == size_t(CW) * CH)
		{
			std::vector<float> Cells(size_t(CW) * CH * 4, 0.0f);
			for (size_t I = 0; I < size_t(CW) * CH; ++I)
			{
				const float Level = I < Terrain.water.size() ? Terrain.water[I] : -INFINITY;
				Cells[I * 4] = std::isfinite(Level) ? Level : -10000.0f;
				Cells[I * 4 + 1] = float(Terrain.ground[I]);
				Cells[I * 4 + 2] = I < Terrain.liquidGround.size() ? float(Terrain.liquidGround[I]) : 255.0f;
				const uint8_t Mat = I < Terrain.waterMat.size() ? Terrain.waterMat[I] : uint8_t(255);
				Cells[I * 4 + 3] = Mat < Terrain.materials.size() ? ei::water::bedAbsorption(Terrain.materials[Mat].color.a) : 0.0f;
			}
			if (UTexture2D* CellTexture = FloatTexture(CW, CH, Cells.data()))
			{
				LandMaterial->SetTextureParameterValue(TEXT("TerrainCells"), CellTexture);
				LandMaterial->SetVectorParameterValue(TEXT("TerrainCellSize"), FLinearColor(float(CW), float(CH), 0.0f, 0.0f));
				GroundCells = CellTexture;
			}
			// gfx_ground_contact: the grid heights (EI z) for the figures' rise.
			const int32 HW = CW + 1, HH = CH + 1;
			if (Terrain.heights.size() == size_t(HW) * HH)
			{
				std::vector<float> H(size_t(HW) * HH * 4, 0.0f);
				for (size_t I = 0; I < size_t(HW) * HH; ++I)
				{
					H[I * 4] = Terrain.heights[I];
				}
				GroundHeights = FloatTexture(HW, HH, H.data());
				GroundSize = FLinearColor(float(HW), float(HH), float(CW), float(CH));
			}
		}
		// gfx_terrain_cliffs (terrain_cliff.gd, ei::cliffs::build): steep
		// eligible tiles take projected wall rock; CliffTiles (eligible),
		// CliffFlatness (per grid vertex facet guard) and CliffBlends (four
		// corner donors) are bound only with admitted walls.
		if (bCliffDetail)
		{
			const double CliffStart = FPlatformTime::Seconds();
			Stats.Add(TEXT("cliff_rules_shared"), Atlas->CliffRules.IsSet() ? 1.0 : 0.0);
			if (!Atlas->CliffRules.IsSet()) Atlas->CliffRules = ei::cliffs::atlasRules(Data->Game, Terrain);
			CliffField = ei::cliffs::build(Terrain, Atlas->CliffRules.GetValue());
			const ei::cliffs::Field& Cliffs = CliffField;
			bool bWallField = false;  // CliffFlatness bound: the steep means read its steepest up
			if (Cliffs.hasTextures() && Cliffs.eligible.size() == size_t(Cliffs.tileW) * Cliffs.tileH
				&& Cliffs.guards.size() == size_t(Cliffs.gridW) * Cliffs.gridH && Cliffs.blendRows.size() == Cliffs.eligible.size())
			{
				auto Bytes = [](const std::vector<uint8_t>& In)
				{
					std::vector<float> Out(In.size() * 4, 0.0f);
					for (size_t I = 0; I < In.size(); ++I)
					{
						Out[I * 4] = float(In[I]) / 255.0f;
					}
					return Out;
				};
				std::vector<float> Eligible = Bytes(Cliffs.eligible);
				// G: the steep fill takes the tile's own picture (CL-8, Field::ownFill).
				for (size_t I = 0; I < Cliffs.ownFill.size() && (I + 1) * 4 <= Eligible.size(); ++I)
				{
					Eligible[I * 4 + 1] = float(Cliffs.ownFill[I]) / 255.0f;
				}
				std::vector<float> Guards = Bytes(Cliffs.guards);
				// g, b, a: the wall field for the shading normal, Unreal x, y and the steepest up.
				const std::vector<ei::cliffs::SlopeTexel> Slope = ei::cliffs::slopeField(ei::transitions::landGrid(Terrain));
				for (size_t I = 0; I < Slope.size() && (I + 1) * 4 <= Guards.size(); ++I)
				{
					Guards[I * 4 + 1] = Slope[I].x;
					Guards[I * 4 + 2] = -Slope[I].y;
					Guards[I * 4 + 3] = Slope[I].steepUp;
				}
				UTexture2D* TilesTex = FloatTexture(Cliffs.tileW, Cliffs.tileH, Eligible.data());
				UTexture2D* FlatTex = FloatTexture(Cliffs.gridW, Cliffs.gridH, Guards.data());
				UTexture2D* BlendTex = FloatTexture(Cliffs.tileW, Cliffs.tileH, &Cliffs.blendRows[0].r);
				if (TilesTex && FlatTex && BlendTex)
				{
					LandMaterial->SetTextureParameterValue(TEXT("CliffTiles"), TilesTex);
					LandMaterial->SetTextureParameterValue(TEXT("CliffFlatness"), FlatTex);
					bWallField = true;
					LandMaterial->SetTextureParameterValue(TEXT("CliffBlends"), BlendTex);
					LandMaterial->SetScalarParameterValue(TEXT("CliffOn"), 1.0f);
				}
			}
			else if (bSteepMeans && Cliffs.gridW > 0 && Cliffs.gridH > 0)
			{
				// No projected wall on this map: the wall field alone, for the steep means. No crest guard (1).
				std::vector<float> Guards(size_t(Cliffs.gridW) * Cliffs.gridH * 4, 0.0f);
				const std::vector<ei::cliffs::SlopeTexel> Slope = ei::cliffs::slopeField(ei::transitions::landGrid(Terrain));
				for (size_t I = 0; (I + 1) * 4 <= Guards.size(); ++I)
				{
					Guards[I * 4] = 1.0f;
					Guards[I * 4 + 1] = I < Slope.size() ? Slope[I].x : 0.0f;
					Guards[I * 4 + 2] = I < Slope.size() ? -Slope[I].y : 0.0f;
					Guards[I * 4 + 3] = I < Slope.size() ? Slope[I].steepUp : 1.0f;
				}
				UTexture2D* FlatTex = Slope.size() * 4 == Guards.size() ? FloatTexture(Cliffs.gridW, Cliffs.gridH, Guards.data()) : nullptr;
				if (FlatTex)
				{
					LandMaterial->SetTextureParameterValue(TEXT("CliffFlatness"), FlatTex);
					bWallField = true;
				}
				// No wall rock (R 0), but the steep fill's own-picture tiles in G (CL-8).
				if (Cliffs.ownFill.size() == size_t(Cliffs.tileW) * Cliffs.tileH && !Cliffs.ownFill.empty())
				{
					std::vector<float> Own(Cliffs.ownFill.size() * 4, 0.0f);
					for (size_t I = 0; I < Cliffs.ownFill.size(); ++I)
					{
						Own[I * 4 + 1] = float(Cliffs.ownFill[I]) / 255.0f;
					}
					UTexture2D* OwnTex = FloatTexture(Cliffs.tileW, Cliffs.tileH, Own.data());
					// The fill's projection reads each tile's corner donors (cliffSurface), as on the rock.
					UTexture2D* BlendTex = Cliffs.blendRows.size() == Cliffs.ownFill.size()
						? FloatTexture(Cliffs.tileW, Cliffs.tileH, &Cliffs.blendRows[0].r) : nullptr;
					if (OwnTex && BlendTex)
					{
						LandMaterial->SetTextureParameterValue(TEXT("CliffTiles"), OwnTex);
						LandMaterial->SetTextureParameterValue(TEXT("CliffBlends"), BlendTex);
					}
				}
			}
			// SteepFill 2 (CL-8, the owner's pick of four, 2026-11-24): the tile's own picture through the wall rock's
			// side projection, and the steep treatment from 30 degrees. 1 (-EISteepMeanLook): the 2026-11-12 tile mean
			// from 40 degrees, which read as a soft low-resolution patch on the gz1g mounds.
			const float SteepFill = !(bSteepMeans && bWallField) ? 0.0f
				: FParse::Param(FCommandLine::Get(), TEXT("EISteepMeanLook")) ? 1.0f : 2.0f;
			LandMaterial->SetScalarParameterValue(TEXT("SteepFill"), SteepFill);
			Stats.Add(TEXT("cliffs_ms"), Ms(CliffStart));
		}
		Stats.Add(TEXT("cliffs_classified"), CliffField.classified);
		Stats.Add(TEXT("cliffs_admitted"), CliffField.admitted);
		Stats.Add(TEXT("cliffs_mixed"), CliffField.mixed);
		Stats.Add(TEXT("transitions_admitted"), Field.admitted);
		Stats.Add(TEXT("transitions_junctions"), Field.junctions);
		Stats.Add(TEXT("transitions_ms"), TransitionBuildMs + Ms(T));
		Stats.Add(TEXT("terrain_material_heights"), bMaterialHeights ? 1.0 : 0.0);
	}
	TerrainMaterial = LandMaterial;
	float InitialVillageLightCount = 0.0f;
	bVillageLightMaterial = LandMaterial->GetScalarParameterValue(VillageLightCount, InitialVillageLightCount);
	bLandLightTableActive = false;
	VillageLightTexture = nullptr;
	VillageLightTexels.Reset();
	LandMaterial->SetScalarParameterValue(TEXT("PuddleOn"), EIGraphicsSettings::On("gfx_rain_puddles") ? 1.0f : 0.0f);
	// gfx_water_current: the river current per grid vertex (water_current.gd,
	// ei::water::buildCurrent: downhill EI x, y, bend, valid), bilinear.
	// Only with the row in effect (Water and lava effects on too): terrain.gd keeps no _current otherwise, so nothing
	// refreshes it at a level change and the wave field's domain reads no current (AUD-b851fef: it was always built).
	FlowGrid = ei::water::CurrentGrid();
	FlowValues.clear();
	FlowTexture = nullptr;
	RunningVertices = 0;
	if (EIGraphicsSettings::On("gfx_water_current"))
	{
		FlowGrid = ei::water::currentGrid(Terrain, ei::water::lavaMaterials(Terrain));
		const ei::water::CurrentGrid& Grid = FlowGrid;
		FlowValues = ei::water::buildCurrent(Grid, std::vector<float>(ei::water::Materials, 0.0f));
		if (Grid.width > 1 && FlowValues.size() == size_t(Grid.width) * Grid.height * 4)
		{
			if (UTexture2D* F = UTexture2D::CreateTransient(Grid.width, Grid.height, PF_FloatRGBA))
			{
				F->SRGB = false;
				F->Filter = TF_Bilinear;
				F->AddressX = F->AddressY = TA_Clamp;
				F->CompressionSettings = TC_HDR;
				FlowTexture = F;
				UploadFlow();
				Textures.Add(F);
				WaterMaterial->SetTextureParameterValue(TEXT("Flow"), F);
				WaterMaterial->SetVectorParameterValue(TEXT("FlowSize"), FLinearColor(float(Grid.width), float(Grid.height), 0.0f, 0.0f));
			}
		}
	}
	const bool bWaterFx = EIGraphicsSettings::On("gfx_water");
	// gfx_water keeps each liquid tile's average colour without the painted line pattern
	// (terrain.gd _build_surface_data, WATER_TILE_COLOUR). The original look keeps the atlas.
	if (bWaterFx)
	{
		const ei::water::TileColours TileColours = ei::water::tileColours(Terrain, Packed);
		ei::Image TileImage;
		TileImage.width = TileColours.width;
		TileImage.height = TileColours.height;
		if (TileColours.width > 0)
		{
			TileImage.mips.push_back(TileColours.rgba);
		}
		if (UTexture2D* TileTexture = EIUnreal::MakeTexture(TileImage, true, true))
		{
			TileTexture->Filter = TF_Bilinear;
			TileTexture->UpdateResource();
			Textures.Add(TileTexture);
			WaterMaterial->SetTextureParameterValue(TEXT("WaterTiles"), TileTexture);
			WaterMaterial->SetVectorParameterValue(TEXT("WaterTileSize"), FLinearColor(float(TileColours.width), float(TileColours.height), TerrainOrigin.X, TerrainOrigin.Y));
		}
	}
	// GitHub #236: the original's animated liquid tiles, in the atlas look (gfx_water shows each tile's average).
	TileAnim = bWaterFx ? ei::water::TileAnim() : ei::water::tileAnim(Terrain, 0x7a9d38u);
	TileAnimTick = 0;
	TileFrameTexture = nullptr;
	if (!TileAnim.empty() && Terrain.tileSize > 0)
	{
		TileFrameTexture = UTexture2D::CreateTransient(TileAnim.width, TileAnim.height, PF_R8G8);
	}
	if (TileFrameTexture)
	{
		TileFrameTexture->SRGB = false;
		TileFrameTexture->Filter = TF_Nearest;
		TileFrameTexture->AddressX = TA_Clamp;
		TileFrameTexture->AddressY = TA_Clamp;
		TileFrameTexture->UpdateResource();
		Textures.Add(TileFrameTexture);
		UploadTileFrames();
		WaterMaterial->SetTextureParameterValue(TEXT("TileFrames"), TileFrameTexture);
		WaterMaterial->SetVectorParameterValue(TEXT("TileFrameSize"), FLinearColor(float(TileAnim.width), float(TileAnim.height), TerrainOrigin.X, TerrainOrigin.Y));
		WaterMaterial->SetVectorParameterValue(TEXT("TileFrameAtlas"), FLinearColor(float(Terrain.textureSize / Terrain.tileSize), float(AtlasCount), 0.0f, 0.0f));
	}
	// The original water (gfx_water off) has no rain rings, glint or soft shore (M_EIWater WaterFx, GitHub #184).
	WaterMaterial->SetScalarParameterValue(TEXT("WaterFx"), bWaterFx ? 1.0f : 0.0f);
	WaterMaterial->SetTextureParameterValue(TEXT("RippleA"), Pattern(ETerrainPattern::Normal, 256, 0.018f, 4, bWaterFx ? 5.0f : 0.0f, 0x77617661));
	WaterMaterial->SetTextureParameterValue(TEXT("RippleB"), Pattern(ETerrainPattern::Normal, 256, 0.03f, 3, bWaterFx ? 4.0f : 0.0f, 0x77617662));
	// Gfx.noise("foam", 256, 0.03, 4): normalized (ei::water::FoamNoise).
	WaterMaterial->SetTextureParameterValue(TEXT("Foam"), Pattern(ETerrainPattern::Foam, ei::water::FoamNoise.size,
		ei::water::FoamNoise.frequency, ei::water::FoamNoise.octaves, 0.0f, 0x77617663));
	Stats.Add(TEXT("procedural_builds"), ProceduralBuilt);
	Stats.Add(TEXT("procedural_requests"), ProceduralAsked);
	Stats.Add(TEXT("procedural_ms"), ProceduralMs);
	UE_LOG(LogEIMap, Log, TEXT("EI map %s procedural patterns built %d (%.1f ms)"), *MapName, ProceduralBuilt, ProceduralMs);
	if (bVertexWaves)
	{
		// EnableWaterWaves with the default wind (no gradient), with or without gfx_water (GitHub #236).
		float Force = ei::waves::State().force;
		FParse::Value(FCommandLine::Get(), TEXT("EIWindForce="), Force);
		Waves = ei::waves::State(Force);
		DefaultWaveForce = Waves.force;
		WaterMaterial->SetScalarParameterValue(TEXT("Waves"), 1.0f);
		SetWaveWind({0, 0, 1}, DefaultWaveForce);
		WaterMaterial->SetScalarParameterValue(TEXT("WavePhase"), Waves.phase);
	}
	// Per water vertex (UV1): its material's wave (type 4 records are fresh,
	// so they stay still) and the phase grid at its 1 m cell.
	const std::vector<float> PhaseGrid = ei::waves::phaseGrid();
	const std::array<bool, ei::water::Materials> LavaMats = ei::water::lavaMaterials(Terrain);
	LavaFlags = LavaMats;
	ContactTexture = EIGraphicsSettings::On("gfx_water_interaction") ? UTexture2D::CreateTransient(ei::water::MaxUnits, 3, PF_A32B32G32R32F) : nullptr;
	if (ContactTexture)
	{
		ContactTexture->SRGB = false;
		ContactTexture->Filter = TF_Nearest;
		ContactTexture->CompressionSettings = TC_HDR;
		ContactTexture->UpdateResource();
		WaterMaterial->SetTextureParameterValue(TEXT("Contacts"), ContactTexture);
		ContactTexels.Init(FLinearColor::Transparent, ei::water::MaxUnits * 3);
	}
	bWaterWaves = ContactTexture && !FParse::Param(FCommandLine::Get(), TEXT("EINoWaterWaves")) && EIGraphicsSettings::On("gfx_water_waves");
	OtherMaterials.Add(LandMaterial);
	OtherMaterials.Add(WaterMaterial);
	// water_reflection.gd: Natural / Mirror follow the option from the first frame.
	if (UWorld* W = GetWorld(); W && W->IsGameWorld() && !bArenaCoordinates && !bReferenceOnly && !Terrain.water.empty())
	{
		FActorSpawnParameters Spawn;
		Spawn.Owner = this;
		if (AEIWaterMirror* Mirror = W->SpawnActor<AEIWaterMirror>(AEIWaterMirror::StaticClass(), FTransform::Identity, Spawn))
		{
			Mirror->Map = this;
			WaterMirror = Mirror;
		}
	}
	Stats.Add(TEXT("atlas_ms"), Ms(T));

	T = FPlatformTime::Seconds();
	int32 WaterSectors = 0;
	// terrain_cliff_mesh.gd WallMesh: tall walls of eligible tiles refined
	// along a smoothed height contour, snowy ridges bevelled. Land vertices
	// carry their tile in UV1 (terrain.gd UV2.y): refined vertices may move
	// off their tile, so the material does not take it from the position.
	// gfx_ground_contact (ground_contact.gd): the land also draws into the
	// ground runtime virtual texture, whose unit box spans the map; the placed
	// scenery's figure materials blend into it at their foot.
	bGroundContact = GroundHeights && GroundCells && !bReferenceOnly && !FParse::Param(FCommandLine::Get(), TEXT("EINoGroundContact")) && EIGraphicsSettings::On("gfx_ground_contact");
	if (bGroundContact)
	{
		GroundRVT = LoadObject<URuntimeVirtualTexture>(nullptr, TEXT("/Game/EI/RVT_EIGround.RVT_EIGround"));
		bGroundContact = GroundRVT != nullptr;
	}
	if (bGroundContact)
	{
		float Low = INFINITY, High = -INFINITY;
		for (float H : Terrain.heights)
		{
			Low = FMath::Min(Low, H);
			High = FMath::Max(High, H);
		}
		// One RVT has one projection transform. All nine arena receivers share
		// a single 192m domain instead of racing nine incompatible transforms.
		if (bArenaCoordinates) for (TActorIterator<AEIMapActor> It(GetWorld()); It; ++It)
		{
			if (*It != this && !It->IsActorBeingDestroyed() && It->bArenaCoordinates && IsValid(It->GroundVolume) && !It->GroundVolume->IsActorBeingDestroyed()) { GroundVolume = It->GroundVolume; break; }
		}
		if (!GroundVolume)
		{

			const FVector2D Size = bArenaCoordinates ? FVector2D(192,192) : SizeEI();
			const FTransform Box(FQuat::Identity, FVector(0.0, -Size.Y * 100.0, (Low - 50.0) * 100.0), FVector(Size.X * 100.0, Size.Y * 100.0, (High - Low + 100.0) * 100.0));
			GroundVolume = EIGroundVolumeSpawn::Spawn(GetWorld(), this, Box, GroundRVT);
		}
		if (!GroundVolume) bGroundContact = false;
	}
	ei::cliffs::WallMesh Walls;
	if (CliffField.needsGeometry())
	{
		Walls = ei::cliffs::WallMesh(ei::transitions::landGrid(Terrain), CliffField);
	}
	int32 RefinedSectors = 0;
	// gfx_soft_ground: the soft layer's lift and the subdivided snow tiles
	// (-EINoSoftGround keeps the authored land). Collision keeps the authored
	// triangles, so units stand in the layer as in the remake.
	const bool bSoft = !FParse::Param(FCommandLine::Get(), TEXT("EINoSoftGround")) && EIGraphicsSettings::On("gfx_soft_ground");
	const ei::surface::SoftLayer Soft = ei::surface::SoftLayer::of(Terrain);
	int32 SoftSectors = 0, SoftLifted = 0;
	SoftSectorList.clear();
	SoftSectorAt.Reset();
	SoftInstalled.Reset();
	SoftNextRetire = 0.0;
	SoftLayerData = std::make_unique<ei::surface::SoftLayer>(Soft);
	bSoftDrawn = bSoft;
	SoftAtlasCount = AtlasCount;
	SoftTileW = Terrain.sectorsX * 16;
	SoftTileH = Terrain.sectorsY * 16;
	// Load profile (terrain_build_*_ms): cliff refinement, soft lift, mesh builds, components.
	double LandRefineMs = 0.0, LandSoftMs = 0.0, LandMeshMs = 0.0, LandComponentMs = 0.0;
	EIUnreal::MeshBuildTimes() = {};
	EIUnreal::FillChecks() = {};
	// The sectors' land and water meshes in three passes: their inputs in order, their mesh descriptions on the
	// task workers (FillDescription makes no engine objects), then the meshes and components in the same order.
	struct FLandJob
	{
		const ei::TerrainSector* Sector = nullptr;
		int32 Layer = 0, WaterMat = 0;
		ei::cliffs::WallMesh::Result Refined;
		std::vector<int32_t> Tiles;
		ei::MeshArrays Lifted;
		const ei::MeshArrays* Authored = nullptr;
		bool bSoftened = false, bDenseTiles = false, bRiver = false;
		// AUD-6d856c3: the cliff refinement is drawn only; the sector's authored triangles stay its collision (the
		// hidden hull, as for soft ground), as Godot keeps the cliff mesh to the presentation.
		bool bRefined = false;
		std::vector<ei::Vec2> SoftUV, WaveUV, TileUV, CoastUV;
		EIUnreal::FMeshInput In;
		FMeshDescription Desc;  // -EIDescriptionMeshes
		EIUnreal::FRenderFill Fill;
		bool bFilled = false, bSolidMesh = false;
		// Soft land: the authored triangles as hidden collision (traces and the navmesh).
		EIUnreal::FMeshInput HullIn;
		FMeshDescription HullDesc;
		EIUnreal::FRenderFill HullFill;
		bool bHull = false, bHullFilled = false;
		UStaticMesh* Mesh = nullptr;
		UStaticMesh* HullMesh = nullptr;
	};
	std::vector<std::vector<std::pair<int, ei::MeshArrays>>> SectorWater(Terrain.sectors.size());
	// Each coastal map has one sea material. Share its shoreline across all
	// sector boundaries and leave every other mesh on its original UV layout.
	ei::water::Coast Coast;
	std::vector<std::unique_ptr<FLandJob>> LandJobs;
	for (size_t SectorIndex = 0; SectorIndex < Terrain.sectors.size(); ++SectorIndex)
	{
		const ei::TerrainSector& Sector = Terrain.sectors[SectorIndex];
		// The land, then the water in parts by liquid material (SetWaterLevel moves one).
		SectorWater[SectorIndex] = ei::water::byMaterial(Sector.water);
		const std::vector<std::pair<int, ei::MeshArrays>>& WaterByMat = SectorWater[SectorIndex];
		for (int32 Job = 0; Job < 1 + int32(WaterByMat.size()); ++Job)
		{
			auto Land = std::make_unique<FLandJob>();
			FLandJob& L = *Land;
			L.Sector = &Sector;
			const int32 Layer = L.Layer = Job == 0 ? 0 : 1;
			L.WaterMat = Job == 0 ? 0 : WaterByMat[size_t(Job - 1)].first;
			ei::cliffs::WallMesh::Result& Refined = L.Refined;
			std::vector<int32_t>& Tiles = L.Tiles;
			if (Layer == 0 && !Sector.land.empty())
			{
				if (Walls.valid())
				{
					const double RefineStart = FPlatformTime::Seconds();
					Refined = Walls.sector(Sector);
					LandRefineMs += Ms(RefineStart);
				}
				RefinedSectors += Refined.changed ? 1 : 0;
				Tiles = Refined.changed ? Refined.tiles : ei::cliffs::sectorTiles(Terrain.sectorsX * 16, Sector.sx, Sector.sy);
			}
			const ei::MeshArrays& Authored = Layer == 0 ? (Refined.changed ? Refined.mesh : Sector.land) : WaterByMat[size_t(Job - 1)].second;
			if (Authored.empty())
			{
				continue;
			}
			L.Authored = &Authored;
			L.bRefined = Layer == 0 && Refined.changed;
			ei::MeshArrays& Lifted = L.Lifted;
			bool& bSoftened = L.bSoftened;
			bool& bDenseTiles = L.bDenseTiles;
			if (Layer == 0 && bSoft && Tiles.size() == Authored.positions.size())
			{
				// Lift the authored vertices (soft_surface); the snow tiles the
				// tracks mark are patched in split 16 x 16 (UpdateSoftGround).
				const double SoftStart = FPlatformTime::Seconds();
				ON_SCOPE_EXIT { LandSoftMs += Ms(SoftStart); };
				Lifted = Authored;
				int32 Raised = 0;
				for (ei::Vec3& V : Lifted.positions)
				{
					const float Lift = Soft.surface({V.x, V.y}, V.z).thickness;
					V.z += Lift;
					Raised += Lift > 0.0f ? 1 : 0;
				}
				const int32 TileW = Terrain.sectorsX * 16;
				for (const int32_t Tile : Tiles)
				{
					if (Soft.dense(Tile % TileW, Tile / TileW))
					{
						bDenseTiles = true;
						break;
					}
				}
				bSoftened = Raised > 0 || bDenseTiles;
				SoftLifted += Raised;
			}
			const ei::MeshArrays& A = bSoftened ? Lifted : Authored;
			if (Layer == 0)
			{
				// Coarse land (UV2 = 0): no track displacement; its patched tiles sink.
				L.SoftUV.assign(A.positions.size(), {0.0f, 0.0f});
			}
			EIUnreal::FMeshInput& In = L.In;
			In.Positions = &A.positions;
			In.Normals = &A.normals;
			In.UV = &A.uv;
			In.Colors = &A.colors;
			In.Indices = &A.indices;
			In.RemapUV = EIUnreal::AtlasRemap(A, AtlasCount);
			In.bPrecise = Layer == 0;
			if (Layer == 1 && A.material.size() == A.positions.size())
			{
				std::vector<ei::Vec2>& WaveUV = L.WaveUV;
				WaveUV.resize(A.positions.size());
				if (bWaterFx && ei::water::seaMaterial(Terrain.prefix, L.WaterMat))
				{
					if (Coast.distance.empty()) Coast = ei::water::buildCoast(Terrain, L.WaterMat);
					L.CoastUV.reserve(A.positions.size());
					for (const ei::Vec3& V : A.positions) L.CoastUV.push_back(Coast.at(V.x, V.y));
					In.UV3 = &L.CoastUV;
				}
				for (size_t I = 0; I < A.positions.size(); ++I)
				{
					const uint16_t Mat = A.material[I];
					const ei::TerrainMaterial* M = Mat < Terrain.materials.size() ? &Terrain.materials[Mat] : nullptr;
					const ei::Vec3& V = A.positions[I];
					const int CX = ((int(std::floor(V.x + 0.5f)) % 32) + 32) % 32;
					const int CY = ((int(std::floor(V.y + 0.5f)) % 32) + 32) % 32;
					// The liquid's surface rides on the phase: + 16 swamp, + 32 lava, + 48 surf (M_EIWater), only
					// with Water and lava effects; off, the original water (GitHub #196: lava glowed with it off).
					const ei::water::Surface Kind = ei::water::surfaceAt(Terrain, LavaMats, int(Mat), V.x, V.y);
					const bool bSurf = Kind == ei::water::Surface::Water && ei::water::surfMaterial(Terrain.prefix, int(Mat), false);
					if (FlowTexture && !L.bRiver && !bSurf && Kind == ei::water::Surface::Water)
					{
						L.bRiver = FlowAt(V.x, V.y).SizeSquared() > 0.015 * 0.015;
					}
					const float Flag = ei::water::surfaceFlag(Kind, bSurf, bWaterFx);
					SurfVertices += bSurf ? 1 : 0;
					LavaVertices += Kind == ei::water::Surface::Lava ? 1 : 0;
					SwampVertices += Kind == ei::water::Surface::Swamp ? 1 : 0;
					WaveUV[I] = {M && M->type != 4 ? M->wave : 0.0f, PhaseGrid[size_t(CY * 33 + CX)] + Flag};
				}
				In.UV1 = &WaveUV;
				// CL-136: UV2 = (the water's depth over the terrain at the vertex in metres, 1): the shore's
				// fade for what reads no scene depth (the path tracer, reflections). Negative over land.
				// GitHub #266: y = 1 + the material's self_illum, the E of the original's light (lava's glow).
				L.SoftUV.resize(A.positions.size());
				for (size_t I = 0; I < A.positions.size(); ++I)
				{
					const ei::Vec3& V = A.positions[I];
					const uint16_t Mat = A.material[I];
					const float Emission = Mat < Terrain.materials.size() ? ei::water::vertexEmission(Terrain.materials[Mat]) : 1.0f;
					L.SoftUV[I] = {V.z - Terrain.heightAt(V.x, V.y), Emission};
				}
				In.UV2 = &L.SoftUV;
			}
			if (Layer == 0 && Tiles.size() == A.positions.size())
			{
				// (x, y) rather than the id: the fast build stores UVs as halves,
				// exact only to 2048.
				const int32 TileW = Terrain.sectorsX * 16;
				std::vector<ei::Vec2>& TileUV = L.TileUV;
				TileUV.resize(Tiles.size());
				for (size_t I = 0; I < Tiles.size(); ++I)
				{
					TileUV[I] = {float(Tiles[I] % TileW), float(Tiles[I] / TileW)};
				}
				In.UV1 = &TileUV;
			}

			if (Layer == 0)
			{
				In.UV2 = &L.SoftUV;
			}
			if (bCollision && Layer == 0 && (bSoftened || L.bRefined))
			{
				// The authored land, before the cliffs' refinement and the snow's lift.
				const ei::MeshArrays& Solid = Sector.land;
				L.bHull = true;
				L.HullIn.Positions = &Solid.positions;
				L.HullIn.Normals = &Solid.normals;
				L.HullIn.UV = &Solid.uv;
				L.HullIn.Indices = &Solid.indices;
			}
			LandJobs.push_back(std::move(Land));
		}
	}
	{
		const double FillStart = FPlatformTime::Seconds();
		const bool bDescriptions = EIUnreal::DescriptionMeshes(), bSolidLand = bCollision;
		ParallelFor(int32(LandJobs.size()), [&LandJobs, bDescriptions, bSolidLand](int32 I)
		{
			FLandJob& L = *LandJobs[size_t(I)];
			L.bSolidMesh = bSolidLand && L.Layer == 0 && !L.bSoftened && !L.bRefined;
			// The render data itself: the engine's build of a description took 0.85 s of zone19's load on the game thread.
			L.bFilled = bDescriptions ? EIUnreal::FillDescription(L.Desc, L.In) : EIUnreal::FillRenderData(L.Fill, L.In, L.bSolidMesh);
			L.bHullFilled = L.bHull && (bDescriptions ? EIUnreal::FillDescription(L.HullDesc, L.HullIn) : EIUnreal::FillRenderData(L.HullFill, L.HullIn, true));
		});
		EIUnreal::MeshBuildTimes().DescriptionMs += Ms(FillStart);
		Stats.Add(TEXT("terrain_build_fill_ms"), Ms(FillStart));
	}
	// The meshes, their collision cooking on the task workers; the components once every cook is done.
	EIUnreal::BeginPhysicsCooks();
	for (const std::unique_ptr<FLandJob>& Land : LandJobs)
	{
		FLandJob& L = *Land;
		if (L.bHullFilled)
		{
			L.HullMesh = L.HullFill.Render ? EIUnreal::BuildMeshFromRenderData(this, MoveTemp(L.HullFill), LandMaterial, true, &L.HullIn)
				: EIUnreal::BuildMeshFromDescription(this, L.HullDesc, LandMaterial, true);
			L.HullDesc = FMeshDescription();
			if (L.HullMesh)
			{
				Meshes.Add(L.HullMesh);
			}
		}
		const double MeshStart = FPlatformTime::Seconds();
		UMaterialInterface* LandOrWater = L.Layer == 0 ? LandMaterial : WaterMaterial.Get();
		L.Mesh = !L.bFilled ? nullptr : L.Fill.Render ? EIUnreal::BuildMeshFromRenderData(this, MoveTemp(L.Fill), LandOrWater, L.bSolidMesh, &L.In)
			: EIUnreal::BuildMeshFromDescription(this, L.Desc, LandOrWater, L.bSolidMesh, L.In.bPrecise);
		L.Desc = FMeshDescription();
		LandMeshMs += Ms(MeshStart);
		if (L.Mesh)
		{
			Meshes.Add(L.Mesh);
		}
	}
	{
		const double WaitStart = FPlatformTime::Seconds();
		EIUnreal::FinishPhysicsCooks();
		Stats.Add(TEXT("terrain_build_cook_wait_ms"), Ms(WaitStart));
		int32 Cooked = 0;
		for (const std::unique_ptr<FLandJob>& Land : LandJobs)
		{
			Cooked += EIUnreal::HasCookedTriangles(Land->HullMesh) ? 1 : 0;
			const bool bSolidMesh = bCollision && Land->Layer == 0 && !Land->bSoftened && !Land->bRefined;
			Cooked += bSolidMesh && EIUnreal::HasCookedTriangles(Land->Mesh) ? 1 : 0;
		}
		Stats.Add(TEXT("terrain_build_cooked_meshes"), double(Cooked));
		Stats.Add(TEXT("terrain_build_cook_failures"), double(EIUnreal::MeshBuildTimes().CookFailures));
	}
	for (const std::unique_ptr<FLandJob>& Land : LandJobs)
	{
		FLandJob& L = *Land;
		const ei::TerrainSector& Sector = *L.Sector;
		const int32 Layer = L.Layer;
		const bool bSoftened = L.bSoftened, bDenseTiles = L.bDenseTiles;
		{
			const bool bSolid = bCollision && Layer == 0;
			if (UStaticMesh* HullMesh = L.HullMesh)
			{
				AddTerrainHull(HullMesh);
			}
			UStaticMesh* Mesh = L.Mesh;
			if (!Mesh)
			{
				continue;
			}
			const double ComponentStart = FPlatformTime::Seconds();
			ON_SCOPE_EXIT { LandComponentMs += Ms(ComponentStart); };
			UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
			if (Layer == 0 && bGroundContact)
			{
				C->RuntimeVirtualTextures.Add(GroundRVT);
				C->VirtualTextureRenderPassType = ERuntimeVirtualTextureMainPassType::Always;
			}
			C->SetMobility(EComponentMobility::Static);
			if (!L.CoastUV.empty() || L.bRiver)
			{
				// Include wave crests in the bounds of otherwise flat sectors.
				Mesh->SetPositiveBoundsExtension(FVector(60.0));
				Mesh->SetNegativeBoundsExtension(FVector(60.0));
				Mesh->CalculateExtendedBounds();
				C->bEvaluateWorldPositionOffsetInRayTracing = EIRayTracedSceneRequested();
			}
			C->SetStaticMesh(Mesh);
			if (bDenseTiles)
			{
				SoftSectorAt.Add(Sector.sy * Terrain.sectorsX + Sector.sx, int32(SoftSectorList.size()));
				FSoftSector& S = SoftSectorList.emplace_back();
				S.Lifted = std::move(L.Lifted);
				S.Tiles = L.Tiles;
				S.Sx = Sector.sx;
				S.Sy = Sector.sy;
				S.Coarse = C;
				// The path tracer sees the patched tiles collapse (M_EITerrain WPO).
				C->bEvaluateWorldPositionOffsetInRayTracing = EIRayTracedSceneRequested();
				++SoftSectors;
			}
			if (bSolid && !bSoftened && !L.bRefined)
			{
				C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			}
			else
			{
				C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			}
			if (Layer == 0)
			{
				LandParts.Add(C);
			}
			if (Layer == 1)
			{
				C->SetCastShadow(false);
				// Classic figure lights use channel 2 for water's remaining engine point light.
				C->SetLightingChannels(true, false, true);
				C->bReceivesDecals = false;  // ground marks lie on the land (the remake's decal layer)
				WaterParts.FindOrAdd(L.WaterMat).Add(C);
				++WaterSectors;
			}
			C->SetupAttachment(RootComponent);
			C->RegisterComponent();
			AddInstanceComponent(C);
		}
	}
	Stats.Add(TEXT("terrain_build_ms"), Ms(T));
	Stats.Add(TEXT("terrain_build_refine_ms"), LandRefineMs);
	Stats.Add(TEXT("terrain_build_soft_ms"), LandSoftMs);
	Stats.Add(TEXT("terrain_build_mesh_ms"), LandMeshMs);
	Stats.Add(TEXT("terrain_build_component_ms"), LandComponentMs);
	Stats.Add(TEXT("terrain_build_description_ms"), EIUnreal::MeshBuildTimes().DescriptionMs);
	Stats.Add(TEXT("terrain_build_static_ms"), EIUnreal::MeshBuildTimes().BuildMs);
	Stats.Add(TEXT("terrain_build_physics_ms"), EIUnreal::MeshBuildTimes().PhysicsMs);
	Stats.Add(TEXT("terrain_build_meshes"), double(EIUnreal::MeshBuildTimes().Meshes));
	Stats.Add(TEXT("terrain_build_collision_meshes"), double(EIUnreal::MeshBuildTimes().Collision));
	Stats.Add(TEXT("terrain_sectors"), double(Terrain.sectors.size()));
	Stats.Add(TEXT("water_sectors"), WaterSectors);
	Stats.Add(TEXT("cliff_refined_sectors"), RefinedSectors);
	Stats.Add(TEXT("soft_sectors"), SoftSectors);
	Stats.Add(TEXT("soft_lifted_vertices"), SoftLifted);
	if (!SoftSectorList.empty() && SoftTileW > 0 && SoftTileH > 0)
	{
		SoftTileTexels.SetNumZeroed(SoftTileW * SoftTileH);
		SoftTileTexture = UTexture2D::CreateTransient(SoftTileW, SoftTileH, PF_G8);
		if (SoftTileTexture)
		{
			SoftTileTexture->SRGB = false;
			SoftTileTexture->Filter = TF_Nearest;
			SoftTileTexture->AddressX = TA_Clamp;
			SoftTileTexture->AddressY = TA_Clamp;
			FTexture2DMipMap& Mip = SoftTileTexture->GetPlatformData()->Mips[0];
			FMemory::Memzero(Mip.BulkData.Lock(LOCK_READ_WRITE), SoftTileW * SoftTileH);
			Mip.BulkData.Unlock();
			SoftTileTexture->UpdateResource();
			LandMaterial->SetTextureParameterValue(TEXT("SoftTiles"), SoftTileTexture);
			LandMaterial->SetVectorParameterValue(TEXT("SoftTileSize"), FLinearColor(float(SoftTileW), float(SoftTileH), 0.0f, 0.0f));
		}
	}
	Stats.Add(TEXT("cliff_refined_triangles"), Walls.valid() ? Walls.refinedTriangles() : 0);
	Stats.Add(TEXT("cliff_snow_bevelled"), Walls.valid() ? double(Walls.snowBevelled()) : 0.0);
	return KeepKey;
}

bool AEIMapActor::LoadMap(const FString& GameRoot, const FString& MapName, const FString& MobName, bool bUnits,
	bool bLightShadows, FString& OutError, const AEIMapActor* ArenaAtlasSource)
{
	const double Start = FPlatformTime::Seconds();
	Data = MakeShared<FEIMapData>();
	std::string Error;
	// -EIMapOriginalArchives is the test's control: the map as it was, on the original archives.
	static const bool bOriginalArchives = FParse::Param(FCommandLine::Get(), TEXT("EIMapOriginalArchives"));
	if (UEIGameDataSubsystem* Shared = !bOriginalArchives ? UEIGameDataSubsystem::Get(this) : nullptr;
		Shared && Shared->CanShareMapData(GameRoot))
	{
		// The open game's archives and database, mods mounted, instead of opening all of them again for each map
		// (load audit LDP: three opens per campaign switch, nine for an Autochess tournament's courtyards).
		Data->Game.share(Shared->Game());
	}
	else
	{
		if (!Data->Game.open(TCHAR_TO_UTF8(*GameRoot), &Error))
		{
			OutError = UTF8_TO_TCHAR(Error.c_str());
			return false;
		}
		// The map's own copy of the data reads the mounted packages too (issue 152).
		if (!bOriginalArchives) EIMods::ApplyMounted(Data->Game);
	}
	const std::string Map = TCHAR_TO_UTF8(*MapName.ToLower());
	std::unique_ptr<ei::ResArchive> Mpr = ei::ResArchive::open(Data->Game.findFile("maps/" + Map + ".mpr"));
	if (!Mpr)
	{
		OutError = FString::Printf(TEXT("Cannot open maps/%s.mpr under %s"), *MapName, *GameRoot);
		return false;
	}
	Stats.Add(TEXT("archives_ms"), Ms(Start));
	double T = FPlatformTime::Seconds();
	Data->Terrain = TerrainFactory ? TerrainFactory(*Mpr, Map) : ei::Terrain::load(*Mpr, Map);
	if (!Data->Terrain)
	{
		OutError = FString::Printf(TEXT("Bad terrain header in %s.mpr"), *MapName);
		return false;
	}
	const ei::Terrain& Terrain = *Data->Terrain;
	// AUD-87ffd75: like Godot (terrain.gd "Missing sector"), a map with missing or short sectors still loads, flat
	// there, and says so.
	Stats.Add(TEXT("terrain_missing_sectors"), double(Terrain.missingSectors));
	if (Terrain.missingSectors > 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("maps/%s.mpr: %d of %d terrain sectors are missing or short; they load flat"),
			*MapName, Terrain.missingSectors, Terrain.sectorsX * Terrain.sectorsY);
	}
	// A held LMP zone builds while the player plays; the player's cover is not its (AUD-039769e).
	UEILoadingScreen* Loading = EILmpWorlds::IsSubWorld(GetWorld()) || bReferenceOnly ? nullptr : UEILoadingScreen::Get(this);
	if (Loading) Loading->MapRead();
	Data->QueryHeights.build(Terrain);
	Stats.Add(TEXT("quantized_height_cells"), double(Data->QueryHeights.width()) * Data->QueryHeights.height());
	Stats.Add(TEXT("terrain_decode_ms"), Ms(T));

	const FString KeepKey = LoadTerrainMeshes(MapName, ArenaAtlasSource);
	if (bCollision)
	{
		BuildWaterNavigation();
		BuildGroundNavigation();
	}

	// Objects.
	if (Loading) Loading->Step(2);
	T = FPlatformTime::Seconds();
	if (SceneryFactory)
	{
		Data->Mob = SceneryFactory();
		Stats.Add(TEXT("mob_loaded"), 1.0);
	}
	else
	{
		const ei::Bytes MobBytes = Data->Game.readFile("maps/" + std::string(TCHAR_TO_UTF8(*MobName.ToLower())) + ".mob");
		Data->Mob = ei::Mob::load(MobBytes);
		Stats.Add(TEXT("mob_loaded"), MobBytes.empty() ? 0.0 : 1.0);
	}
	Data->MobFile = TCHAR_TO_UTF8(*MobName.ToLower());
	if (!SceneryFactory && !bReferenceOnly) MergeSideQuest(MapName, MobName);
	// Match CatacombLift.apply before model placement, lever construction and query stamps.
	Data->CatacombMoves=ei::catacomb::apply(Data->Game.officialAstral,TCHAR_TO_UTF8(*MapName),TCHAR_TO_UTF8(*MobName),Data->Mob,Terrain);
	Stats.Add(TEXT("catacomb_relocated_controls"),double(Data->CatacombMoves.size()));
	Data->Scenery.RecordKeys=ei::scenery::recordKeys(Data->Mob);
	int32 Missing = 0;
	// Without bUnits the units are spawned by the game mode from the game data's own caches, and the part loop
	// below drops unit parts: decoding their models, .adb and idle clips here would be thrown away. A skipped
	// template (the menu signpost) must still reach SkippedObjects, so a UNIT one keeps the unit records.
	bool bPlaceUnits = bUnits || FParse::Param(FCommandLine::Get(), TEXT("EIMapPlaceAllUnits"));  // the old decode, for timing
	for (const ei::MobObject& O : Data->Mob.objects)
		bPlaceUnits = bPlaceUnits || (O.kind == "UNIT" && !SkipTemplates.IsEmpty()
			&& SkipTemplates.Contains(FString(UTF8_TO_TCHAR(O.templ.c_str())).ToLower()));
	Stats.Add(TEXT("unit_records_placed"), bPlaceUnits ? 1.0 : 0.0);
	std::vector<ei::PlacedPart> Parts = ei::placeObjects(Data->Game, Terrain, Data->Mob, Data->Models, &Missing,
		bUnits ? &Data->Units : nullptr, bPlaceUnits);
	if (SceneryPartsFactory) SceneryPartsFactory(Data->Mob, Terrain, Parts, Data->Models);
	AddQueryObjects(Data->Mob, Parts);
	Stats.Add(TEXT("objects_decode_ms"), Ms(T));
	if (Loading) Loading->Step(3);
	if (!SkipTemplates.IsEmpty())
	{
		TSet<int32> Recorded;
		for (const ei::PlacedPart& P : Parts)
		{
			if (P.object < 0 || !SkipTemplates.Contains(FString(UTF8_TO_TCHAR(P.templ.c_str())).ToLower()) || Recorded.Contains(P.object))
			{
				continue;
			}
			Recorded.Add(P.object);
			const ei::MobObject& O = Data->Mob.objects[size_t(P.object)];
			FSkippedObject& S = SkippedObjects.AddDefaulted_GetRef();
			S.Template = UTF8_TO_TCHAR(O.templ.c_str());
			S.Texture = UTF8_TO_TCHAR(O.texture.c_str());
			S.Location = EIUnreal::PosD(P.objectPosition);
			S.Rotation = EIUnreal::Rot(P.rotation);
			S.Complexion = FVector(O.complexion.x, O.complexion.y, O.complexion.z);
			for (const std::string& Part : O.parts)
			{
				S.Parts.Add(UTF8_TO_TCHAR(Part.c_str()));
			}
		}
		std::erase_if(Parts, [this](const ei::PlacedPart& P) { return P.object >= 0 && SkipTemplates.Contains(FString(UTF8_TO_TCHAR(P.templ.c_str())).ToLower()); });
	}
	UnitSpawns.Reset();
	for (const ei::MobObject& O : Data->Mob.objects)
	{
		if (O.kind == "UNIT" && !O.templ.empty()
			&& std::none_of(WaitingQuestUnits.begin(), WaitingQuestUnits.end(), [&O](const auto& W) { return W.second == O.nid; }))
		{
			FEIUnitSpawn& S = UnitSpawns.Add_GetRef(UnitSpawnFor(O));
			S.bRetired = RetiredQuestUnits.count(O.nid) > 0;
		}
	}
	ZoneUnitSpawns = UnitSpawns.Num();

	T = FPlatformTime::Seconds();
	double MeshMs = 0, TextureMs = 0;
	std::map<std::pair<const ei::Fig*, std::string>, UStaticMesh*> MeshCache;
	TMap<TPair<UStaticMesh*, UMaterialInstanceDynamic*>, TArray<FTransform>> Groups;
	TMap<TPair<UStaticMesh*, UMaterialInstanceDynamic*>, TArray<int32>> SceneryGroupParts;
	// Unit parts get their own movable components: group key -> (unit, link) per instance.
	TMap<TPair<UStaticMesh*, UMaterialInstanceDynamic*>, TArray<FTransform>> UnitGroupTransforms;
	TMap<TPair<UStaticMesh*, UMaterialInstanceDynamic*>, TArray<TPair<int32, int32>>> UnitGroupLinks;
	int32 PlacedParts = 0;
	// Static scenery is merged per texture and 64 m cell (fewer draws, ray
	// tracing instances and shadow casters); -EINoMerge keeps one instanced
	// component per part mesh. Units stay instanced: they move in the game.
	const bool bMerge = !FParse::Param(FCommandLine::Get(), TEXT("EINoMerge"));
	constexpr float Cell = 64.0f;
	// A part's vertices waiting for its group (ei::scenery::append, then markObject): placement only lists them, and
	// every group appends its own in their order on the task workers afterwards, the same arrays as appended in place.
	struct FPendingAppend
	{
		const ei::FigMesh* Source;
		const ei::PlacedPart* Part;
		bool bSways;
		float Stiff;
		int FadeId;
	};
	struct FMerged : ei::scenery::Geometry
	{
		std::vector<int32> Parts;
		std::vector<FPendingAppend> Pending;
	};
	// The last key: 1 for parts without a movement footprint (nav_grid.gd:
	// "CROWN*" parts are kind 2 and ignored, "EMPTY*" parts have none), so tree
	// crowns keep their collision for traces but cut no hole in the navmesh.
	std::map<std::tuple<UMaterialInstanceDynamic*, int, int, int>, FMerged> Merged;
	std::map<std::pair<const ei::Fig*, std::string>, ei::FigMesh> BuiltParts;
	// Two-sided shading takes the facing from the triangle: scenery normals
	// that the original's vertex lighting left on the back of leaf cards are
	// turned to their faces (ei::gfx::alignNormals).
	int32 AlignedNormals = 0;
	auto PartMesh = [&BuiltParts, &AlignedNormals](const ei::PlacedPart& P) -> const ei::FigMesh&
	{
		char Key[96];
		std::snprintf(Key, sizeof Key, "%.6g|%.6g|%.6g", P.complexion.x, P.complexion.y, P.complexion.z);
		auto Found = BuiltParts.find({P.fig, Key});
		if (Found == BuiltParts.end())
		{
			Found = BuiltParts.emplace(std::make_pair(P.fig, std::string(Key)), ei::fig::build(*P.fig, P.complexion, EIRenderLighting::FigureZeroNormal(P.templ.rfind("nafl", 0) == 0))).first;
			ei::FigMesh& M = Found->second;
			// A card turns to its viewed face in the traced flora material, with no alignment in the remake's tracer.
			if (!(P.templ.rfind("nafl", 0) == 0 && EIRenderLighting::PlansSampledLighting()))
			{
				AlignedNormals += ei::gfx::alignNormals(M.positions, M.normals, M.indices);
			}
		}
		return Found->second;
	};
	// figure.gd sways: which flora figures (nafl* templates) move in the wind,
	// from how their shown parts sample the texture (cut-out leaf cards).
	std::map<std::string, ei::wind::SwayCount> SwayCounts;  // template|texture
	auto SwayKey = [](const ei::PlacedPart& P)
	{
		std::string T = P.templ;
		for (char& C : T)
		{
			C = char(std::tolower(uint8(C)));
		}
		return T.rfind("nafl", 0) == 0 ? T + "|" + P.texture : std::string();
	};
	// The port's own leaves on swaying flora (ei::leaves): every leaf texel of a crown card grows a small leaf.
	// They are merged apart from the cards, per material and cell: no collision, no navigation. A map keeps
	// LeafBudget of them; past it they are thinned and the kept ones grow (ei::leaves::thin). They follow the
	// leaf row (gfx_foliage_light) until the settings have a row of their own; phones have none.
	// -EILeaves=off, -EILeafShape=per m2,length,width,lift,fold,lit, -EILeafBudget=leaves on the map.
	FEILeafRules& LeafRules = Data->Scenery.Leaves;
	LeafRules = FEILeafRules();
	{
		FString Word, Tried;
		FParse::Value(FCommandLine::Get(), TEXT("EILeaves="), Word);
		FParse::Value(FCommandLine::Get(), TEXT("EILeafShape="), Tried, false);
		LeafRules.bOn = bMerge && bWind && Word != TEXT("off") && EIGraphicsSettings::On("gfx_foliage_light") && GMaxRHIFeatureLevel >= ERHIFeatureLevel::SM5;
		TArray<FString> Words;
		Tried.ParseIntoArray(Words, TEXT(","));
		const auto Value = [&Words](int32 Index, float Default) { return Words.IsValidIndex(Index) ? FCString::Atof(*Words[Index]) : Default; };
		LeafRules.Shape.perSquareMetre = Value(0, LeafRules.Shape.perSquareMetre);
		LeafRules.Shape.length = Value(1, LeafRules.Shape.length);
		LeafRules.Shape.width = Value(2, LeafRules.Shape.width);
		LeafRules.Shape.lift = Value(3, LeafRules.Shape.lift);
		LeafRules.Shape.fold = Value(4, LeafRules.Shape.fold);
		LeafRules.Shape.lit = Value(5, LeafRules.Shape.lit);
	}
	int32 LeafBudget = ei::leaves::MapBudget;
	FParse::Value(FCommandLine::Get(), TEXT("EILeafBudget="), LeafBudget);
	struct FLeafy
	{
		ei::FigMesh Leaves;
		bool bThinned = false;
	};
	struct FLeafGroup : ei::scenery::Geometry
	{
		std::vector<int32> Parts;
		std::vector<FPendingAppend> Pending;
	};
	std::map<std::string, ei::Image> LeafImages;
	std::map<std::tuple<const ei::Fig*, std::string, std::string>, FLeafy> LeafyParts;
	int32 LeafModels = 0, LeavesPlaced = 0;
	int64 LeavesGrown = 0;
	auto LeafKey = [](const ei::PlacedPart& P)
	{
		char Key[96];
		std::snprintf(Key, sizeof Key, "%.6g|%.6g|%.6g", P.complexion.x, P.complexion.y, P.complexion.z);
		return std::make_tuple(P.fig, std::string(Key), P.texture);
	};
	auto Leafy = [&](const ei::PlacedPart& P) -> FLeafy&
	{
		const auto LeafId = LeafKey(P);
		auto Found = LeafyParts.find(LeafId);
		if (Found == LeafyParts.end())
		{
			FLeafy Built;
			Built.Leaves = SceneryLeavesGrown(Data->Game, LeafRules.Shape, P, LeafImages);
			LeafModels += Built.Leaves.positions.empty() ? 0 : 1;
			Found = LeafyParts.emplace(LeafId, std::move(Built)).first;
		}
		return Found->second;
	};
	std::map<std::tuple<UMaterialInstanceDynamic*, int, int>, FLeafGroup> LeafMerged;
	const double SwayStart = FPlatformTime::Seconds();
	if (bWind && bMerge)
	{
		std::set<std::string> Counted;
		// The same decoded albedo serves the leaf growth below (load audit, third sweep: each swaying texture was
		// decoded once here and again for its leaves).
		std::map<std::string, ei::Image>& Albedo = LeafImages;
		for (const ei::PlacedPart& P : Parts)
		{
			const std::string Key = P.isUnit ? std::string() : SwayKey(P);
			if (Key.empty() || !P.fig || !Counted.insert(Key + "|" + P.part).second)
			{
				continue;
			}
			auto Image = Albedo.find(P.texture);
			if (Image == Albedo.end())
			{
				Image = Albedo.emplace(P.texture, Data->Game.loadImage(P.texture)).first;
			}
			const ei::FigMesh& Mesh = PartMesh(P);
			ei::wind::countCutOut(SwayCounts[Key], Image->second, Mesh.uv, Mesh.indices);
		}
	}
	{
		TArray<FString> Names;
		for (const ei::PlacedPart& P : Parts)
		{
			if (!P.isUnit || bUnits)
			{
				Names.AddUnique(UTF8_TO_TCHAR(P.texture.c_str()));
			}
		}
		// LDP-0fe597d: the levers' textures join the scenery's batch (SpawnLevers takes them prepared).
		for (const ei::MobObject& O : Data->Mob.objects)
			if (O.kind == "LEVER" && !O.templ.empty() && O.templ != "stst151") Names.AddUnique(UTF8_TO_TCHAR(O.texture.c_str()));
		Stats.Add(TEXT("sway_counts_ms"), Ms(SwayStart));
		const double P0 = FPlatformTime::Seconds();
		PrepareFigureImages(Names);
		Stats.Add(TEXT("figure_images_ms"), Ms(P0));
	}
	{
		// NavGrid._footprint_of for the objects with crowns: each part's box
		// (not "EMPTY*") at the object's complexion, "CROWN*" parts kind 2.
		const double S0 = FPlatformTime::Seconds();
		CrownSpans = ei::sight::Spans();
		std::map<int, std::vector<const ei::PlacedPart*>> ByObject;
		for (const ei::PlacedPart& P : Parts)
		{
			if (!P.isUnit && P.object >= 0 && P.fig && Data->Mob.objects[size_t(P.object)].kind != "LEVER")
			{
				ByObject[P.object].push_back(&P);
			}
		}
		for (const auto& [Object, Of] : ByObject)
		{
			std::vector<ei::sight::PartBox> Boxes;
			bool bCrown = false;
			for (const ei::PlacedPart* P : Of)
			{
				const bool bIsCrown = P->part.rfind("crown", 0) == 0;
				const ei::sight::Box B = P->part.rfind("empty", 0) == 0 ? ei::sight::Box() : ei::sight::figBox(*P->fig, P->complexion);
				if (!B.valid)
				{
					continue;
				}
				const ei::Vec3 O{P->partOffset.x + B.centre.x, P->partOffset.y + B.centre.y, P->partOffset.z + B.centre.z};
				Boxes.push_back({{O.x + B.min.x, O.y + B.min.y, O.z + B.min.z}, {O.x + B.max.x, O.y + B.max.y, O.z + B.max.z},
					bIsCrown ? ei::sight::KindCrown : ei::sight::KindSolid});
				bCrown = bCrown || bIsCrown;
			}
			if (bCrown)
			{
				CrownSpans.addObject(Data->Scenery.RecordKeys[size_t(Object)], Boxes, Of.front()->rotation, Of.front()->objectPosition);
			}
		}
		Stats.Add(TEXT("sight_crown_objects"), double(CrownSpans.objects()));
		Stats.Add(TEXT("sight_crown_cells"), double(CrownSpans.cells()));
		Stats.Add(TEXT("sight_crown_ms"), Ms(S0));
	}
	const double GrowStart = FPlatformTime::Seconds();
	if (LeafRules.bOn)
	{
		auto GrowsLeaves = [&](const ei::PlacedPart& P)
		{
			const std::string Sway = P.isUnit || !P.fig || !bWind ? std::string() : SwayKey(P);
			const auto Count = Sway.empty() ? SwayCounts.end() : SwayCounts.find(Sway);
			return Count != SwayCounts.end() && ei::wind::sways(Count->second) && !(P.object >= 0 && Data->Mob.objects[size_t(P.object)].kind == "LEVER");
		};
		// Each leafy model grows once, on the task workers: the albedo is read here first,
		// so the workers only look images up (SceneryLeavesGrown finds every one).
		std::vector<const ei::PlacedPart*> ToGrow;
		{
			std::set<std::tuple<const ei::Fig*, std::string, std::string>> Queued;
			for (const ei::PlacedPart& P : Parts)
			{
				if (GrowsLeaves(P) && Queued.insert(LeafKey(P)).second)
				{
					ToGrow.push_back(&P);
					if (ei::leaves::growsOn(P.templ) && !LeafImages.count(P.texture))
					{
						LeafImages.emplace(P.texture, Data->Game.loadImage(P.texture));
					}
				}
			}
		}
		std::vector<ei::FigMesh> GrownModels(ToGrow.size());
		const ei::leaves::Shape GrowShape = LeafRules.Shape;
		ParallelFor(int32(ToGrow.size()), [&](int32 I)
		{
			GrownModels[size_t(I)] = SceneryLeavesGrown(Data->Game, GrowShape, *ToGrow[size_t(I)], LeafImages);
		});
		for (size_t I = 0; I < ToGrow.size(); ++I)
		{
			LeafModels += GrownModels[I].positions.empty() ? 0 : 1;
			FLeafy Built;
			Built.Leaves = std::move(GrownModels[I]);
			LeafyParts.emplace(LeafKey(*ToGrow[I]), std::move(Built));
		}
		for (const ei::PlacedPart& P : Parts)
		{
			if (GrowsLeaves(P))
			{
				LeavesGrown += int64(Leafy(P).Leaves.positions.size() / ei::leaves::VerticesPerLeaf);
			}
		}
		LeafRules.Keep = ei::leaves::keepFor(LeavesGrown, LeafBudget);
	}
	Stats.Add(TEXT("leaf_grow_ms"), Ms(GrowStart));
	const double PlaceStart = FPlatformTime::Seconds();
	SightPass.Reset();
	int32 SwayingParts = 0;
	std::set<int> LeafyObjects;
	// CL-174 (object_water.gd): with gfx_water the stst101 fountain's pool00 basin is water (M_EIBasinWater with the
	// water's ripple layers); its stone keeps the figure. Merged scenery only; both halves are scenery parts, so chunk
	// rebuilds split the same way (SceneryPartMesh).
	UMaterialInstanceDynamic* BasinMaterial = nullptr;
	std::map<const ei::FigMesh*, ei::water::BasinSplit> BasinSplits;
	int32 BasinParts = 0;
	if (bMerge && WaterMaterial && EIGraphicsSettings::On("gfx_water"))
	{
		BasinMaterial = UMaterialInstanceDynamic::Create(Base(BasinWaterPath), this);
		for (const TCHAR* Name : {TEXT("RippleA"), TEXT("RippleB")})
		{
			UTexture* Ripple = nullptr;
			if (WaterMaterial->GetTextureParameterValue(FHashedMaterialParameterInfo(FName(Name)), Ripple) && Ripple)
			{
				BasinMaterial->SetTextureParameterValue(FName(Name), Ripple);
			}
		}
		OtherMaterials.Add(BasinMaterial);
	}
	AmbientScenery = ei::ambient::Scenery();
	for (const ei::PlacedPart& P : Parts)
	{
		const int64 SceneryKey=P.object>=0 && size_t(P.object)<Data->Scenery.RecordKeys.size()?Data->Scenery.RecordKeys[size_t(P.object)]:MIN_int64;
		if (P.isUnit && !bUnits)
		{
			continue;
		}
		if (P.object >= 0 && Data->Mob.objects[size_t(P.object)].kind == "LEVER")
		{
			RegisterSceneryPart(P,nullptr,false,0,ei::scenery::bounds(PartMesh(P)),true);
			continue;  // AEILever draws and collides its own morphing figure
		}
		if (bMerge && !P.isUnit)
		{
			const std::string Sway = bWind ? SwayKey(P) : std::string();
			const auto Count = Sway.empty() ? SwayCounts.end() : SwayCounts.find(Sway);
			const bool bSways = Count != SwayCounts.end() && ei::wind::sways(Count->second);
			const double M0 = FPlatformTime::Seconds();
			const FString TextureName = UTF8_TO_TCHAR(P.texture.c_str());
			UMaterialInstanceDynamic* Material = bSways ? FoliageMaterial(TextureName) : FigureMaterial(TextureName);
			TextureMs += Ms(M0);
			const double B0 = FPlatformTime::Seconds();
			FLeafy* Grown = bSways && LeafRules.bOn ? &Leafy(P) : nullptr;
			if (Grown && !Grown->bThinned)
			{
				Grown->Leaves = ei::leaves::thin(Grown->Leaves, LeafRules.Keep, ei::leaves::seedFor(P.templ, P.part));
				Grown->bThinned = true;
			}
			const ei::FigMesh& Source = PartMesh(P);
			const int NoFootprint = P.part.rfind("crown", 0) == 0 || P.part.rfind("empty", 0) == 0 ? 1 : P.part.rfind("base", 0) == 0 ? 2 : 0;
			// 1: no movement footprint; 2: a "BASE*" floor, kept apart so that only it takes the ground marks
			// (CL-529: ground_mark_projection.gd projects them on the floor triangles, not on the walls beside).
			FMerged& Into = Merged[{Material, int(FMath::FloorToInt(P.position.x / Cell)), int(FMath::FloorToInt(P.position.y / Cell)), NoFootprint}];
			const std::string& ObjectName = P.object >= 0 ? Data->Mob.objects[size_t(P.object)].name : std::string();
			const float Stiff = ObjectName.size() >= 6 && FCString::Strnicmp(UTF8_TO_TCHAR(ObjectName.c_str()), TEXT("cactus"), 6) == 0 ? 1.0f : 0.0f;
			const ei::scenery::Bounds Box=ei::scenery::bounds(Source);  // append's
			const int32 PartIndex=RegisterSceneryPart(P,Material,bSways,Stiff,Box);
			Into.Parts.push_back(PartIndex);
			const int FadeId = Data->Scenery.Objects[Data->Scenery.Parts[size_t(PartIndex)].Nid].FadeId;
			const ei::FigMesh* Shown = &Source;
			if (BasinMaterial && ei::water::basinWater(P.templ, P.texture))
			{
				auto Split = BasinSplits.find(&Source);
				if (Split == BasinSplits.end())
				{
					Split = BasinSplits.emplace(&Source, ei::water::splitBasin(Source)).first;
				}
				if (!Split->second.water.indices.empty())
				{
					Data->Scenery.Parts[size_t(PartIndex)].Basin = 1;
					Shown = &Split->second.stone;
					const int32 WaterIndex = RegisterSceneryPart(P, BasinMaterial, false, 0.0f, ei::scenery::bounds(Split->second.water));
					Data->Scenery.Parts[size_t(WaterIndex)].Basin = 2;
					FMerged& Pool = Merged[{BasinMaterial, int(FMath::FloorToInt(P.position.x / Cell)), int(FMath::FloorToInt(P.position.y / Cell)), 1}];
					Pool.Parts.push_back(WaterIndex);
					Pool.Pending.push_back({&Split->second.water, &P, false, 0.0f, FadeId});
					if (++BasinParts == 1)
					{
						// Where a check can look at it (EI metres).
						Stats.Add(TEXT("basin_first_x"), P.objectPosition.x);
						Stats.Add(TEXT("basin_first_y"), P.objectPosition.y);
					}
				}
			}
			Into.Pending.push_back({Shown, &P, bSways, Stiff, FadeId});
			if (Grown && !Grown->Leaves.positions.empty())
			{
				FLeafGroup& Leaves = LeafMerged[{Material, int(FMath::FloorToInt(P.position.x / Cell)), int(FMath::FloorToInt(P.position.y / Cell))}];
				Leaves.Parts.push_back(PartIndex);
				Leaves.Pending.push_back({&Grown->Leaves, &P, true, Stiff, FadeId});
				LeavesPlaced += int32(Grown->Leaves.positions.size() / ei::leaves::VerticesPerLeaf);
			}
			const ei::Vec3 Lo=Box.low,Hi=Box.high;
			ContactParts += bGroundContact ? 1 : 0;
			SwayingParts += bSways;
			// Habitats.refresh: effect templates (ef*) leave no box.
			if (!Source.positions.empty() && !(P.templ.size() >= 2 && (P.templ[0] | 32) == 'e' && (P.templ[1] | 32) == 'f'))
			{
				AmbientScenery.addBox(SceneryKey,P.position, P.rotation, Lo, Hi);
			}
			if (bSways && ei::ambient::broadleaf(P.templ) && P.object >= 0 && LeafyObjects.insert(P.object).second)
			{
				AmbientScenery.addTree(SceneryKey,{P.objectPosition.x, P.objectPosition.y});
			}
			MeshMs += Ms(B0);
			++PlacedParts;
			continue;
		}
		char Key[96];
		std::snprintf(Key, sizeof Key, "%.6g|%.6g|%.6g", P.complexion.x, P.complexion.y, P.complexion.z);
		UStaticMesh*& Mesh = MeshCache[{P.fig, Key}];
		const double M0 = FPlatformTime::Seconds();
		const FString TextureName = UTF8_TO_TCHAR(P.texture.c_str());
		UMaterialInstanceDynamic* Material = FigureMaterial(TextureName);
		TextureMs += Ms(M0);
		if (!Mesh)
		{
			const double B0 = FPlatformTime::Seconds();
			ei::FigMesh Built = ei::fig::build(*P.fig, P.complexion, EIRenderLighting::FigureZeroNormal(!P.isUnit && P.templ.rfind("nafl", 0) == 0));
			if (!P.isUnit)
			{
				AlignedNormals += ei::gfx::alignNormals(Built.positions, Built.normals, Built.indices);
			}
			EIUnreal::FMeshInput In;
			// MeshCache is keyed by geometry, not material. A later instance may use relief.
			In.bUVTangents = !P.isUnit && ObjectReliefEnabled();
			In.Positions = &Built.positions;
			In.Normals = &Built.normals;
			In.UV = &Built.uv;
			In.Indices = &Built.indices;
			Mesh = EIUnreal::BuildMesh(this, In, Material);
			if (Mesh)
			{
				Meshes.Add(Mesh);
			}
			MeshMs += Ms(B0);
		}
		if (!Mesh)
		{
			continue;
		}
		const TPair<UStaticMesh*, UMaterialInstanceDynamic*> GroupKey(Mesh, Material);
		const FTransform Rest(EIUnreal::Rot(P.rotation), EIUnreal::PosD(P.position));
		if (P.isUnit && P.unit >= 0)
		{
			UnitGroupTransforms.FindOrAdd(GroupKey).Add(Rest);
			UnitGroupLinks.FindOrAdd(GroupKey).Add({P.unit, P.link});
		}
		else
		{
			Groups.FindOrAdd(GroupKey).Add(Rest);
			SceneryGroupParts.FindOrAdd(GroupKey).Add(RegisterSceneryPart(P,Material,false,0,ei::scenery::bounds(PartMesh(P))));
		}
		++PlacedParts;
	}
	Stats.Add(TEXT("basin_water_parts"), BasinParts);
	{
		const double AppendStart = FPlatformTime::Seconds();
		std::vector<std::pair<ei::scenery::Geometry*, std::vector<FPendingAppend>*>> ToAppend;
		ToAppend.reserve(Merged.size() + LeafMerged.size());
		for (auto& Entry : Merged)
		{
			ToAppend.push_back({&Entry.second, &Entry.second.Pending});
		}
		for (auto& Entry : LeafMerged)
		{
			ToAppend.push_back({&Entry.second, &Entry.second.Pending});
		}
		const bool bContact = bGroundContact;
		ParallelFor(int32(ToAppend.size()), [&ToAppend, bContact](int32 I)
		{
			ei::scenery::Geometry& Into = *ToAppend[size_t(I)].first;
			std::vector<FPendingAppend>& Pending = *ToAppend[size_t(I)].second;
			size_t Vertices = 0, Indices = 0, Swaying = 0;
			for (const FPendingAppend& A : Pending)
			{
				Vertices += A.Source->positions.size();
				Indices += A.Source->indices.size();
				Swaying += A.bSways ? A.Source->positions.size() : 0;
			}
			Into.Mesh.positions.reserve(Vertices);
			Into.Mesh.normals.reserve(Vertices);
			Into.Mesh.uv.reserve(Vertices);
			Into.Mesh.indices.reserve(Indices);
			Into.Contact.reserve(Vertices);
			Into.Object.reserve(Vertices);
			Into.Root.reserve(Swaying);
			Into.Height.reserve(Swaying);
			for (const FPendingAppend& A : Pending)
			{
				ei::scenery::append(Into, *A.Source, *A.Part, A.bSways, A.Stiff, bContact);
				ei::scenery::markObject(Into, A.FadeId);
			}
			std::vector<FPendingAppend>().swap(Pending);
		});
		Stats.Add(TEXT("scenery_append_ms"), Ms(AppendStart));
	}
	Stats.Add(TEXT("parts_place_ms"), Ms(PlaceStart));
	const double C0 = FPlatformTime::Seconds();
	const EIUnreal::FMeshBuildTimes TerrainTimes = EIUnreal::MeshBuildTimes();
	EIUnreal::MeshBuildTimes() = {};
	int32 NoFootprintMeshes = 0;
	// Their descriptions on the task workers (FillDescription makes no engine objects), then the meshes in order.
	struct FMergedFill
	{
		EIUnreal::FMeshInput In;
		FMeshDescription Desc;  // -EIDescriptionMeshes
		EIUnreal::FRenderFill Fill;
		bool bFilled = false;
		UMaterialInstanceDynamic* Material = nullptr;
		UStaticMesh* Mesh = nullptr;
	};
	std::vector<FMergedFill> MergedFills(Merged.size());
	{
		size_t Index = 0;
		for (auto& [Key, Group] : Merged)
		{
			MergedFills[Index].Material = std::get<0>(Key);
			EIUnreal::FMeshInput& In = MergedFills[Index++].In;
			In.bUVTangents = Data->ReliefMaterials.Contains(std::get<0>(Key));
			In.Positions = &Group.Mesh.positions;
			In.Normals = &Group.Mesh.normals;
			In.UV = &Group.Mesh.uv;
			In.Indices = &Group.Mesh.indices;
			if (!Group.Root.empty())
			{
				In.UV1 = &Group.Root;
				In.UV2 = &Group.Height;
			}
			if (Group.Contact.size() == Group.Mesh.positions.size())
			{
				In.UV3 = &Group.Contact;
			}
			if (Group.Object.size() == Group.Mesh.positions.size())
			{
				In.Colors = &Group.Object;
				In.bColorBytes = true;
			}
		}
		const double FillStart = FPlatformTime::Seconds();
		const bool bDescriptions = EIUnreal::DescriptionMeshes(), bSolid = bCollision;
		ParallelFor(int32(MergedFills.size()), [&MergedFills, bDescriptions, bSolid](int32 I)
		{
			FMergedFill& F = MergedFills[size_t(I)];
			F.bFilled = bDescriptions ? EIUnreal::FillDescription(F.Desc, F.In) : EIUnreal::FillRenderData(F.Fill, F.In, bSolid);
		});
		EIUnreal::MeshBuildTimes().DescriptionMs += Ms(FillStart);
	}
	// The meshes, their collision cooking on the task workers; the components once every cook is done.
	EIUnreal::BeginPhysicsCooks();
	for (FMergedFill& Fill : MergedFills)
	{
		Fill.Mesh = !Fill.bFilled ? nullptr : Fill.Fill.Render ? EIUnreal::BuildMeshFromRenderData(this, MoveTemp(Fill.Fill), Fill.Material, bCollision, &Fill.In)
			: EIUnreal::BuildMeshFromDescription(this, Fill.Desc, Fill.Material, bCollision);
		Fill.Desc = FMeshDescription();
		if (Fill.Mesh)
		{
			Meshes.Add(Fill.Mesh);
		}
	}
	{
		const double WaitStart = FPlatformTime::Seconds();
		EIUnreal::FinishPhysicsCooks();
		Stats.Add(TEXT("merged_cook_wait_ms"), Ms(WaitStart));
		int32 Cooked = 0;
		for (const FMergedFill& Fill : MergedFills)
		{
			Cooked += bCollision && EIUnreal::HasCookedTriangles(Fill.Mesh) ? 1 : 0;
		}
		Stats.Add(TEXT("merged_cooked_meshes"), double(Cooked));
		Stats.Add(TEXT("merged_cook_failures"), double(EIUnreal::MeshBuildTimes().CookFailures));
	}
	size_t MergedIndex = 0;
	for (auto& [Key, Group] : Merged)
	{
		UMaterialInstanceDynamic* Material = std::get<0>(Key);
		UStaticMesh* Mesh = MergedFills[MergedIndex++].Mesh;
		if (!Mesh)
		{
			continue;
		}
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
		C->SetMobility(EComponentMobility::Static);
		C->SetStaticMesh(Mesh);
		C->bReceivesDecals = std::get<3>(Key) == 2;  // ground marks lie on the terrain and the floors (CL-529)
		if (bCollision)
		{
			C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			if (std::get<3>(Key) == 1)
			{
				C->SetCanEverAffectNavigation(false);
				C->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
				++NoFootprintMeshes;
				SightPass.Add(C);
			}
		}
		else
		{
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
		C->SetupAttachment(RootComponent);
		C->RegisterComponent();
		AddInstanceComponent(C);
		const int32 ChunkIndex=int32(Data->Scenery.Chunks.size());
		Data->Scenery.Chunks.push_back({Group.Parts,Material,std::get<3>(Key)==1,C});
		for(int32 PartIndex:Group.Parts){auto& Object=Data->Scenery.Objects[Data->Scenery.Parts[size_t(PartIndex)].Nid];if(std::find(Object.Chunks.begin(),Object.Chunks.end(),ChunkIndex)==Object.Chunks.end())Object.Chunks.push_back(ChunkIndex);}
	}
	Stats.Add(TEXT("merged_build_ms"), Ms(C0));
	Stats.Add(TEXT("merged_description_ms"), EIUnreal::MeshBuildTimes().DescriptionMs);
	Stats.Add(TEXT("merged_static_ms"), EIUnreal::MeshBuildTimes().BuildMs);
	Stats.Add(TEXT("merged_physics_ms"), EIUnreal::MeshBuildTimes().PhysicsMs);
	EIUnreal::MeshBuildTimes() = TerrainTimes;
	const double L0 = FPlatformTime::Seconds();
	std::vector<FEILeafRender> LeafRenders(LeafMerged.size());
	{
		std::vector<const FLeafGroup*> LeafGroups;
		LeafGroups.reserve(LeafMerged.size());
		for (const auto& [Key, Group] : LeafMerged)
		{
			LeafGroups.push_back(&Group);
		}
		ParallelFor(int32(LeafGroups.size()), [&](int32 I) { LeafRenders[size_t(I)] = FillLeafRender(*LeafGroups[size_t(I)]); });
		Stats.Add(TEXT("leaf_mesh_fill_ms"), Ms(L0));
		if (FParse::Param(FCommandLine::Get(), TEXT("EICheckRenderFill")))
		{
			int32 Checked = 0, Mismatches = 0;
			for (size_t I = 0; I < LeafGroups.size(); ++I)
			{
				++Checked;
				if (!SameLeafRender(LeafRenders[I], FillLeafRenderBuilt(*LeafGroups[I])))
				{
					++Mismatches;
					UE_LOG(LogEIMap, Warning, TEXT("EI leaf fill %d differs from the build vertex Init"), int32(I));
				}
			}
			Stats.Add(TEXT("leaf_fill_checked"), double(Checked));
			Stats.Add(TEXT("leaf_fill_mismatches"), double(Mismatches));
		}
	}
	size_t LeafIndex = 0;
	for (auto& [Key, Group] : LeafMerged)
	{
		UStaticMesh* Mesh = FinishLeafMesh(this, MoveTemp(LeafRenders[LeafIndex++]), std::get<0>(Key));
		if (!Mesh)
		{
			continue;
		}
		Meshes.Add(Mesh);
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
		C->SetMobility(EComponentMobility::Static);
		C->SetStaticMesh(Mesh);
		C->bReceivesDecals = false;
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCanEverAffectNavigation(false);
		C->SetupAttachment(RootComponent);
		C->RegisterComponent();
		AddInstanceComponent(C);
		// A chunk of its own: it fades with its trees (cam_see_through) and is grown again without a tree that goes.
		const int32 ChunkIndex = int32(Data->Scenery.Chunks.size());
		FEISceneryChunk Chunk{Group.Parts, std::get<0>(Key), true, C};
		Chunk.bLeaves = true;
		Data->Scenery.Chunks.push_back(std::move(Chunk));
		for (int32 PartIndex : Group.Parts)
		{
			FEISceneryObject& Object = Data->Scenery.Objects[Data->Scenery.Parts[size_t(PartIndex)].Nid];
			if (std::find(Object.Chunks.begin(), Object.Chunks.end(), ChunkIndex) == Object.Chunks.end())
			{
				Object.Chunks.push_back(ChunkIndex);
			}
		}
	}
	Stats.Add(TEXT("leaf_meshes"), double(LeafMerged.size()));
	Stats.Add(TEXT("leaf_meshes_ms"), Ms(L0));
	for (auto& [Key, Transforms] : Groups)
	{
		UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(this);
		C->SetMobility(EComponentMobility::Static);
		C->SetStaticMesh(Key.Key);
		C->SetMaterial(0, Key.Value);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetupAttachment(RootComponent);
		C->RegisterComponent();
		const auto Ids=C->AddInstancesById(Transforms,true,true);
		const auto& Links=SceneryGroupParts.FindChecked(Key);
		for(int32 I=0;I<Ids.Num();++I){auto& Part=Data->Scenery.Parts[size_t(Links[I])];Part.InitialInstances=C;Part.InitialId=Ids[I];}
		AddInstanceComponent(C);
	}
	const bool bAnimate = !FParse::Param(FCommandLine::Get(), TEXT("EIFreeze"));
	// Units start on idle frame 0, which is also where frozen units stay (the
	// remake benchmark's frozen units keep their spawn pose).
	TArray<TArray<FTransform>> Spawn;
	UnitPoses(0.0f, Spawn);
	for (auto& [Key, Transforms] : UnitGroupTransforms)
	{
		const TArray<TPair<int32, int32>>& GroupLinks = UnitGroupLinks[Key];
		for (int32 I = 0; I < Transforms.Num(); ++I)
		{
			Transforms[I] = Spawn[GroupLinks[I].Key][GroupLinks[I].Value];
		}
		UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(this);
		C->SetMobility(bAnimate ? EComponentMobility::Movable : EComponentMobility::Static);
		C->SetStaticMesh(Key.Key);
		C->SetMaterial(0, Key.Value);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetupAttachment(RootComponent);
		C->RegisterComponent();
		C->AddInstances(Transforms, false, true);
		AddInstanceComponent(C);
		const int32 Group = UnitGroups.Add(C);
		const TArray<TPair<int32, int32>>& Links = UnitGroupLinks[Key];
		for (int32 I = 0; I < Links.Num(); ++I)
		{
			UnitInstances.Add({Group, I, Links[I].Key, Links[I].Value});
		}
	}
	Stats.Add(TEXT("units"), double(Data->Units.size()));
	Stats.Add(TEXT("unit_instances"), UnitInstances.Num());
	Stats.Add(TEXT("unit_groups"), UnitGroups.Num());
	Stats.Add(TEXT("units_animated"), bAnimate && UnitInstances.Num() > 0 ? 1.0 : 0.0);
	// A campaign world always ticks: its land follows the hour's raster light.
	if ((bAnimate && UnitInstances.Num() > 0) || (bVertexWaves && WaterMaterial) || !bArenaCoordinates)
	{
		SetActorTickEnabled(true);  // the units' idle cycle, the wave clock
	}
	for (const ei::PlacedUnit& U : Data->Units)
	{
		UE_LOG(LogEIMap, Log, TEXT("EI unit %s at %.2f %.2f"), UTF8_TO_TCHAR(U.templ.c_str()), U.origin.x, U.origin.y);
	}
	Stats.Add(TEXT("figure_mesh_ms"), MeshMs);
	Stats.Add(TEXT("figure_texture_ms"), TextureMs);
	Stats.Add(TEXT("instance_components_ms"), Ms(C0));
	Stats.Add(TEXT("objects_build_ms"), Ms(T));
	Stats.Add(TEXT("mob_objects"), double(Data->Mob.objects.size()));
	Stats.Add(TEXT("placed_parts"), PlacedParts);
	Stats.Add(TEXT("instance_groups"), Groups.Num());
	Stats.Add(TEXT("merged_meshes"), double(Merged.size()));
	Stats.Add(TEXT("contact_parts"), double(ContactParts));
	// gfx_weather_surfaces rain cover (surface_weather.gd rasterize_cover):
	// the highest solid scenery triangle per 1 m cell keeps the ground under
	// roofs and bridges dry (RainCover, read with TerrainCellSize).
	{
		const double CoverStart = FPlatformTime::Seconds();
		const int32 CW = Terrain.sectorsX * 32, CH = Terrain.sectorsY * 32;
		std::vector<float> Cover(size_t(FMath::Max(CW, 0)) * size_t(FMath::Max(CH, 0)), ei::surface::Uncovered);
		Data->Scenery.Cover.reset(Cover.size());
		const auto GroundAt = [&Terrain](float X, float Y) { return Terrain.heightAt(X, Y); };
		int32 CoverParts = 0;
		for (const ei::PlacedPart& P : Parts)
		{
			if (P.isUnit || !P.fig || P.object < 0
				|| !ei::surface::coverCandidate(Data->Mob.objects[size_t(P.object)].kind, Data->Mob.objects[size_t(P.object)].templ))
			{
				continue;
			}
			const ei::FigMesh& Source = PartMesh(P);
			auto At = [&](uint32_t I)
			{
				const ei::Vec3 R = ei::rotate(P.rotation, Source.positions[I]);
				return ei::Vec3{R.x + P.position.x, R.y + P.position.y, R.z + P.position.z};
			};
			for (size_t I = 0; I + 2 < Source.indices.size(); I += 3)
			{
				ei::surface::rasterizeCoverSamples(At(Source.indices[I]), At(Source.indices[I + 1]), At(Source.indices[I + 2]), CW, CH, GroundAt,
					[&](size_t CellIndex,float H){Cover[CellIndex]=FMath::Max(Cover[CellIndex],H);Data->Scenery.Cover.put(Data->Scenery.RecordKeys[size_t(P.object)],CellIndex,H);});
			}
			++CoverParts;
		}
		int32 Covered = 0;
		std::vector<float> Texels(Cover.size() * 4, 0.0f);
		for (size_t I = 0; I < Cover.size(); ++I)
		{
			Texels[I * 4] = Cover[I];
			Covered += Cover[I] > ei::surface::Uncovered;
		}
		UTexture2D* X = Cover.empty() || !TerrainMaterial ? nullptr : UTexture2D::CreateTransient(CW, CH, PF_A32B32G32R32F);
		if (X && TerrainMaterial)
		{
			X->SRGB = false;
			X->NeverStream = true;
			X->Filter = TF_Nearest;
			X->CompressionSettings = TC_HDR;
			FTexture2DMipMap& Mip = X->GetPlatformData()->Mips[0];
			FMemory::Memcpy(Mip.BulkData.Lock(LOCK_READ_WRITE), Texels.data(), Texels.size() * sizeof(float));
			Mip.BulkData.Unlock();
			X->UpdateResource();
			Textures.Add(X);
			TerrainMaterial->SetTextureParameterValue(TEXT("RainCover"), X);
			SceneryCoverTexture=X;
		}
		CoverHeights = Cover;
		CoverWidth = CW;
		Data->Scenery.Cover.clearDirty();
		Stats.Add(TEXT("rain_cover_parts"), CoverParts);
		Stats.Add(TEXT("rain_cover_cells"), Covered);
		Stats.Add(TEXT("rain_cover_ms"), Ms(CoverStart));
	}
	Stats.Add(TEXT("swaying_parts"), SwayingParts);
	Stats.Add(TEXT("ambient_boxes"), double(AmbientScenery.boxes()));
	Stats.Add(TEXT("ambient_trees"), double(AmbientScenery.trees()));
	Stats.Add(TEXT("aligned_normals"), AlignedNormals);
	Stats.Add(TEXT("leaf_models"), LeafModels);
	Stats.Add(TEXT("leaves_placed"), LeavesPlaced);
	Stats.Add(TEXT("leaves_grown"), double(LeavesGrown));
	Stats.Add(TEXT("leaf_keep"), LeafRules.Keep);
	Stats.Add(TEXT("merged_meshes_without_footprint"), double(NoFootprintMeshes));
	Stats.Add(TEXT("unique_meshes"), double(MeshCache.size() + BuiltParts.size()));
	Stats.Add(TEXT("textures"), FigureMaterials.Num());
	Stats.Add(TEXT("shared_texture_builds"), SharedTextureUses);
	Stats.Add(TEXT("kept_map_builds"), double(KeptMapUses));
	Stats.Add(TEXT("missing_models"), Missing);

	const double LeverStart = FPlatformTime::Seconds();
	SpawnLevers();
	PreparedImages.Empty();  // atlases no material asked for (kept until the levers took theirs, LDP-0fe597d)
	Stats.Add(TEXT("levers"), Levers.Num());
	// LDP-0fe597d: the levers' own time (their textures came from the scenery's batch above).
	Stats.Add(TEXT("levers_ms"), Ms(LeverStart));
	UE_LOG(LogEIMap, Log, TEXT("EI map %s levers %d (%.2f ms), objects decoded in %.1f ms, figure images %.1f ms"), *MapName,
		Levers.Num(), Stats.FindRef(TEXT("levers_ms")), Stats.FindRef(TEXT("objects_decode_ms")), Stats.FindRef(TEXT("figure_images_ms")));
	// World._register_object: the magic traps, their masks from the diplomacy as loaded.
	if (UEITrapSubsystem* Traps = UEITrapSubsystem::Get(this))
	{
		Traps->AddFromMob(Data->Mob, *Data->Terrain, &Data->TrapDiplomacy);
		Stats.Add(TEXT("magic_traps"), Traps->Count());
	}

	// Lights: authored LIGHT records (absolute positions) and torch fires.
	int32 Lights = 0;
	auto AddLight = [&](const ei::Vec3& At, const FLinearColor& Color, float RadiusM, bool bOriginal)
	{
		++Lights;
		return AddPointLight(FVector(At.x, At.y, At.z), Color, RadiusM, bLightShadows, bOriginal);
	};
	for (const ei::MobLight& L : Data->Mob.lights)
	{
		const FLinearColor Colour = EIUnreal::Col(L.color);
		UPointLightComponent* Added = AddLight(L.position, Colour, L.radius, true);
		const float HeightM = Data->Terrain ? L.position.z - Data->Terrain->heightAt(L.position.x, L.position.y) : 2.0f;
		MapLights.Add({Added, Added ? Added->Intensity : 0.0f, {Colour.R, Colour.G, Colour.B}, L.radius, FMath::Max(HeightM, 0.5f)});
	}
	for (const ei::MobObject& O : Data->Mob.objects)
	{
		if (O.kind == "TORCH" && !bNoTorches)
		{
			++Lights;
			AddTorchLight(O);
		}
	}
	Stats.Add(TEXT("lights"), Lights);
	// gfx_lava_light: the exposed lava cells (local_lighting.gd _exposed_lava).
	if (!Terrain.water.empty() && !Terrain.liquidGround.empty())
	{
		Lava.width = int(Terrain.sectorsX) * ei::lights::Sector;
		Lava.height = int(Terrain.sectorsY) * ei::lights::Sector;
		Lava.liquidGround = Terrain.liquidGround;
		Lava.water = Terrain.water;
		const TSharedPtr<FEIMapData> Keep = Data;
		Lava.heightAt = [Keep](float X, float Y) { return Keep->Terrain->heightAt(X, Y); };
		for (int32 Y = 0; Y < Lava.height; ++Y)
		{
			for (int32 X = 0; X < Lava.width; ++X)
			{
				const bool bExposed = ei::lights::exposedLava(Lava, X, Y);
				if (bExposed && LavaCells == 0)
				{
					// The first exposed cell (EI metres), where a smoke can stand by the lava (-EIStart=x,y).
					Stats.Add(TEXT("lava_first_x"), X + 0.5);
					Stats.Add(TEXT("lava_first_y"), Y + 0.5);
				}
				LavaCells += bExposed ? 1 : 0;
			}
		}
	}
	Stats.Add(TEXT("lava_cells"), LavaCells);
	Stats.Add(TEXT("load_total_ms"), Ms(Start));
	if (Loading) Loading->Step(4);
	UE_LOG(LogEIMap, Display, TEXT("Loaded %s: %d sectors, %d parts in %d instance groups, %d meshes, %d lights in %.1f ms"),
		*MapName, int32(Terrain.sectors.size()), PlacedParts, Groups.Num(), Meshes.Num(), Lights, Stats[TEXT("load_total_ms")]);
	// CL-574: an Autochess courtyard always writes its phases into the log (Log verbosity: a player's report carries
	// them), so a slow courtyard on a player's PC shows which step took the time; the switches print them at Display.
	const bool bTimingSwitch = (bArenaCoordinates && FParse::Param(FCommandLine::Get(), TEXT("EIArenaMapTimings"))) || FParse::Param(FCommandLine::Get(), TEXT("EIMapTimings"));
	if (bTimingSwitch || bArenaCoordinates)
	{
		FString Times;
		for (const auto& Entry : Stats)
		{
			if (Entry.Key.EndsWith(TEXT("_ms")) || Entry.Key.EndsWith(TEXT("_builds")) || Entry.Key.EndsWith(TEXT("_shared")))
				Times += FString::Printf(TEXT(" %s=%.1f"), *Entry.Key, Entry.Value);
		}
		if (bTimingSwitch) { UE_LOG(LogEIMap, Display, TEXT("Arena map phases:%s"), *Times); }
		else { UE_LOG(LogEIMap, Log, TEXT("Arena map phases:%s"), *Times); }
	}
	if (!KeepKey.IsEmpty())
	{
		static uint64 Clock = 0;
		FEIKeptMap& Entry = KeptMaps().FindOrAdd(KeepKey);
		Entry.Atlas = Data->PreparedAtlas;
		Entry.Figures = Data->SharedFigureTextures;
		Entry.Keep.Reset();
		for (UTexture2D* KeptTexture : Textures) if (KeptTexture) Entry.Keep.Emplace(KeptTexture);  // with the repeating patterns TerrainPattern finds
		Entry.Used = ++Clock;
		// The latest islands and the latest zone, each kind on its own.
		const bool bMenu = KeptMenuKey(KeepKey);
		const auto Count = [bMenu] { int32 N = 0; for (const auto& Pair : KeptMaps()) N += KeptMenuKey(Pair.Key) == bMenu ? 1 : 0; return N; };
		while (Count() > (bMenu ? KeptMenuMaps : KeptZoneMaps))
		{
			FString Oldest;
			uint64 Least = TNumericLimits<uint64>::Max();
			for (const auto& Pair : KeptMaps())
				if (KeptMenuKey(Pair.Key) == bMenu && Pair.Value.Used < Least) {Least = Pair.Value.Used;Oldest = Pair.Key;}
			KeptMaps().Remove(Oldest);
		}
	}
	return true;
}

float AEIMapActor::CoverAt(float X, float Y) const
{
	if (bArenaCoordinates) { const auto Local = TerrainLocalEI(X,Y); X = float(Local.X); Y = float(Local.Y); }
	const int32 CX = FMath::FloorToInt(X), CY = FMath::FloorToInt(Y);
	if (CoverWidth <= 0 || CX < 0 || CY < 0 || CX >= CoverWidth || size_t(CY) * size_t(CoverWidth) + size_t(CX) >= CoverHeights.size())
	{
		return -INFINITY;
	}
	const float H = CoverHeights[size_t(CY) * size_t(CoverWidth) + size_t(CX)];
	return H > ei::surface::Uncovered ? H : -INFINITY;
}

float AEIMapActor::WaterLevelAtEI(float X, float Y) const
{
	if (bArenaCoordinates) { const auto Local = TerrainLocalEI(X,Y); X = float(Local.X); Y = float(Local.Y); }
	if (!Data || !Data->Terrain || Data->Terrain->water.empty())
	{
		return -INFINITY;
	}
	const ei::Terrain& T = *Data->Terrain;
	const int32 W = T.sectorsX * ei::Terrain::SECTOR, H = T.sectorsY * ei::Terrain::SECTOR;
	const int32 CX = FMath::FloorToInt32(X), CY = FMath::FloorToInt32(Y);
	return CX >= 0 && CY >= 0 && CX < W && CY < H ? T.water[size_t(CY) * W + CX] : -INFINITY;
}

void AEIMapActor::SetWaterOffset(int32 Mat, float Offset, bool bMoving)
{
	if (!Data || !Data->Terrain)
	{
		return;
	}
	ei::Terrain& T = *Data->Terrain;
	++WaterOffsetCalls;
	// AUD-4453371: a level that does not change does nothing, as terrain.gd set_water_offset (an unset material is
	// at 0). A guest applies every material of the host's state when one moves, and a restore applies them all; each
	// of those re-uploaded the ground cells and rebuilt the current, the caustic bed and the navigation.
	if (FMath::Abs(WaterOffset(Mat) - Offset) < 1e-6f)
	{
		return;
	}
	if (WaterBase.empty())
	{
		WaterBase = T.water;
	}
	auto It = WaterCellsOf.find(Mat);
	if (It == WaterCellsOf.end())
	{
		It = WaterCellsOf.emplace(Mat, ei::water::levelCells(T, Mat)).first;
	}
	WaterOffsets.Add(Mat, Offset);
	// The material's water parts ride at the offset (made movable on their first move).
	for (const TWeakObjectPtr<UStaticMeshComponent>& W : WaterParts.FindRef(Mat))
	{
		if (UStaticMeshComponent* C = W.Get())
		{
			if (C->Mobility != EComponentMobility::Movable)
			{
				C->SetMobility(EComponentMobility::Movable);
			}
			C->SetRelativeLocation(FVector(0.0f, 0.0f, Offset * 100.0f));
			++WaterPartsMoved;
		}
	}
	// terrain.gd: water[i] = water_base[i] + offset; the land's liquid heights (TerrainCells R).
	ei::water::applyLevel(T, WaterBase, It->second, Offset);
	// terrain.gd details.water_changed(animated): the grass workers get the new levels as a snapshot of their own.
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<AEIGrass> Grass(World); Grass; ++Grass) Grass->WaterChanged(this, bMoving);
	}
	if (GroundCells && GroundCells->GetPlatformData() && !GroundCells->GetPlatformData()->Mips.IsEmpty())
	{
		FTexture2DMipMap& Mip = GroundCells->GetPlatformData()->Mips[0];
		if (float* Texels = static_cast<float*>(Mip.BulkData.Lock(LOCK_READ_WRITE)))
		{
			for (const int I : It->second)
			{
				const float Level = size_t(I) < T.water.size() ? T.water[size_t(I)] : -INFINITY;
				Texels[size_t(I) * 4] = std::isfinite(Level) ? Level : -10000.0f;
			}
		}
		Mip.BulkData.Unlock();
		GroundCells->UpdateResource();
	}
	// AUD-137e25d: waterfalls.gd request_refresh hides the stale lips while the levels change; the falls are built
	// again at the final levels (FlushWaterRebuild -> AEIWaterfalls::Refresh).
	if (bMoving)
		if (UWorld* World = GetWorld())
			for (TActorIterator<AEIWaterfalls> Falls(World); Falls; ++Falls) Falls->SetActorHiddenInGame(true);
	bWaterRebuildPending |= !bMoving;
	bWaterFxDirty = true;
}

void AEIMapActor::UploadFlow()
{
	UTexture2D* F = FlowTexture.Get();
	const size_t N = size_t(FlowGrid.width) * FlowGrid.height;
	if (!F || FlowValues.size() != N * 4)
	{
		return;
	}
	FTexture2DMipMap& Mip = F->GetPlatformData()->Mips[0];
	FFloat16Color* Out = static_cast<FFloat16Color*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
	RunningVertices = 0;
	for (size_t I = 0; I < N; ++I)
	{
		const float* V = &FlowValues[I * 4];
		Out[I] = FFloat16Color(FLinearColor(V[0], V[1], V[2], V[3]));
		RunningVertices += V[3] > 0.5f && FMath::Sqrt(V[0] * V[0] + V[1] * V[1]) > 0.015f ? 1 : 0;
	}
	Mip.BulkData.Unlock();
	F->UpdateResource();
}

void AEIMapActor::RefreshWaterFx()
{
	if (!bWaterFxDirty)
	{
		return;
	}
	bWaterFxDirty = false;
	const std::vector<float> Levels = MaterialLevels(WaterOffsets);
	// _refresh_water_current: the current from the final levels (the wave
	// field's domain reads FlowValues too).
	if (FlowTexture)
	{
		const double Start = FPlatformTime::Seconds();
		FlowValues = ei::water::buildCurrent(FlowGrid, Levels);
		UploadFlow();
		FlowBuildMs = float((FPlatformTime::Seconds() - Start) * 1000.0);
		++FlowBuilds;
	}
	// The caustic bed: the shader reads the texels' surface and ceiling, so
	// the levels go into them (the level[] offset of water_caustics.gd bed_value).
	if (UTexture2D* B = CausticBedTexture.Get(); B && CausticBedBase.width > 0)
	{
		CausticBedShown.texels = ei::water::levelledBed(CausticBedBase, Levels);
		FTexture2DMipMap& Mip = B->GetPlatformData()->Mips[0];
		float* Out = static_cast<float*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
		FMemory::Memcpy(Out, CausticBedShown.texels.data(), CausticBedShown.texels.size() * sizeof(float) * 4);
		Mip.BulkData.Unlock();
		B->UpdateResource();
		++CausticBedUploads;
	}
}

FVector2D AEIMapActor::CausticBedAt(float X, float Y, float Z) const
{
	if (bArenaCoordinates) { const auto Local = TerrainLocalEI(X,Y); X = float(Local.X); Y = float(Local.Y); Z -= float(GetActorLocation().Z / 100); }
	const ei::Vec2 V = ei::water::terrainBed(CausticBedShown, std::vector<float>(ei::water::Materials, 0.0f), {X, Y, Z});
	return FVector2D(V.x, V.y);
}

FVector2D AEIMapActor::FlowAt(float X, float Y) const
{
	if (bArenaCoordinates) { const auto Local = TerrainLocalEI(X,Y); X = float(Local.X); Y = float(Local.Y); }
	const int32 VX = FMath::RoundToInt(X), VY = FMath::RoundToInt(Y);
	if (VX < 0 || VY < 0 || VX >= FlowGrid.width || VY >= FlowGrid.height || FlowValues.size() != size_t(FlowGrid.width) * FlowGrid.height * 4)
	{
		return FVector2D::ZeroVector;
	}
	const size_t I = (size_t(VY) * FlowGrid.width + VX) * 4;
	return FVector2D(FlowValues[I], FlowValues[I + 1]);
}

void AEIMapActor::FlushWaterRebuild()
{
	RefreshWaterFx();  // every tick a level moved
	if (!bWaterRebuildPending)
	{
		return;
	}
	bWaterRebuildPending = false;
	RebuildNavigation();
	// The waterfalls follow the new levels (terrain.gd: _waterfalls.request_refresh).
	for (TActorIterator<AEIWaterfalls> Falls(GetWorld()); Falls; ++Falls)
	{
		Falls->Refresh();
	}
	// So does the water mist (weather_mist.gd's water_offsets signature).
	for (TActorIterator<AEIWaterMist> Mist(GetWorld()); Mist; ++Mist)
	{
		Mist->Refresh();
	}
	// And the ambient residents and particles (ambient_habitats.gd's, AUD-c55f68f).
	for (TActorIterator<AEIAmbientLife> Life(GetWorld()); Life; ++Life)
	{
		Life->RefreshWater();
	}
	// And the mirror's plane (water_reflection.gd's level invalidation, AUD-4315231).
	if (AEIWaterMirror* Mirror = WaterMirror.Get())
	{
		Mirror->LevelsChanged();
	}
}

void AEIMapActor::RebuildNavigation()
{
	for (const TWeakObjectPtr<UBoxComponent>& B : NavBoxes)
	{
		if (UBoxComponent* Box = B.Get())
		{
			RemoveInstanceComponent(Box);
			Box->DestroyComponent();
		}
	}
	NavBoxes.Reset();
	BuildWaterNavigation();
	BuildGroundNavigation();
	++WaterNavRebuilds;
}

#include "EIMapScenery.inl"
#include "EIMapSeeThrough.inl"

// reload_textures (CL-204): the kept main-menu islands hold their terrain atlas and figure textures.
void EIMapClearKeptMaps() { KeptMaps().Reset(); }
