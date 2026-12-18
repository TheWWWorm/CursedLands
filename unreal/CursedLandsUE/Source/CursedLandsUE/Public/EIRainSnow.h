#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIFormats.h"
#include "EIFormats_gfx.h"
#include "EIRainSnow.generated.h"

class UMaterialInstanceDynamic;
class UStaticMeshComponent;
class UTexture2D;

// The original's zone weather and its precipitation (game/weather.gd Weather,
// game/fx/rain_snow.gd FxRainSnow). The zone's weather type (map.txt #weather)
// drives the host's 64-tick rain / snow chance (ei::weather::hostTick); a
// change fades the precipitation in or out over 20 (rain) or 40 (snow) ticks.
// The drops are the original's deterministic 81 x 81 cell pattern round the
// camera: one static grid of triangles in M_EIRainSnow whose vertex shader
// (World Position Offset) puts each drop where the original's hash, period
// and jitter place it, so the CPU only sets a few parameters a frame. The
// world wind (UEIWindSubsystem) drifts them; the original never sent one.
// A strike (one in four only thunder) lights the land with the remake's soft
// 80 m flash at the bolt's middle and brightens the sky (ei::gfx::Flash);
// two bolts (param -7) one tick each, one tick apart (AEILightning). -EIStrikeNear moves strikes 25 m
// in front of the camera (smoke tests).
UCLASS()
class CURSEDLANDSUE_API AEIRainSnow : public AActor
{
	GENERATED_BODY()

public:
	AEIRainSnow();

	// Type: ei::weather::zoneType (0 none, 1 rain, 2 snow, 3 tornado).
	void Setup(int32 InType, bool bInGameZone);
	// Smoke / development: the precipitation on now (1 rain, 2 snow) with no fade.
	void Force(int32 Mode);
	// The main menu (MenuScene._setup_weather): no host chance and no host
	// strikes; the menu's clock sends the precipitation and its own strikes.
	void SetMenu();
	// (w, fade): precipitation w (0 off, 1 rain) fading over FadeTicks.
	void Precipitate(int32 Mode, float FadeTicks);
	// Weather.on_event on a seat that shows another's weather (a guest the host's): the host's precipitation with
	// the fade its change took (CL-384: host_tick's 20 / 40 ticks, none for forced weather), once per change.
	void ShowWeather(int32 Mode, float FadeTicks) { if (State() != Mode) Precipitate(Mode, FadeTicks); }
	// Authority: a script sets the target and postpones the next host roll.
	void SetMissionWeather(int32 Mode, float FadeTicks, int32 Delay);
	int32 WeatherDelay() const;
	bool bMissionWeather = false;
	// The fade (ticks) of the last change: host_tick's, Force's none, or the one Precipitate was given.
	float ChangeFade = 0.0f;
	float ShownFade() const { return View.fade; }
	// A strike at S (ground x y z, top tx ty tz): its sound at the top, then,
	// unless thunder only, the flash at the middle and the two bolts.
	// bHoldBolt (smoke screenshots): its first bolt stays 30 s.
	void StrikeAt(const ei::weather::Strike& S, bool bHoldBolt = false);
	static AEIRainSnow* Find(const UObject* WorldContext);

	virtual void Tick(float DeltaSeconds) override;

	static constexpr float TickSeconds = 0.055f;
	int32 Type = 1;
	bool bGameZone = true;
	bool bHeld = false;  // Force: the precipitation stays
	bool bMenu = false;  // SetMenu: no host strikes either
	int32 Ticks = 0;
	int32 Changes = 0, Strikes = 0, Flashes = 0, ThunderOnly = 0, StrikeSounds = 0;
	// GitHub #227: the rain loop's starts and its last frame's volume (0..1; 0 while it is off).
	int32 RainLoopStarts = 0;
	float RainLoopVolume = 0.0f;
	bool RainLoopOn() const { return RainSound.on; }
	bool RainLoopPlaying() const;
	float SkyFlash = 0.0f;  // the last frame's sky brighten (0..0.4)
	float PeakSkyFlash = 0.0f;
	// The flash lights' largest energy (ei::gfx::flashLight): 0.26 soft, 1 hard.
	float PeakFlashEnergy = 0.0f;
	// gfx_weather_surfaces: the surface wetness (ei::surface::advanceWetness),
	// to MPC_EIWeather with the rain each frame.
	float Wetness = 0.0f, Rain = 0.0f;
	FLinearColor DrawnWind = FLinearColor::Transparent;
	int32 Density = 0;  // the last frame's 0..64
	int32 Shown() const { return View.shown; }
	// weather_wind.gd precipitation (ei::weather::precipitation) at the last
	// frame: mode 1 rain, 2 snow.
	float Precipitation(int32 Mode) const { return ei::weather::precipitation(View, ViewNow, Mode); }
	int32 State() const { return Host.state; }

private:
	friend class FEIWeatherOneClockTest;  // AUD-6871134
	friend class FEIWeatherPausedViewTest;  // AUD-a12b089
	friend class FEIRainSharedGridTest;  // AUD-1cb919c
	void Build();
	void Draw();
	void Strike();
public:
	// Weather._strike_at's ground: world.ground_at, an authored floor over the terrain where one lies (AUD-afe434b:
	// the terrain, so a bolt over a deck ended under it).
	static float StrikeGround(const class AEIMapActor& Map, float X, float Y);
private:
	void UpdateFlashes();
	struct FFlash
	{
		ei::gfx::Flash Envelope;
		TWeakObjectPtr<class UPointLightComponent> Light;
		float ReleaseAt = 0.0f;
	};
	TArray<FFlash> Lit;
	// The second bolt, one script tick after the first's delete.
	struct FBolt
	{
		int32 AtTick = 0;
		ei::Vec3 Top, Bottom;
	};
	TArray<FBolt> Pending;

	ei::weather::Host Host;
	ei::weather::Shown View;
	ei::weather::RainLoop RainSound;
	TWeakObjectPtr<class UAudioComponent> RainLoopComponent;
	void RainEvent(int32 Mode);
	void UpdateRainLoop(float Now);
	void StartRainLoop(float Volume);
	double RainLoopRetryAt = 0.0;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	float ViewNow = 0.0f;  // the last frame's weather time (ticks)
	float Accumulator = 0.0f;
	int32 DrawnMode = -1;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Grid;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Material;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> Curves;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> Texture;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialParameterCollection> Collection;
};
