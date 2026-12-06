#pragma once
#include "CoreMinimal.h"
#include "EIFormats_bench_trace.h"
#include "EIFormats_bench_assets.h"
#include "GameFramework/Actor.h"
#include "EIBenchmark.generated.h"
class AEIMapActor;
class UCameraComponent;
class FEIStreamAssetInventory;
// Flies the comparison route (README "Route", identical to
// unreal/godot/ei_bench_route.gd), records per-frame timings after
// a warm-up, writes JSON and quits.
UCLASS()
class CURSEDLANDSUE_API AEIBenchmark : public AActor
{
	GENERATED_BODY()

public:
	AEIBenchmark();
	virtual void BeginDestroy() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	// InShot: optional .png path; frames at 0, 1/3 and 2/3 of the route get _0.._2.
	void Configure(AEIMapActor* InMap, const FString& InMapName, float InSeconds, const FString& InOut, const FString& InShot = FString());
	virtual void Tick(float DeltaSeconds) override;

	// Recorded in the JSON: "raster", "lumen" or "pathtracing" plus its settings.
	FString RenderMode = TEXT("lumen");
	int32 PathSamples = 0, PathBounces = 0;
	bool bPathDenoise = false;
	// Play mode (-EIBench in EIPlayGameMode): the full play scene with every
	// graphics feature; the camera rig is handed the route's ground target
	// each frame, as the remake's grass follows the ground under the view.
	bool bPlayScene = false;
	// Seconds of warm-up held while shaders were still compiling (the engine
	// draws the default material until they finish).
	double ShaderWait = 0.0;
	TFunction<void(const FVector&)> OnTarget;
	// -EIBenchFrames=<file>: the series tools/harness/light_pops.py counts. After the warm-up
	// every frame goes to the file shrunk to 640x360 grey, on a fixed step (-EIBenchFrameStep=<s>,
	// default 1/30), so the series is the same however long a frame takes.
	// -EIBenchFrameHold=<route fraction> holds the camera: what still jumps is not the scrolling.
	static uint64 SeriesFrame();

private:
	struct FFrame
	{
		double FrameMs, GameMs, RenderMs, RhiMs, GpuMs;
	};
	void Place(double Time);
	void Finish();
	bool AssetWorldReady() const;
	void OpenFrameSeries(const FString& Path);
	void CloseFrameSeries();
	void WriteSeriesFrame(int32 Width, int32 Height, const TArray<FColor>& Pixels);

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(Transient)
	TObjectPtr<AEIMapActor> Map;

	FString MapName, OutPath, ShotPath;
	int32 ShotsTaken = 0;
	TArray<float> ShotHours;  // the world clock at each image (it runs, as the remake's bench)
	// The clock on entering the route: held there while the warm-up restarts
	// (shader compilation, hitches), so loading time never moves the hour.
	float StartHour = -1.0f;
	// -EIStill=<route fraction> -EIStillFrames=N: hold the camera, render N
	// frames (path tracing accumulates one sample each), screenshot, quit.
	double StillAt = -1.0;
	// -EIFocus=<x>,<y>: look at one EI point (metres) instead of flying the route.
	FVector2D FocusEI = FVector2D::ZeroVector;
	bool bFocus = false;
	int32 StillFrames = 0, StillCount = 0;
	double Seconds = 30.0, Warmup = 5.0, Elapsed = 0.0, LastTime = 0.0, WallMs = 0.0, FirstFrameMs = -1.0;
	double StartTime = 0.0;
	bool bActive = false;
	TArray<FFrame> Frames;
	TUniquePtr<FArchive> FrameSeries;
	FDelegateHandle FrameSeriesHook;
	double FrameStep = 0.0, FrameHoldAt = -1.0;
	int32 SeriesFrames = 0;
	// AUD-cebb491: the series' frame size, from its header; a capture of another size (a resize) is left out and
	// counted, as the reader takes every frame at the header's stride.
	int32 SeriesW = 0, SeriesH = 0, SeriesResized = 0;
	FString SeriesFile;  // -EIBenchStills writes its PNGs beside it
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEIBenchSeriesResizeTest;
#endif
	// Opt-in trace readiness; ordinary benchmarks leave this disabled.
	ei::bench_trace::Gate TraceGate;
	FString TraceChannelsStart, TraceChannelsEnd;
	// Separate opt-in asset qualification: value-only samples; no per-frame JSON.
	bool bQualifyAssets=false,bAssetTraceArmed=false;
	int32 AssetTraceExpected=-2;
	ei::bench_assets::Gate AssetGate;
	TSharedPtr<FEIStreamAssetInventory> StreamInventory;
	ei::asset_readiness::StreamSnapshot StreamBefore,StreamAtStart,StreamAtEnd,StreamLast;
	bool bInventoryStopped=false;
	ei::asset_readiness::Snapshot AssetBefore,AssetAtStart,AssetAtEnd,AssetMax;
	uint32 AssetSamples=0,AssetUnknownSamples=0;
	double AssetTraceConfiguredWall=0;
	float AssetRouteHourStart=-1,AssetRouteHourEnd=-1,AssetCleanHourStart=-1,AssetCleanHourEnd=-1,AssetWarmupHourStart=-1,AssetWarmupHourEnd=-1,AssetMeasureHourEnd=-1;
};
