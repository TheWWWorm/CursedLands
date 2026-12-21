#include "EIGameMode.h"
#include "EIServerLaunch.h"
#include "EIGroundMarks.h"
#include "EIWorldPresentation.h"
#include "EIGraphicsSettings.h"
#include "EIAuthoritySubsystem.h"
#include "EIWaterfalls.h"
#include "EIParticles.h"
#include "EngineUtils.h"
#include "EIGrass.h"
#include "EIWaterMist.h"
#include "EIAmbientLife.h"
#include "EIRainSnow.h"
#include "EISandStorm.h"
#include "EITornadoes.h"
#include "EIQuestLights.h"
#include "EIHeroLights.h"
#include "EIOrderMarks.h"
#include "EIDaylightSubsystem.h"
#include "EIWindSubsystem.h"
#include "EIRulesProfiles.h"
#include "EIRenderLighting.h"
#include "EIDlss.h"
#include "EIDisplayTransform.h"
#include "EIFormats_gfx.h"
#include "EIRayShadows.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "EIBenchmark.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/GameViewportClient.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogEIGame, Log, All);

AEIGameMode::AEIGameMode()
{
	DefaultPawnClass = ADefaultPawn::StaticClass();
}

void AEIGameMode::SpawnEnvironment()
{
	EISpawnEnvironment(GetWorld(), RenderMode == TEXT("raster"));
}

// The play view's manual exposure (EV over the physical camera's).
constexpr float ExposureBiasEV = EIDisplayTransform::CalibrationBiasEV;

float EIFullLight()
{
	// ei::gfx::sunIlluminance: the original's fully lit face shows its texture
	// colour (albedo x 1) under the manual exposure (the engine's physical
	// camera defaults; shutter stored as 1/x).
	static const float Lux = []
	{
		const FPostProcessSettings Camera;
		return ei::gfx::sunIlluminance(ExposureBiasEV, ei::gfx::cameraEV100(Camera.DepthOfFieldFstop, Camera.CameraShutterSpeed, Camera.CameraISO));
	}();
	return Lux;
}

