#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "EIFormats.h"
#include "EIFormats_gfx.h"
#include "EIFormats_graphics_options.h"
#include "EIDaylightSubsystem.generated.h"

class ADirectionalLight;
class UTexture2D;
class UMaterialInstanceDynamic;
class ASkyLight;
class AExponentialHeightFog;

// The original day cycle (game.gd _update_daylight, gfx.gd update_original,
// sky.gd light_dir_ei) on the engine's own sky: the zone's map.txt record
// gives its allod and sky type, config/Lights[Cave]<Allod>.ini the hourly
// colours. Every frame the campaign clock (UEIScriptSubsystem::WorldHour)
// sets the directional light's path and [sunlight] colour (the sky atmosphere
// follows it: dawn, dusk and the bluish moonlight), the real-time sky light's
// tint from [ambient] relative to noon, and the height fog's colour from
// [sky] and start from the hour (90 m by day, 50 m at night). Caves keep the
// hour-0 colours and a fixed light. As in the 2000 renderer (and the
// remake), the file's sRGB values scale the light as they are, not
// converted to linear: the moonlight (63, 93, 157) keeps a quarter to over
// half of the day's light instead of 2 %.
// The sky is the original dome (AEISkyDome, the default) or, with
// -EISky=atmosphere, the engine's sky atmosphere lit by the same sun.
// Optional explicit source-scene presentation. Ordinary campaign Start()
// always clears this value; no mutable global palette or arena lookup.
struct FEIDaylightScene
{
    ei::daylight::Rgb Sun{.88f,.94f,1.f},Ambient{.60f,.64f,.70f};
    ei::daylight::Rgb Background{174.f/255,188.f/255,201.f/255};
    float FogStartM=300,FogEndM=420;
    std::array<float,3> ToSun=ei::gfx::arenaToSun();
};

