#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "EIGameMode.generated.h"

class AEIMapActor;

// Sun, sky atmosphere, real-time sky light, height fog and the manual-exposure
// post volume shared by the benchmark and play modes. bRaster: no Lumen GI or
// reflections (screen-space reflections only).
CURSEDLANDSUE_API void EISpawnEnvironment(UWorld* World, bool bRaster);

// -EIRender=pathtracing: the stock progressive path tracer with the
// -EIPTSpp / -EIPTBounces / -EIPTDenoise / -EIPTDenoiserModel settings (the
// remake's pt_mode); reports the samples per frame, bounces and denoiser.
CURSEDLANDSUE_API void EIApplyPathTracer(int32& Spp, int32& Bounces, int32& Denoise);
// -EIRender=pathtracing was requested.
CURSEDLANDSUE_API bool EIPathTracingRequested();
// The port's unit of full light: the sun's illuminance at which a fully lit
// face shows its texture colour (ei::gfx::sunIlluminance under the play
// view's exposure). Local lights are multiples of it, so their balance with
// the sun stays as tuned.
CURSEDLANDSUE_API float EIFullLight();
// The path tracer or the ray traced lighting tier (Lumen without -EINoRT) was
// requested: grass, ground cover and snow mounds join the ray tracing scene
// and the WPO of instanced meshes and the soft-ground land is evaluated there,
// so they cast traced shadows.
CURSEDLANDSUE_API bool EIRayTracedSceneRequested();
// The game's Difficulty Level (GameData.difficulty: 0 Normal, 1 Novice): the
// main menu's Game setup (?EIDifficulty= on the new campaign's URL) or the
// loaded save's (the remake's mod_config rules), else -EIDifficulty=<0|1>.
CURSEDLANDSUE_API int32 EIDifficultyLevel();
// Sets it for this run (a negative level: back to -EIDifficulty=).
CURSEDLANDSUE_API void EISetDifficultyLevel(int32 Level);
// combat.gd difficulty: a network game always plays at 0 (Normal), whatever the campaign's setting (AUD-62cb36b).
// EIDifficultyLevel answers 0 while it is on; the campaign's own setting, which a save keeps, is
// EICampaignDifficultyLevel.
CURSEDLANDSUE_API void EISetNetworkDifficulty(bool bNetworkGame);
CURSEDLANDSUE_API int32 EICampaignDifficultyLevel();
// The remake's ray traced lighting tier under Lumen (with AEIRayShadows):
// reflection hits lit with full materials and shadows
// (r.Lumen.HardwareRayTracing.LightingMode 2), Lumen's mirror reflections on
// the front layer of translucent surfaces (the water allows it) and the
// instanced WPO in the traced scene.
CURSEDLANDSUE_API void EIApplyRayTracedLighting();
// NvRTX (NVIDIA's RTX branch of UE 5.8; tools/harness/nvrtx_sync.ps1), applied by
// EIApplyRayTracedLighting on top of that tier:
//   -EISampledLighting=gi|pt|rtpt[,di]  RTXDI sampled indirect lighting
//     instead of Lumen GI: ReSTIR GI, ReSTIR PT (true path tracing, also
//     replacing Lumen reflections) or the real-time PT mode
//     (r.SampledLighting.Indirect.Mode 1 / 2 / 3, NRD-denoised); di adds
//     RTXDI direct lighting (r.SampledLighting.Direct).
//   -EIDLSS=sr|rr  DLSS Super Resolution at 66.7 %, rr with Ray Reconstruction.
// Returns what was applied, "unavailable" where the engine lacks it (the
// stock engine has neither), empty when nothing was asked.
CURSEDLANDSUE_API FString EIApplySampledLighting();
// The last EIApplySampledLighting result (logs).
CURSEDLANDSUE_API const FString& EISampledLightingApplied();

// Builds the lighting environment and the requested original map at start.
// Command line (all optional):
//   -EIRoot=<folder with res/ and maps/>   default: the remake's imported copy
//   -EIMap=zone1 -EIMob=zone1              map and object files
//   -EIUnits                               also place units in their rest pose
//   -EILightShadows                        shadowed map/torch lights
//   -EIBaked                               the loaded level was baked by EIImport
//   -EIBench=30 -EIBenchOut=<file.json>    fly the shared route, then quit
//   -EIWarmup=5                            seconds without hitches before recording
//   -EIShot=<file.png>                     three screenshots along the route
//   -EIRender=lumen|raster|pathtracing     lighting path (default lumen)
//   -EIPTSpp=1 -EIPTBounces=4 -EIPTDenoise=1   path tracer settings
//   -EIStill=<route fraction> -EIStillFrames=256   converge one view, screenshot
UCLASS()
class CURSEDLANDSUE_API AEIGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AEIGameMode();
	virtual void StartPlay() override;

	UPROPERTY(Transient)
	TObjectPtr<AEIMapActor> Map;

private:
	void SpawnEnvironment();
	void ApplyRenderMode(class AEIBenchmark* Bench);

	FString RenderMode = TEXT("lumen");
};