void EISpawnEnvironment(UWorld* World, bool bRaster)
{
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// Midday sun; the remake's world_time 12 in the comparison runs.
	ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-50.0f, 135.0f, 0.0f), Params);
	if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
	{
		L->SetMobility(EComponentMobility::Movable);
		L->SetIntensity(EIFullLight());
		// The remake's surfaces light by the original model (terrain, water,
		// figures; units specular_disabled): the sun gives no specular
		// highlight, only the water's weak 20/255 glint. Its full highlight
		// blew the moon out to white on calm water. Reflections of the sky
		// (and its sun and moon discs) stay.
		L->SetSpecularScale(0.0f);
		L->SetAtmosphereSunLight(true);
		// Above the unshadowed sun share (EIDaylightSubsystem's SunFill): one
		// light for forward shading, translucency and volumetric fog.
		L->SetForwardShadingPriority(1);
		L->SetDynamicShadowCascades(4);
		L->SetDynamicShadowDistanceMovableLight(ei::gfx::SunShadowDistance * 100.0f);
	}
	World->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator, Params);

	ASkyLight* SkyLight = World->SpawnActor<ASkyLight>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (USkyLightComponent* L = SkyLight->GetLightComponent())
	{
		L->SetMobility(EComponentMobility::Movable);
		// The component is already registered: the setter recreates the render
		// state (a plain bRealTimeCapture write left a one-off black capture,
		// taken before the sky existed, as all of the scene's sky light).
		L->SetRealTimeCapture(true);
		L->SetIntensity(1.0f);
		L->RecaptureSky();
	}
	AExponentialHeightFog* Fog = World->SpawnActor<AExponentialHeightFog>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (UExponentialHeightFogComponent* F = Fog->GetComponent())
	{
		F->SetFogDensity(0.002f);
		F->SetFogHeightFalloff(0.02f);
	}
	APostProcessVolume* Post = World->SpawnActor<APostProcessVolume>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	Post->bUnbound = true;
	Post->Settings.bOverride_AutoExposureMethod = true;
	Post->Settings.AutoExposureMethod = AEM_Manual;
	Post->Settings.bOverride_AutoExposureBias = true;
	// Pitch changes the DOF aperture from f/32 to f/4. In manual physical
	// exposure this also changes brightness by six stops. Preserve the
	// calibrated default lens exposure independently of the focus effect.
	Post->Settings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Post->Settings.AutoExposureApplyPhysicalCameraExposure = false;
	Post->Settings.AutoExposureBias = ExposureBiasEV - ei::gfx::cameraEV100(
		Post->Settings.DepthOfFieldFstop, Post->Settings.CameraShutterSpeed, Post->Settings.CameraISO);
	// Own only this environment volume; settings refreshes also re-evaluate
	// the active renderer after a saved preset, live change or rollback.
	EIDisplayTransform::Initialize(Post);
	// The remake's play view has no vignette or lens flares (the engine's
	// defaults darken the frame's edges by its 0.4 vignette).
	Post->Settings.bOverride_VignetteIntensity = true;
	Post->Settings.VignetteIntensity = 0.0f;
	Post->Settings.bOverride_LensFlareIntensity = true;
	Post->Settings.LensFlareIntensity = 0.0f;
	// The remake's glow blooms only light above its HDR threshold (ei::gfx::BloomThreshold).
	Post->Settings.bOverride_BloomThreshold = true;
	Post->Settings.BloomThreshold = ei::gfx::BloomThreshold;
	// The remake's ambient is a flat colour no geometry occludes (the
	// original's max([ambient], ...)); Lumen occludes the sky light per ray.
	// Its skylight leaking gives blocked rays a share of the sky back at any
	// hit distance (ei::gfx::LumenSkyLeaking; -EISkyLeaking=<0..1>).
	Post->Settings.bOverride_LumenSkylightLeaking = true;
	float SkyLeaking = ei::gfx::LumenSkyLeaking;
	SkyLeaking = UEIDaylightSubsystem::TunedSkyLeaking(SkyLeaking);
	FParse::Value(FCommandLine::Get(), TEXT("EISkyLeaking="), SkyLeaking);
	Post->Settings.LumenSkylightLeaking = FMath::Clamp(SkyLeaking, 0.0f, 1.0f);
	Post->Settings.bOverride_LumenFullSkylightLeakingDistance = true;
	Post->Settings.LumenFullSkylightLeakingDistance = 0.1f;
	// The volume overrides r.DynamicGlobalIlluminationMethod / r.ReflectionMethod,
	// so the raster mode must change it here, not only through console variables.
	Post->Settings.bOverride_DynamicGlobalIlluminationMethod = true;
	Post->Settings.DynamicGlobalIlluminationMethod = bRaster ? EDynamicGlobalIlluminationMethod::None : EDynamicGlobalIlluminationMethod::Lumen;
	Post->Settings.bOverride_ReflectionMethod = true;
	Post->Settings.ReflectionMethod = bRaster ? EReflectionMethod::ScreenSpace : EReflectionMethod::Lumen;
}

static void SetCVar(const TCHAR* Name, int32 Value)
{
	if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
	{
		Var->Set(Value, ECVF_SetByCommandline);
	}
	else
	{
		UE_LOG(LogEIGame, Warning, TEXT("Missing console variable %s"), Name);
	}
}

bool EIPathTracingRequested()
{
	FString Mode;
	return FParse::Value(FCommandLine::Get(), TEXT("EIRender="), Mode) && Mode.Equals(TEXT("pathtracing"), ESearchCase::IgnoreCase);
}

namespace
{
int32 GEIDifficulty = -1;
bool GEINetworkDifficulty = false;
}

void EISetNetworkDifficulty(bool bNetworkGame)
{
	GEINetworkDifficulty = bNetworkGame;
}

void EISetDifficultyLevel(int32 Level)
{
	GEIDifficulty = Level < 0 ? -1 : FMath::Clamp(Level, 0, 1);
}

int32 EIDifficultyLevel()
{
	return GEINetworkDifficulty ? 0 : EICampaignDifficultyLevel();
}

int32 EICampaignDifficultyLevel()
{
 int32 SessionLevel=0;
 if(EIRulesProfiles::Override("difficulty",SessionLevel)){
  FParse::Value(FCommandLine::Get(),TEXT("EIDifficulty="),SessionLevel);return FMath::Clamp(SessionLevel,0,1);
 }
	if (GEIDifficulty >= 0)
	{
		return GEIDifficulty;
	}
	// LocalHost: a session started without the setup's or a save's rules takes
	// GameData.option("difficulty").
	int32 Level = 0;
	if (!FParse::Value(FCommandLine::Get(), TEXT("EIDifficulty="), Level))
	{
		Level = EIOptions::Get("difficulty");
	}
	return FMath::Clamp(Level, 0, 1);
}