UCLASS()
class CURSEDLANDSUE_API UEIDaylightSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UEIDaylightSubsystem* Get(const UObject* WorldContext);

	// Reads the zone's record and lights file and takes the world's sun, sky
	// light and height fog (EISpawnEnvironment's). Returns whether the lights file was found.
	bool Start(const FString& MapName);
	// The campaign zone this level is. Lost in Astral's villages and caves share their
	// terrain with a field (bz1h and gz1h on zone1), so a map name alone finds the wrong record.
	FString ZoneId;
	// The committed co-op guest map uses the same daylight and border as the host.
	bool StartReplica(const FString& Id, const FString& MapName, const FVector2D& MapSize);
	// Replica presentation follows the host clock without ticking a local simulation.
	void SyncReplicaHour(float HostHour);
    bool StartScene(const FString& MapName,const FEIDaylightScene& Scene);
    void SetSceneFogRange(float StartM,float EndM);
    bool HasSceneOverride() const { return SceneOverride.IsSet(); }
	bool IsRunning() const { return bStarted; }
    ADirectionalLight* GetSun() const { return Sun.Get(); }
	void UpdateLandShadow(class UPointLightComponent& Light, bool bSampled);
	void SetLandSun(UTexture2D* Field, const FLinearColor& Size) { LandSunField = Field; LandSunFieldSize = Size; bLandSunBound = false; }
    void RefreshGraphics();
	void RefreshCloudSheet(int32 Mode);
	void TickCloudSheet(float DeltaTime);
	// gfx_clouds Moving layer (clouds.gd): wind-driven phases on the sky dome and the sun's light function.
	ei::clouds::Sheet CloudSheet;
	bool bCloudSheet = false;
	int32 CloudSheetSteps = 0;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> CloudSheetNoise;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> CloudSheetShadow;
    int32 GraphicsCloudMode=0;
    TWeakObjectPtr<class APostProcessVolume> GraphicsAOVolume;

	virtual void Tick(float DeltaTime) override;
	void SetBackgroundColor(float R, float G, float B);
	FColor SceneFogColour() const;
	FColor LastScriptFog = FColor::Transparent;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEIDaylightSubsystem, STATGROUP_Tickables); }

	// The hour now shown and the zone it was read for (smoke logs). A scripted clock can be negative (the original
	// keeps gtime -1.25 as hour -1.25, AUD-36bfd34), so bHourShown, not the sign, says whether one has been shown
	// (AUD-86f61dd: unit fog and the ambience took hour -1 for "none yet" and used noon while the scene showed 23:00).
	float ShownHour = -1.0f;
	bool bHourShown = false;
	float ShownHourOr(float Fallback) const { return bHourShown ? ShownHour : Fallback; }
	ei::daylight::Zone Zone;
	TWeakObjectPtr<class AVolumetricCloud> Clouds;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> CloudMaterial;
	// The map perimeter and lower sky fog (M_EIBorderFog, a post-process
	// blendable) and the map size it was given (EI metres).
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> BorderMaterial;
	FVector2D BorderSize = FVector2D::ZeroVector;
	// menu_scene.gd _setup_view: a 6 m perimeter band while keeping the sky dome unfogged.
	float MenuBorderM = 0.0f;
	// ei::gfx::arenaLight is on: the arena, and any Lumen world whose project has MPC_EIArena.
	bool bRasterLit = false;
	// CL-576: whether the figures took the raster light at the last apply (ei::gfx::figuresRasterLit).
	bool FiguresRasterLit = false;
	bool bRasterAngle = false;
	float RasterUp = 0.0f, RasterShadow = 0.5f;
	bool bCave = false, bLightsFound = false;
	int32 SkippedApplies = 0;  // AUD-9554195: hours left to the level's own lights for want of the zone's lights file
	FString LightsPath;
	ei::daylight::Rgb SunColor, AmbientColor, SkyColor;
	float FogEndM = 0.0f;  // the hour's fog end (gfx_far_view), far grass fades out before it
	float FogStartM = 0.0f, SunIntensity = 0.0f, SkyLightScale = 1.0f;
	float MistDensity = 0.0f;  // gfx_volumetric (ei::gfx::mistDensity)
	// gfx_far_view's depth fog: its colour (sRGB, ei::gfx::horizonFog) and the
	// height fog's density for the hour's range (ei::gfx::depthFogDensity).
	std::array<float, 3> FogColor{}, SkyRow{0.25f, 0.45f, 0.7f};
	float FogDensity = 0.0f;
	// The water's sky reflection is the remake's flat [sky] (WATER_FX_SHADER
	// R = ei_lin(ei_sky)); the sky light's capture holds [ambient], so the
	// water adds Fresnel x this difference (radiance, linear; M_EIWater SkyReflect).
	FLinearColor WaterSkyReflection = FLinearColor::Black;
	float CloudCoverage = 0.0f;  // gfx_clouds (ei::gfx::cloudCoverage), the last frame's
	bool bClouds = false;
	FRotator SunRotation = FRotator::ZeroRotator;
	int32 Applies = 0, SunTurns = 0;
	// Dome mode: the sky light's scene captures of the dome (on its colour changes).
	int32 SkyCaptures = 0;
	// The skylight leaking last given to the post volumes (ei::gfx::LumenSkyLeaking under the raster light).
	float AppliedSkyLeaking = -1.0f;
	// The raster light's sky leaking as tuned without a build: the console variable ei.SkyLeaking (0..1; from the
	// console, -ExecCmds or [ConsoleVariables] in an ini) when it is set, else Default (ei::gfx::LumenSkyLeaking).
	// The value was rebuilt for twice (0 -> 0.5 -> 1, GitHub #178). One rule for the play scene's daylight and the
	// bare map mode's post volume.
	static float TunedSkyLeaking(float Default);
	// The tuning the last Apply saw (-1: none), so Tick applies a change made in the console at once.
	float AppliedSkyTuning = -1.0f;
	// AUD-ac192ee: the storm (ei::gfx::cloudStorm of the weather's rain and snow) the last Apply dimmed the sampled
	// palette by (ei::gfx::overcast); 0 under the raster light or in a cave.
	float AppliedStorm = 0.0f;
	// CL-145: the linear share of the diffuse light that storm left (1 with none). The quest's additive colour on the
	// sampled land shares it, or in a storm it stood on the darkened ground at the clear day's strength.
	float AppliedDiffuseShare = 1.0f;
	// The storm now, from this seat's weather (the authority's state on a guest).
	float StormNow() const;
	// CL-547: the sand storm's haze the fog shows now (AEISandStorm::ShownStrength, 0..1), and the fog the component
	// holds under it (ei::weather::sand::haze of FogStartM, FogDensity and FogColor, which stay the hour's).
	float AppliedSand = 0.0f;
	float SandFogStartM = 0.0f, SandFogDensity = 0.0f;
	std::array<float, 3> SandFogColor{};
	void ApplySandHaze(float Strength);
	// The sun / moon disc's reflection through the fill light (ei::gfx::discLight).
	ei::gfx::DiscLight Disc;
	FString SkyMode;  // "dome" or "atmosphere"
	TWeakObjectPtr<class AEISkyDome> SkyDome;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FEICloudSheetShadowTest;  // CursedLands.Rendering.Clouds.SheetShadowWithLandSun (AUD-ecd4155)
    friend class FEITimedSpellActivityTest;
    friend class FEIFrozenBuffExpiryWakeTest;  // AUD-5b1480d
    friend class FEIAlarmWakesAlwaysActiveTest;  // PAR-47bbadd
    friend class FEIDaylightMissingLightsTest;  // AUD-9554195
    friend class FEISkyLeakingTuneTest;  // ei.SkyLeaking
#endif
    bool StartImpl(const FString& MapName);
    TOptional<FEIDaylightScene> SceneOverride;
	void Apply(float Hour);
	bool bScriptFog = false;
	void SetSceneFogColour(const std::array<float, 3>& Colour);
	float CurrentHour() const;
	ei::daylight::Lights Lights;
	ei::daylight::Rgb NoonAmbient, CapturedAmbient;
	// The last capture's lower hemisphere followed the path tracer's palette (ei::gfx::pathSky).
	bool bCapturedPathSky = false;
	// The path tracer's ground share of the fill in the last capture's lower hemisphere (EISkyGround, AUD-d427e64).
	std::array<float, 3> CapturedGroundShare{};
	// AEIMapActor::UpdateLandSun's field, through the sun's light function.
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> LandSunField;
	FLinearColor LandSunFieldSize = FLinearColor::Black;
	bool bLandSunBound = false;
	// Sampled lighting was on at the last Apply.
	bool bAppliedSampled = false;
	bool bAppliedReconstruction = false;
	TWeakObjectPtr<ADirectionalLight> Sun;
	// The sun's unshadowed share (ei::gfx::SunShadowAmount), on the sun's actor.
	UPROPERTY(Transient)
	TObjectPtr<class UDirectionalLightComponent> SunFill;
	float ShadowShare = 1.0f;
	TWeakObjectPtr<ASkyLight> Sky;
	TWeakObjectPtr<AExponentialHeightFog> Fog;
	float BaseSunIntensity = 0.0f;
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> DomeTexture;
	bool bStarted = false;
	bool bReplicaPresentation = false;
};