bool EIRayTracedSceneRequested()
{
	FString Mode;
	FParse::Value(FCommandLine::Get(), TEXT("EIRender="), Mode);
	return Mode.Equals(TEXT("pathtracing"), ESearchCase::IgnoreCase)
		|| (!Mode.Equals(TEXT("raster"), ESearchCase::IgnoreCase) && !FParse::Param(FCommandLine::Get(), TEXT("EINoRT")));
}

static void ApplyRayTracedScene()
{
	// The grass sway, cover anchors and mound sinking (instanced WPO).
	SetCVar(TEXT("r.RayTracing.Geometry.InstancedStaticMeshes.EvaluateWPO"), 1);
	// Every tuft and cover record: no solid-angle culling of the small instances.
	SetCVar(TEXT("r.RayTracing.Geometry.InstancedStaticMeshes.Culling"), 0);
	// A figure is culled whole (FigureRayTracingGroup), or its parts cast no traced shadow.
	SetCVar(TEXT("r.RayTracing.Culling.UseGroupIds"), 1);
}

void EIApplyRayTracedLighting()
{
	SetCVar(TEXT("r.Lumen.HardwareRayTracing.LightingMode"), 2);
	SetCVar(TEXT("r.Lumen.TranslucencyReflections.FrontLayer.Enable"), 1);
	ApplyRayTracedScene();
	// NvRTX's sampled lighting and DLSS, when asked (inert on the stock engine).
	EIApplySampledLighting();
}

namespace
{
FString GEISampledLighting;
}

const FString& EISampledLightingApplied()
{
	return GEISampledLighting;
}

FString EIApplySampledLighting()
{
	const TCHAR* Cmd = FCommandLine::Get();
	FString Spec, Dlss;
	FParse::Value(Cmd, TEXT("EISampledLighting="), Spec, false);
	FParse::Value(Cmd, TEXT("EIDLSS="), Dlss);
	Spec = Spec.ToLower();
	Dlss = Dlss.ToLower();
	TArray<FString> Out;
	IConsoleManager& Console = IConsoleManager::Get();
	// A path ray that hits a rough surface would otherwise read Lumen's surface
	// cache instead of lighting the hit. The land has no surface cache, so it
	// returned black: nothing was lit by the ground, the shade side of every
	// figure least of all. Inert on the stock engine, which has no such variable.
	if (IConsoleVariable* HitLighting = Console.FindConsoleVariable(TEXT("r.SampledLighting.Indirect.FallbackLightingEval")))
	{
		HitLighting->Set(0, ECVF_SetByCommandline);
	}
	// ei::gfx::SampledDirectTemporal: RTXDI's temporal reuse darkened everything it lit, tree crowns to a third.
	// In every sampled start, as above (-EIDirectTemporal=1 for development).
	if (IConsoleVariable* DirectTemporal = Console.FindConsoleVariable(TEXT("r.SampledLighting.Direct.Temporal")))
	{
		int32 Reuse = ei::gfx::SampledDirectTemporal;
		FParse::Value(Cmd, TEXT("EIDirectTemporal="), Reuse);
		DirectTemporal->Set(Reuse, ECVF_SetByCommandline);
	}
	// CL-815: ReGIR reuses cells while the shadow budget swaps local fire lights.
	// Sample the small current set directly to keep RTXDI lit through the swap.
	if (IConsoleVariable* Presample = Console.FindConsoleVariable(TEXT("r.SampledLighting.PresampleLocalLights")))
	{
		Presample->Set(0, ECVF_SetByCommandline);
	}
	if (!Spec.IsEmpty())
	{
		TArray<FString> Parts;
		Spec.ParseIntoArray(Parts, TEXT(","));
		const int32 Mode = Parts.Contains(TEXT("gi")) ? 1 : Parts.Contains(TEXT("pt")) ? 2 : Parts.Contains(TEXT("rtpt")) ? 3 : 0;
		const bool bDirect = Parts.Contains(TEXT("di"));
		if (!EIRenderLighting::Supported())
		{
			Out.Add(TEXT("sampled lighting unavailable"));
		}
		else
		{
			if (Mode > 0)
			{
				SetCVar(TEXT("r.SampledLighting.Indirect"), 1);
				SetCVar(TEXT("r.SampledLighting.Indirect.Mode"), Mode);
				SetCVar(TEXT("r.SampledLighting.Denoiser"), 2);  // NRD (or Ray Reconstruction)
			}
			if (bDirect)
			{
				SetCVar(TEXT("r.SampledLighting.Direct"), 1);
			}
			static const TCHAR* Names[4] = {TEXT("off"), TEXT("ReSTIR GI"), TEXT("ReSTIR PT"), TEXT("real-time PT")};
			if (Mode > 0 && EIRenderLighting::EffectiveMode() != Mode)
				Out.Add(TEXT("requested indirect lighting mode was rejected"));
			else
				Out.Add(FString::Printf(TEXT("indirect %s%s"), Names[Mode], bDirect ? TEXT(" + RTXDI direct") : TEXT("")));
		}
	}
	if (Dlss == TEXT("sr") || Dlss == TEXT("rr"))
	{
		if (!Console.FindConsoleVariable(TEXT("r.NGX.DLSS.Enable")) || !EIDlss::Supported())
		{
			Out.Add(TEXT("DLSS unavailable"));
		}
		else
		{
			if (IConsoleVariable* Pct = Console.FindConsoleVariable(TEXT("r.ScreenPercentage")))
			{
				Pct->Set(66.667f, ECVF_SetByCommandline);
			}
			SetCVar(TEXT("r.NGX.DLSS.Enable"), 1);
			if (Dlss == TEXT("rr"))
				Out.Add(EIDlss::EnableLaunchReconstruction() ? TEXT("DLSS SR 66.7% + RR") : TEXT("DLSS SR 66.7%, RR unavailable"));
			else
				Out.Add(TEXT("DLSS SR 66.7%"));
		}
	}
	GEISampledLighting = FString::Join(Out, TEXT(", "));
	if (!GEISampledLighting.IsEmpty())
	{
		UE_LOG(LogEIGame, Display, TEXT("EI sampled lighting: %s"), *GEISampledLighting);
	}
	EIDisplayTransform::Refresh(GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr);
	return GEISampledLighting;
}

void EIApplyPathTracer(int32& Spp, int32& Bounces, int32& Denoise)
{
	// Stock progressive path tracer. With one sample per pixel the
	// denoiser runs on every frame while the camera moves.
	const TCHAR* Cmd = FCommandLine::Get();
	Spp = 1;
	Bounces = 4;
	Denoise = 1;
	FParse::Value(Cmd, TEXT("EIPTSpp="), Spp);
	FParse::Value(Cmd, TEXT("EIPTBounces="), Bounces);
	FParse::Value(Cmd, TEXT("EIPTDenoise="), Denoise);
	if (FCString::Strifind(Cmd, TEXT("EIStill=")))
	{
		// A still converges over many frames; the denoiser runs on the last.
		FParse::Value(Cmd, TEXT("EIStillFrames="), Spp);
	}
	SetCVar(TEXT("r.PathTracing.SamplesPerPixel"), Spp);
	SetCVar(TEXT("r.PathTracing.MaxBounces"), Bounces);
	SetCVar(TEXT("r.PathTracing.Denoiser"), Denoise);
	// NNEDenoiser (OIDN 2.3 on DirectML): 1 Fast, 2 Balanced, 3 High quality.
	int32 Model = 1;
	FParse::Value(Cmd, TEXT("EIPTDenoiserModel="), Model);
	SetCVar(TEXT("NNEDenoiser.Asset"), Model);
	SetCVar(TEXT("r.PathTracing.ProgressDisplay"), 0);
	ApplyRayTracedScene();
	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->EngineShowFlags.SetPathTracing(true);
		EIDisplayTransform::Refresh(GEngine->GameViewport->GetWorld());
	}
}

void AEIGameMode::ApplyRenderMode(AEIBenchmark* Bench)
{
	const TCHAR* Cmd = FCommandLine::Get();
	if (RenderMode == TEXT("raster"))
	{
		// Shadow maps and screen-space effects only: no Lumen, VSM or ray tracing.
		SetCVar(TEXT("r.Shadow.Virtual.Enable"), 0);
		SetCVar(TEXT("r.RayTracing.Enable"), 0);
	}
	else if (RenderMode == TEXT("pathtracing"))
	{
		int32 Spp = 1, Bounces = 4, Denoise = 1;
		EIApplyPathTracer(Spp, Bounces, Denoise);
		if (Bench)
		{
			Bench->PathSamples = Spp;
			Bench->PathBounces = Bounces;
			Bench->bPathDenoise = Denoise != 0;
		}
	}
	else if (!FParse::Param(Cmd, TEXT("EINoRT")))
	{
		// Lumen with the remake's ray traced shadows and reflections.
		EIApplyRayTracedLighting();
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		GetWorld()->SpawnActor<AEIRayShadows>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		RenderMode = TEXT("lumen_rt");
	}
	if (Bench)
	{
		const FString& Sampled = EISampledLightingApplied();
		Bench->RenderMode = Sampled.IsEmpty() ? RenderMode : RenderMode + TEXT(" (") + Sampled + TEXT(")");
	}
}

void AEIGameMode::StartPlay()
{
	const TCHAR* Cmd = FCommandLine::Get();
	FString Root, MapName = TEXT("zone1"), MobName, BenchOut;
	if (!FParse::Value(Cmd, TEXT("EIRoot="), Root))
	{
		Root = FPaths::Combine(FPlatformMisc::GetEnvironmentVariable(TEXT("APPDATA")), TEXT("Godot/app_userdata/Cursed Lands/game"));
	}
	FParse::Value(Cmd, TEXT("EIMap="), MapName);
	if (!FParse::Value(Cmd, TEXT("EIMob="), MobName))
	{
		MobName = MapName;
	}
	const bool bUnits = FParse::Param(Cmd, TEXT("EIUnits"));
	const bool bShadows = FParse::Param(Cmd, TEXT("EILightShadows"));
	// A level written by EIImportCommandlet already holds the map.
	const bool bBaked = FParse::Param(Cmd, TEXT("EIBaked"));
	float BenchSeconds = 0.0f;
	FParse::Value(Cmd, TEXT("EIBench="), BenchSeconds);
	FParse::Value(Cmd, TEXT("EIBenchOut="), BenchOut);
	FString Shot;
	FParse::Value(Cmd, TEXT("EIShot="), Shot);
	FParse::Value(Cmd, TEXT("EIRender="), RenderMode);
	RenderMode = RenderMode.ToLower();

	SpawnEnvironment();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Map = GetWorld()->SpawnActor<AEIMapActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	FString Error;
	if (bBaked ? !Map->LoadHeights(Root, MapName, Error) : !Map->LoadMap(Root, MapName, MobName, bUnits, bShadows, Error))
	{
		UE_LOG(LogEIGame, Error, TEXT("EI map load failed: %s"), *Error);
		if (BenchSeconds > 0.0f)
		{
			FPlatformMisc::RequestExitWithStatus(false, 3);
		}
	}
	Super::StartPlay();

	if (BenchSeconds > 0.0f && Map)
	{
		AEIBenchmark* Bench = GetWorld()->SpawnActor<AEIBenchmark>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		Bench->Configure(Map, MapName, BenchSeconds, BenchOut, Shot);
		ApplyRenderMode(Bench);
	}
	else if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		ApplyRenderMode(nullptr);
		// Free camera above the map centre.
		const FVector2D Size = Map ? Map->SizeEI() : FVector2D::ZeroVector;
		const float H = Map ? Map->HeightAtEI(Size.X * 0.5f, Size.Y * 0.5f) : 0.0f;
		if (APawn* Pawn = PC->GetPawn())
		{
			Pawn->SetActorLocation(FVector(Size.X * 50.0f, -Size.Y * 50.0f, (H + 40.0f) * 100.0f));
		}
		PC->SetControlRotation(FRotator(-40.0f, 45.0f, 0.0f));
	}
}

FString EIWorldPresentation::SpawnCampaignEnvironment(UWorld& World)
{
	FString Requested;
	FParse::Value(FCommandLine::Get(), TEXT("EIRender="), Requested);
	const bool Raster = Requested.Equals(TEXT("raster"), ESearchCase::IgnoreCase);
	if (Raster) SetCVar(TEXT("r.Shadow.Virtual.Enable"), 0);
	EISpawnEnvironment(&World, Raster);
	if (Raster) return TEXT("raster");
	return Requested.Equals(TEXT("pathtracing"), ESearchCase::IgnoreCase) ? TEXT("pathtracing") : TEXT("lumen");
}

EIWorldPresentation::PathTracingSettings EIWorldPresentation::ActivateCampaignRenderer(UWorld& World, const FString& Mode)
{
	PathTracingSettings Settings;
	if (Mode == TEXT("pathtracing"))
	{
		EIApplyPathTracer(Settings.Samples, Settings.Bounces, Settings.Denoise);
	}
	else if (Mode == TEXT("lumen") && !FParse::Param(FCommandLine::Get(), TEXT("EINoRT")))
	{
		EIApplyRayTracedLighting();
		EIRenderLighting::ApplySavedMode();
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		World.SpawnActor<AEIRayShadows>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	}
	return Settings;
}

bool EIWorldPresentation::CampaignMapReady(const AEIMapActor& Map, FString& Error)
{
	// Like world.gd load_map, require the map data, not a particular set of
	// objects. Showcase has only units, presented separately on both seats.
	const bool bSurface = EIServer::Requested()
		? Map.Stats.FindRef(TEXT("terrain_build_cooked_meshes")) > 0 && Map.Stats.FindRef(TEXT("terrain_build_cook_failures")) == 0
		: Map.GetTerrainMaterial() != nullptr;
	if (Map.TerrainData() && bSurface && Map.Stats.FindRef(TEXT("quantized_height_cells")) > 0
		&& Map.MobData() && Map.Stats.FindRef(TEXT("mob_loaded")) > 0 && Map.Stats.Contains(TEXT("placed_parts")))
		return true;
	Error = TEXT("campaign terrain or MOB data missing");
	return false;
}

AEIMapActor* EIWorldPresentation::SpawnCampaignMap(UWorld& World, bool BuildNavigation)
{
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Map = World.SpawnActor<AEIMapActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (Map)
	{
		Map->bCollision = true;
		Map->bBuildNavigation = BuildNavigation;
		Map->bWind = !EIServer::Requested() && !FParse::Param(FCommandLine::Get(), TEXT("EINoWind")) && EIGraphicsSettings::On("gfx_wind");
		Map->bVertexWaves = !EIServer::Requested() && !FParse::Param(FCommandLine::Get(), TEXT("EINoWind"));  // the original's: no option
	}
	return Map;
}

int32 EIWorldPresentation::AddMob(AEIMapActor& Map, const FString& File, ei::Mob& Out, EEIMobLoad LoadMode)
{
	const int32 First = Map.AddMob(File, Out, LoadMode);
	if (First == INDEX_NONE) return First;
	if (UWorld* World = Map.GetWorld())
		for (TActorIterator<AEIParticles> It(World); It; ++It) {SpawnTorchFires(**It, Map, Out);break;}
	return First;
}

void EIWorldPresentation::SpawnTorchFires(AEIParticles& Particles, AEIMapActor& Map, const ei::Mob& Mob)
{
    for (const ei::MobObject& O : Mob.objects)
        if (O.kind == "TORCH" && O.torchStrength > 0.0f)
        {
            // AUD-99f648e: the object's place now (a reload replays a script's move or removal), not its record's.
            ei::Vec3 Fire;
            if (!Map.TorchFlameAt(O, Fire)) continue;
            // GitHub #237: the original's opaque lava hides a fire in its bed; the port's lava is translucent.
            if (Map.UnderLavaEI(Fire.x, Fire.y, Fire.z)) continue;
            // GitHub #327: prewarmed, so a load (also a paused one) shows the fire burning.
            const int32 Id = Particles.SpawnLasting(0x2001, Fire, O.torchStrength);
            Map.BindTorchFire(O, &Particles, Id, Particles.AddHaze(Fire, O.torchStrength));
        }
    // GitHub #270: the map's own lasting effects (PARTICL records): the bases' torch and statue flames.
    for (const ei::MobParticle& P : Mob.particles)
    {
        if (P.type <= 0 || P.size <= 0.0f || Map.UnderLavaEI(P.position.x, P.position.y, P.position.z)) continue;
        if (Particles.SpawnLasting(P.type, P.position, P.size) && P.type == 0x2001) Particles.AddHaze(P.position, P.size);
    }
    Particles.ShowIfPaused();
}

EIWorldPresentation::Scene EIWorldPresentation::Spawn(AActor& Owner, AEIMapActor& Map, const FString& MapName)
{
    Scene Out;
    UWorld* World = Owner.GetWorld();
    if (!World || Map.GetWorld() != World) return Out;
    const bool Authority = UEIAuthoritySubsystem::HasSimulationAuthority(&Owner);
    FActorSpawnParameters Params;
    Params.Owner = &Owner;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto Add = [&]<typename T>() -> T* {
        T* Actor = World->SpawnActor<T>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
        if (Actor) Out.Actors.Add(Actor);
        return Actor;
    };
    const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(&Owner);
    const bool Zone = Day && Day->IsRunning();
    if (auto* Falls = Add.operator()<AEIWaterfalls>()) Falls->Setup(&Map);
    // The selection's white figure and triangle, and the orders' marks, on both peers (CL-212).
    Add.operator()<AEIOrderMarks>();
    // GroundMarks.of(world) on both peers (ONE-marks): footprints, tracks and scorches from the first step; a
    // client's blood pools follow the host's ledger.
    if (auto* Marks = Add.operator()<AEIGroundMarks>()) Marks->Setup(&Map, !Authority);
    Out.Particles = Add.operator()<AEIParticles>();
    if (auto* Particles = Out.Particles)
    {
        if (const ei::Mob* Mob = Map.MobData()) SpawnTorchFires(*Particles, Map, *Mob);
        if (Zone)
            for (int32 I = 0; I < int32(Day->Zone.exits.size()); ++I)
            {
                const ei::daylight::ZoneExit& Exit = Day->Zone.exits[size_t(I)];
                if (!Exit.hasRemove || Exit.to.empty() || Exit.to == "none") continue;
                const float X = (Exit.removeRect[0] + Exit.removeRect[2]) * .5f;
                const float Y = (Exit.removeRect[1] + Exit.removeRect[3]) * .5f;
                Particles->SpawnZoneExit({X, Y, Map.HeightAtEI(X, Y)},
                    (Exit.removeRect[2] - Exit.removeRect[0]) * .5f,
                    (Exit.removeRect[3] - Exit.removeRect[1]) * .5f, I);
            }
    }
    if (auto* Grass = Add.operator()<AEIGrass>()) Grass->Setup(&Map, MapName);
    if (auto* Wind = UEIWindSubsystem::Get(&Owner)) Wind->Start(MapName, Zone && Day->bCave);
    Out.Rain = Add.operator()<AEIRainSnow>();
    if (Out.Rain)
    {
        Out.Rain->Setup(Zone ? ei::weather::zoneType(Day->Zone.weather) : 1, !Zone || Day->Zone.type == "game");
        if (!Authority) Out.Rain->SetMenu(); // state/strikes arrive from the authority
        else
        {
            FString Forced;
            if (FParse::Value(FCommandLine::Get(), TEXT("EIWeather="), Forced))
                Out.Rain->Force(Forced == TEXT("snow") ? 2 : Forced == TEXT("rain") ? 1 : 0);
        }
    }
    // CL-547: the desert's sand storms, on every peer; the authority draws the chance, a guest shows its state.
    if (auto* Sand = Add.operator()<AEISandStorm>())
        Sand->Setup(Zone && ei::weather::sand::desertZone(Day->Zone.id, Day->Zone.type, Day->bCave), Authority);
    Out.Tornadoes = Add.operator()<AEITornadoes>();
    if (Out.Tornadoes)
    {
        Out.Tornadoes->Setup(Authority && Zone && ei::weather::zoneType(Day->Zone.weather) == 3,
                            Authority && Zone && Day->Zone.type == "game");
        Out.Tornadoes->bReplica = !Authority;
    }
    if (auto* Mist = Add.operator()<AEIWaterMist>()) Mist->Setup(&Map, MapName);
    if (auto* Ambient = Add.operator()<AEIAmbientLife>()) Ambient->Setup(&Map, MapName);
    Out.QuestLights = Add.operator()<AEIQuestLights>();
    if (Out.QuestLights)
    {
        if (Authority)
        {
            // Restored quest state is keyed by campaign zone, even when two zones share the same terrain.
            const FString QuestZone = Zone && Day->Zone.found ? UTF8_TO_TCHAR(Day->Zone.id.c_str()) : MapName;
            Out.QuestLights->Setup(&Map, QuestZone);
        }
        else Out.QuestLights->SetActorTickEnabled(false); // positions are supplied by ShowReplica
    }
    Add.operator()<AEIHeroLights>(); // shared unit presentation on both peers
    return Out;
}
