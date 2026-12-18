#include "EIBenchmark.h"

#include "Camera/CameraComponent.h"
#include "Dom/JsonObject.h"
#include "EIMapActor.h"
#include "EIUnitMovement.h"
#include "EIAmbientLife.h"
#include "EIGrass.h"
#include "EngineUtils.h"
#include "EIFigureComponent.h"
#include "EIScriptSubsystem.h"
#include "EISightDiagnostics.h"
#include "EIPTPresets.h"
#include "EIRenderLighting.h"
#include "EIAssetReadiness.h"
#include "EIStreamAssetInventory.h"
#include "HAL/IConsoleManager.h"
#include "Engine/Engine.h"
#include "GameFramework/GameUserSettings.h"
#include "Misc/CommandLine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "DynamicRHI.h"
#include "Engine/GameViewportClient.h"
#include "RHI.h"
#include "UnrealClient.h"
#include "ImageUtils.h"
#include "RenderTimer.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "ShaderCompiler.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/TraceAuxiliary.h"
#include "Misc/StringBuilder.h"

DEFINE_LOG_CATEGORY_STATIC(LogEIBench, Log, All);

namespace EIBenchmarkTrace {
bool CpuEnabled()
{
#if CPUPROFILERTRACE_ENABLED
 return UE_TRACE_CHANNELEXPR_IS_ENABLED(CpuChannel);
#else
 return false;
#endif
}
FString Channels()
{
 TStringBuilder<512> Names;FTraceAuxiliary::GetActiveChannelsString(Names);return FString(Names.ToString());
}
void Marker(const TCHAR* Name,double Wall,uint64 Frame,bool Cpu,unsigned Resets=0,const char* Reason="")
{
 const auto Data=MakeShared<FJsonObject>();Data->SetNumberField(TEXT("wall_s"),Wall);Data->SetNumberField(TEXT("frame"),double(Frame));Data->SetBoolField(TEXT("cpu"),Cpu);
 if(FCString::Strcmp(Name,TEXT("EI_QUIET_RESET"))==0){Data->SetNumberField(TEXT("reset_count"),Resets);Data->SetStringField(TEXT("reason"),UTF8_TO_TCHAR(Reason));}
 FString Line;FJsonSerializer::Serialize(Data,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Line));
 UE_LOG(LogEIBench,Display,TEXT("%s %s"),Name,*Line);
}
}

AEIBenchmark::AEIBenchmark()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetFieldOfView(90.0f);  // horizontal; the Godot route keeps 58.72 vertical at 16:9
	Camera->bConstrainAspectRatio = false;
	RootComponent = Camera;
}

void AEIBenchmark::BeginDestroy(){StreamInventory.Reset();Super::BeginDestroy();}
void AEIBenchmark::EndPlay(const EEndPlayReason::Type Reason)
{
 StreamInventory.Reset();Super::EndPlay(Reason);
}

namespace { uint64 GSeriesFirstFrame = 0; }
uint64 AEIBenchmark::SeriesFrame() { return GSeriesFirstFrame && GFrameCounter >= GSeriesFirstFrame ? GFrameCounter - GSeriesFirstFrame + 1 : 0; }

void AEIBenchmark::OpenFrameSeries(const FString& Path)
{
	FrameSeries.Reset(IFileManager::Get().CreateFileWriter(*Path));
	SeriesFile = Path;
	if (!FrameSeries)
	{
		UE_LOG(LogEIBench, Error, TEXT("EI_FRAME_SERIES cannot write %s"), *Path);
		return;
	}
	FrameStep = 1.0 / 30.0;
	FParse::Value(FCommandLine::Get(), TEXT("EIBenchFrameStep="), FrameStep);
	FParse::Value(FCommandLine::Get(), TEXT("EIBenchFrameHold="), FrameHoldAt);
	FApp::SetUseFixedTimeStep(true);
	FApp::SetFixedDeltaTime(FrameStep);
	FrameSeriesHook = UGameViewportClient::OnScreenshotCaptured().AddUObject(this, &AEIBenchmark::WriteSeriesFrame);
}

void AEIBenchmark::CloseFrameSeries()
{
	if (FrameSeriesHook.IsValid())
	{
		UGameViewportClient::OnScreenshotCaptured().Remove(FrameSeriesHook);
		FrameSeriesHook.Reset();
	}
	if (FrameSeries)
	{
		FrameSeries->Close();
		FrameSeries.Reset();
	}
}

void AEIBenchmark::WriteSeriesFrame(int32 Width, int32 Height, const TArray<FColor>& Pixels)
{
	// Box-shrunk to 640 wide, (R + G + B) / 3: what Godot's Image gives for FORMAT_L8.
	const int32 Factor = FMath::Max(1, Width / 640);
	const int32 W = Width / Factor, H = Height / Factor;
	if (!FrameSeries || W <= 0 || H <= 0 || Pixels.Num() < Width * Height)
	{
		return;
	}
	if (SeriesFrames == 0)
	{
		const char Magic[4] = {'E', 'I', 'F', 'S'};
		uint32 Head[3] = {uint32(W), uint32(H), uint32(FrameStep * 1e6 + 0.5)};
		FrameSeries->Serialize(const_cast<char*>(Magic), 4);
		FrameSeries->Serialize(Head, sizeof(Head));
		SeriesW = W;
		SeriesH = H;
	}
	else if (W != SeriesW || H != SeriesH)
	{
		// A frame of another size would run into the next at the header's stride (AUD-cebb491).
		if (SeriesResized++ == 0)
		{
			UE_LOG(LogEIBench, Warning, TEXT("EI_FRAME_SERIES capture %dx%d differs from the series' %dx%d: such frames are left out"), W, H, SeriesW, SeriesH);
		}
		return;
	}
	TArray<uint8> Grey;
	Grey.SetNumUninitialized(W * H);
	for (int32 Y = 0; Y < H; ++Y)
	{
		for (int32 X = 0; X < W; ++X)
		{
			uint32 Sum = 0;
			for (int32 J = 0; J < Factor; ++J)
			{
				const FColor* Row = Pixels.GetData() + (Y * Factor + J) * Width + X * Factor;
				for (int32 I = 0; I < Factor; ++I)
				{
					Sum += uint32(Row[I].R) + Row[I].G + Row[I].B;
				}
			}
			Grey[Y * W + X] = uint8(Sum / (3 * Factor * Factor));
		}
	}
	FrameSeries->Serialize(Grey.GetData(), Grey.Num());
	// -EIBenchStills=N: every Nth frame also as a full-colour PNG beside the series, for a person to look at.
	static int32 StillEvery = -1;
	if (StillEvery < 0)
	{
		StillEvery = 0;
		FParse::Value(FCommandLine::Get(), TEXT("EIBenchStills="), StillEvery);
	}
	if (StillEvery > 0 && SeriesFrames % StillEvery == 0 && !SeriesFile.IsEmpty())
	{
		TArray64<uint8> Png;
		TArray<FColor> Opaque = Pixels;
		for (FColor& C : Opaque) C.A = 255;
		FImageUtils::PNGCompressImageArray(Width, Height, TArrayView64<const FColor>(Opaque.GetData(), Opaque.Num()), Png);
		FFileHelper::SaveArrayToFile(Png, *FString::Printf(TEXT("%s.%05d.png"), *SeriesFile, SeriesFrames));
	}
	++SeriesFrames;
}

void AEIBenchmark::Configure(AEIMapActor* InMap, const FString& InMapName, float InSeconds, const FString& InOut, const FString& InShot)
{
	ShotPath = InShot;
	if (const UEIScriptSubsystem* Clock = UEIScriptSubsystem::Get(this))
	{
		StartHour = Clock->WorldHour;
	}
	FParse::Value(FCommandLine::Get(), TEXT("EIWarmup="), Warmup);
	FString Focus;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIFocus="), Focus, false))
	{
		FString X, Y;
		if (Focus.Split(TEXT(","), &X, &Y))
		{
			FocusEI = FVector2D(FCString::Atod(*X), FCString::Atod(*Y));
			bFocus = true;
		}
	}
	if (FParse::Value(FCommandLine::Get(), TEXT("EIStill="), StillAt))
	{
		StillFrames = 256;
		FParse::Value(FCommandLine::Get(), TEXT("EIStillFrames="), StillFrames);
	}
	Map = InMap;
	MapName = InMapName;
	Seconds = InSeconds;
	OutPath = InOut.IsEmpty() ? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("ei-bench.json")) : InOut;
	Elapsed = -Warmup;
	StartTime = LastTime = FPlatformTime::Seconds();
	bActive = true;
	TraceGate=ei::bench_trace::Gate{};TraceChannelsStart.Reset();TraceChannelsEnd.Reset();
	bQualifyAssets=FParse::Param(FCommandLine::Get(),TEXT("EIBenchQualifyAssets"));
	bAssetTraceArmed=false;AssetGate=ei::bench_assets::Gate{};AssetSamples=AssetUnknownSamples=0;
	StreamInventory.Reset();bInventoryStopped=false;
	FString TracePolicy;
	if(!bQualifyAssets && FParse::Value(FCommandLine::Get(),TEXT("EIBenchTraceGate="),TracePolicy))
	{
		TraceGate.configure(TracePolicy==TEXT("off")?0:TracePolicy==TEXT("cpu")?1:-2,Warmup,Seconds,90.0,StartTime);
#if !CPUPROFILERTRACE_ENABLED
		if(TraceGate.expected==1)TraceGate.invalidate("cpu_channel_unavailable");
#endif
	}
	if(bQualifyAssets)
	{
		AssetGate.configure(StartTime,Seconds,2.0,180.0);
		StreamInventory=MakeShared<FEIStreamAssetInventory>(250000,8192,.5,FParse::Param(FCommandLine::Get(),TEXT("EIBenchStreamEvents")));
		if(!bPlayScene || bFocus || StillAt>=0.0)AssetGate.fail("requires_full_play_orbit");
		if(!FParse::Value(FCommandLine::Get(),TEXT("EIBenchTraceGate="),TracePolicy))AssetGate.fail("requires_trace_gate");
		AssetTraceExpected=TracePolicy==TEXT("off")?0:TracePolicy==TEXT("cpu")?1:-2;
		if(AssetTraceExpected<0 || Warmup<15.0)AssetGate.fail("invalid_trace_policy_or_warmup");
#if !CPUPROFILERTRACE_ENABLED
		if(AssetTraceExpected==1)AssetGate.fail("cpu_channel_unavailable");
#endif
	}
	FString SeriesPath;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIBenchFrames="), SeriesPath))
	{
		OpenFrameSeries(SeriesPath);
	}
	if (GEngine && GEngine->GameUserSettings)
	{
		int32 X = 1920, Y = 1080;
		FParse::Value(FCommandLine::Get(), TEXT("EIResX="), X);
		FParse::Value(FCommandLine::Get(), TEXT("EIResY="), Y);
		GEngine->GameUserSettings->SetScreenResolution(FIntPoint(X, Y));
		GEngine->GameUserSettings->SetFullscreenMode(EWindowMode::Windowed);
		GEngine->GameUserSettings->SetVSyncEnabled(false);
		GEngine->GameUserSettings->SetFrameRateLimit(0.0f);
		GEngine->GameUserSettings->ApplySettings(false);
	}
	Place(0.0);
	// -EIBenchPlayerView: the player's own camera rig follows the route's ground target and stays the view, as a
	// player scrolling along it (its focus is the rig's, not the sight line's).
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController(); PC && !FParse::Param(FCommandLine::Get(), TEXT("EIBenchPlayerView")))
	{
		PC->SetViewTarget(this);
	}
}

// The shared route in EI metres: an orbit at 0.3 x the shorter side around
// the map centre; the camera 18 m behind and 22 m above the ground target.
void AEIBenchmark::Place(double Time)
{
	if (bFocus)
	{
		// Close view of one EI point (a unit): 4 m back on both axes, 7 m up,
		// identical to ei_bench_route.gd --bench-focus. -EIFocusView=<back>,<up>
		// (--bench-focus-view) moves the eye, e.g. low across a fire (CL-149). A third value, port only, is the eye's
		// own back along EI y (<back x>,<up>,<back y>), for a view off the diagonal (CL-414: over a fire onto a lake).
		static const FVector StartView = []
		{
			FString Text;
			TArray<FString> Parts;
			if (FParse::Value(FCommandLine::Get(), TEXT("EIFocusView="), Text, false) && Text.ParseIntoArray(Parts, TEXT(",")) >= 2)
			{
				const double Back = FCString::Atod(*Parts[0]);
				return FVector(Back, FCString::Atod(*Parts[1]), Parts.Num() > 2 ? FCString::Atod(*Parts[2]) : Back);
			}
			return FVector(4.0, 7.0, 4.0);
		}();
		FVector View = StartView;
		FVector2D TargetEI = FocusEI;
		// Scroll over several tile boundaries, return, then zoom down and back.
		if (FParse::Param(FCommandLine::Get(), TEXT("EIGrassSweep")))
		{
			const double Phase = FMath::Clamp(Time / Seconds, 0.0, 1.0);
			TargetEI.X += 48.0 * FMath::Max(0.0, 1.0 - FMath::Abs(4.0 * Phase - 1.0));
			View *= 1.0 - 0.8 * FMath::Max(0.0, 1.0 - FMath::Abs(4.0 * Phase - 3.0));
		}
		const float H = Map->HeightAtEI(float(TargetEI.X), float(TargetEI.Y));
		const float EyeH = FMath::Max(H, Map->HeightAtEI(float(TargetEI.X - View.X), float(TargetEI.Y - View.Z)));
		const FVector EyeUE((TargetEI.X - View.X) * 100.0, -(TargetEI.Y - View.Z) * 100.0, (EyeH + View.Y) * 100.0);
		const FVector TargetUE(TargetEI.X * 100.0, -TargetEI.Y * 100.0, (H + 0.8) * 100.0);
		SetActorLocationAndRotation(EyeUE, (TargetUE - EyeUE).Rotation());
		if (OnTarget)
		{
			OnTarget(FVector(TargetUE.X, TargetUE.Y, H * 100.0));
		}
		return;
	}
	const FVector2D Size = Map->SizeEI();
	const FVector2D Centre = Size * 0.5;
	const double Radius = 0.3 * FMath::Min(Size.X, Size.Y);
	const double A = 2.0 * PI * FMath::Fmod(Time / Seconds, 1.0);
	const FVector2D Target = Centre + Radius * FVector2D(FMath::Cos(A), FMath::Sin(A));
	const FVector2D Tangent(-FMath::Sin(A), FMath::Cos(A));
	const float H = Map->HeightAtEI(float(Target.X), float(Target.Y));
	const FVector2D Eye = Target - Tangent * 18.0;
	const FVector EyeUE(Eye.X * 100.0, -Eye.Y * 100.0, (H + 22.0) * 100.0);
	const FVector TargetUE(Target.X * 100.0, -Target.Y * 100.0, (H + 1.5) * 100.0);
	SetActorLocationAndRotation(EyeUE, (TargetUE - EyeUE).Rotation());
	if (OnTarget)
	{
		OnTarget(FVector(TargetUE.X, TargetUE.Y, H * 100.0));
	}
}

bool AEIBenchmark::AssetWorldReady() const
{
 const auto World=GetWorld();const auto Viewport=World?World->GetGameViewport():nullptr;
 const auto PC=World?World->GetFirstPlayerController():nullptr;
 return bPlayScene && Map && Map->GetWorld()==World && Map->HasActorBegunPlay() && Viewport && Viewport->GetWorld()==World && PC && PC->GetWorld()==World;
}
namespace EIBenchmarkAssets {
void Max(ei::asset_readiness::Snapshot& Out,const ei::asset_readiness::Snapshot& In)
{
 for(int ei::asset_readiness::Snapshot::* Field:{&ei::asset_readiness::Snapshot::shaders,&ei::asset_readiness::Snapshot::textures,&ei::asset_readiness::Snapshot::assets,&ei::asset_readiness::Snapshot::staticMeshes,&ei::asset_readiness::Snapshot::psoPrecompile,&ei::asset_readiness::Snapshot::psoPrecache,&ei::asset_readiness::Snapshot::psoCacheRemaining})Out.*Field=FMath::Max(Out.*Field,In.*Field);
 Out.asyncLoading|=In.asyncLoading;Out.shaderCompiling|=In.shaderCompiling;
}
TSharedRef<FJsonObject> Fields(const ei::asset_readiness::Snapshot& S)
{
 const auto J=MakeShared<FJsonObject>();J->SetNumberField(TEXT("shader_jobs"),S.shaders);J->SetNumberField(TEXT("texture_compilations"),S.textures);J->SetNumberField(TEXT("asset_compilations_total"),S.assets);J->SetNumberField(TEXT("static_mesh_compilations"),S.staticMeshes);J->SetNumberField(TEXT("streaming_wanted_resources"),S.streamingWanted);J->SetNumberField(TEXT("pso_precompile_tasks"),S.psoPrecompile);J->SetNumberField(TEXT("pso_precache_requests"),S.psoPrecache);J->SetNumberField(TEXT("pso_cache_precompiles_remaining"),S.psoCacheRemaining);J->SetBoolField(TEXT("async_loading"),S.asyncLoading);J->SetBoolField(TEXT("shader_manager_compiling"),S.shaderCompiling);J->SetBoolField(TEXT("observed_queues_idle"),S.observedQueuesIdle());return J;
}
TSharedRef<FJsonObject> StreamFields(const ei::asset_readiness::StreamSnapshot& S)
{
 const auto J=MakeShared<FJsonObject>();J->SetNumberField(TEXT("schema"),1);J->SetStringField(TEXT("scope"),TEXT("bounded_live_public_stream_resource_states"));
 J->SetBoolField(TEXT("membership_known"),S.membershipKnown);J->SetBoolField(TEXT("states_known"),S.statesKnown);J->SetBoolField(TEXT("known"),S.known());J->SetBoolField(TEXT("pending_idle"),S.idle());J->SetBoolField(TEXT("certified_empty"),S.certifiedEmpty());J->SetBoolField(TEXT("capped"),S.capped);
 J->SetNumberField(TEXT("candidates"),S.candidates);J->SetNumberField(TEXT("streamable_assets"),S.streamable);J->SetNumberField(TEXT("pending_assets"),S.pending);J->SetNumberField(TEXT("object_slots"),S.slots);J->SetNumberField(TEXT("slot_cap"),S.slotCap);J->SetNumberField(TEXT("candidate_cap"),S.candidateCap);
 J->SetNumberField(TEXT("membership_epoch"),double(S.epoch));J->SetNumberField(TEXT("observation_frame"),double(S.frame));J->SetStringField(TEXT("state_digest"),FString::Printf(TEXT("%016llx"),static_cast<unsigned long long>(S.digest)));
 J->SetNumberField(TEXT("scan_us"),S.scanUs);J->SetNumberField(TEXT("sample_us"),S.sampleUs);J->SetNumberField(TEXT("scan_count"),S.scans);J->SetNumberField(TEXT("sample_count"),S.samples);J->SetNumberField(TEXT("sample_total_us"),S.sampleTotalUs);J->SetNumberField(TEXT("sample_max_us"),S.sampleMaxUs);J->SetNumberField(TEXT("scan_max_us"),S.scanMaxUs);J->SetStringField(TEXT("reason"),UTF8_TO_TCHAR(S.reason));
 J->SetBoolField(TEXT("templates_excluded_by_linkstreaming_policy"),true);J->SetBoolField(TEXT("query_may_clear_cached_init_hint"),true);J->SetBoolField(TEXT("worker_wanted_observed"),false);J->SetBoolField(TEXT("gpu_completion_observed"),false);return J;
}

TSharedRef<FJsonObject> EventFields(const FEIStreamAssetInventory& Inventory)
{
 const auto J=MakeShared<FJsonObject>();const auto Ledger=Inventory.Events();check(Ledger);
 J->SetNumberField(TEXT("schema"),1);J->SetStringField(TEXT("scope"),TEXT("optin_measured_window_metadata_and_after_measurement_resource_state"));J->SetStringField(TEXT("classification_phase"),TEXT("after_measurement"));
 J->SetBoolField(TEXT("callback_metadata_only"),true);J->SetBoolField(TEXT("qualification_policy_changed"),false);J->SetBoolField(TEXT("timed_inventory_rescans_added"),false);J->SetBoolField(TEXT("gpu_completion_observed"),false);J->SetBoolField(TEXT("eligibility_at_callback_observed"),false);
 J->SetNumberField(TEXT("capacity"),double(Ledger->capacity));J->SetNumberField(TEXT("reserved"),double(Ledger->count()));J->SetNumberField(TEXT("overflow"),double(Ledger->overflow()));J->SetBoolField(TEXT("all_slots_published_without_overflow"),Ledger->complete());J->SetBoolField(TEXT("complete_epoch_bracket"),Inventory.EventHistoryComplete());J->SetBoolField(TEXT("event_window_closed"),!Ledger->enabled());
 J->SetBoolField(TEXT("event_window_started"),Inventory.EventsStartFrame()!=0);J->SetNumberField(TEXT("start_epoch"),double(Inventory.EventsStartEpoch()));J->SetNumberField(TEXT("end_epoch"),double(Inventory.EventsEndEpoch()));J->SetNumberField(TEXT("start_frame"),double(Inventory.EventsStartFrame()));J->SetNumberField(TEXT("end_frame"),double(Inventory.EventsEndFrame()));
 constexpr const TCHAR* TypeNames[]{TEXT("unknown"),TEXT("Texture2D"),TEXT("TextureCube"),TEXT("TextureRenderTarget2D"),TEXT("StaticMesh"),TEXT("SkeletalMesh"),TEXT("other_streamable_base")};
 const auto Totals=MakeShared<FJsonObject>();for(unsigned Type=0;Type<unsigned(ei::stream_events::Type::Count);++Type){const auto K=MakeShared<FJsonObject>();K->SetNumberField(TEXT("create"),Ledger->total(ei::stream_events::Type(Type),ei::stream_events::Kind::Create));K->SetNumberField(TEXT("delete"),Ledger->total(ei::stream_events::Type(Type),ei::stream_events::Kind::Delete));Totals->SetObjectField(TypeNames[Type],K);}J->SetObjectField(TEXT("class_metadata_totals"),Totals);
 TArray<TSharedPtr<FJsonValue>> Rows;unsigned Unpublished=0;
 for(std::size_t Index=0;Index<FMath::Min<uint64>(Ledger->count(),Ledger->capacity);++Index){
  ei::stream_events::Record Event;if(!Ledger->read(Index,Event)){++Unpublished;continue;}const auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("slot"),double(Index));R->SetNumberField(TEXT("epoch"),double(Event.epoch));R->SetNumberField(TEXT("object_index"),Event.index);R->SetStringField(TEXT("identity_token"),FString::Printf(TEXT("%016llx"),static_cast<unsigned long long>(Event.identity)));R->SetStringField(TEXT("kind"),Event.kind==ei::stream_events::Kind::Create?TEXT("create"):TEXT("delete"));R->SetStringField(TEXT("class_metadata"),TypeNames[unsigned(Event.type)]);
  const auto State=Inventory.ResolveEvent(Index);R->SetBoolField(TEXT("resolved_after_measurement"),State.resolved);R->SetStringField(TEXT("resolution_reason"),UTF8_TO_TCHAR(State.reason));
  if(State.resolved){R->SetStringField(TEXT("object_path"),State.name);R->SetStringField(TEXT("class_path"),State.className);R->SetStringField(TEXT("outer_path"),State.outer);R->SetBoolField(TEXT("template_object"),State.templateObject);R->SetBoolField(TEXT("is_streamable"),State.linked);R->SetBoolField(TEXT("supports_streaming"),State.supports);R->SetBoolField(TEXT("public_pending"),State.pending);R->SetNumberField(TEXT("requested_lods"),State.requested);R->SetNumberField(TEXT("resident_lods"),State.resident);R->SetNumberField(TEXT("max_lods"),State.maxLods);}
  Rows.Add(MakeShared<FJsonValueObject>(R));
 }
 J->SetNumberField(TEXT("unpublished_slots"),Unpublished);J->SetArrayField(TEXT("events"),Rows);return J;
}

}

void AEIBenchmark::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bActive)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	const double FrameMs = (FrameSeries ? FrameStep : Now - LastTime) * 1000.0;
	LastTime = Now;
	if (FirstFrameMs < 0.0)
	{
		FirstFrameMs = (Now - StartTime) * 1000.0;
	}
	if(bQualifyAssets && AssetGate.phase==ei::bench_assets::Phase::Invalid){Finish();return;}
	if (StillAt >= 0.0)
	{
		// The camera never moves, so the path tracer keeps accumulating.
		Place(StillAt * Seconds);
		++StillCount;
		if (StillCount == StillFrames)
		{
			FScreenshotRequest::RequestScreenshot(ShotPath.IsEmpty() ? FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("ei-still.png")) : ShotPath, false, false);
		}
		else if (StillCount > StillFrames + 3)
		{
			bActive = false;
			GLog->Flush();
			FPlatformMisc::RequestExit(true);
		}
		return;
	}
	UEIScriptSubsystem* Clock = UEIScriptSubsystem::Get(this);
	if (StartHour < 0.0f && Clock)
	{
		StartHour = Clock->WorldHour;
	}
	if(bQualifyAssets)
	{
		const auto Observation=EIAssetReadiness::Observe();const auto& Queues=Observation.Queues;
		StreamLast=StreamInventory?StreamInventory->Sample(Now,AssetGate.phase!=ei::bench_assets::Phase::Measuring):ei::asset_readiness::StreamSnapshot{};
		if(AssetSamples++==0){AssetBefore=Queues;StreamBefore=StreamLast;}
		if(!Queues.known())++AssetUnknownSamples;
		EIBenchmarkAssets::Max(AssetMax,Queues);
		const bool RouteWasStarted=AssetGate.routeStarted,CleanWasStarted=AssetGate.cleanStarted;const auto Previous=AssetGate.phase;
		const auto Action=AssetGate.observe(Now,GFrameCounter,Queues,AssetWorldReady(),StreamLast);
		if(!RouteWasStarted && AssetGate.routeStarted)AssetRouteHourStart=Clock?Clock->WorldHour:-1.0f;
		if(Previous==ei::bench_assets::Phase::Route && AssetGate.phase==ei::bench_assets::Phase::Clean)AssetRouteHourEnd=Clock?Clock->WorldHour:-1.0f;
		if(!CleanWasStarted && AssetGate.cleanStarted)AssetCleanHourStart=Clock?Clock->WorldHour:-1.0f;
		if(Action==ei::bench_assets::Event::ArmTrace)AssetCleanHourEnd=Clock?Clock->WorldHour:-1.0f;
		if(Action==ei::bench_assets::Event::Abort){Finish();return;}
		if(Action==ei::bench_assets::Event::ArmTrace && !bAssetTraceArmed)
		{
			bAssetTraceArmed=true;AssetTraceConfiguredWall=Now;
			TraceGate.configure(AssetTraceExpected,Warmup,Seconds,90.0,Now);
		}
		if(!bAssetTraceArmed)
		{
			// Untimed route/clean phase never writes world, animation or AI clocks.
			Place(AssetGate.routeTime);Elapsed=-Warmup;return;
		}
	}
	if(TraceGate.enabled())
	{
		using ei::bench_trace::Event;
		const bool CleanWarmup=!(GShaderCompilingManager && GShaderCompilingManager->GetNumRemainingJobs()>0) && FrameMs<=250.0 && (!bQualifyAssets || AssetGate.phase==ei::bench_assets::Phase::Armed);
		auto Action=TraceGate.observe(Now,GFrameCounter,EIBenchmarkTrace::CpuEnabled(),CleanWarmup);
		if(Action==Event::NeedStatus)
		{
			// Read-only console query precedes every READY, even when startup already matches.
			const bool StatusOk=GEngine && GLog && GEngine->Exec(GetWorld(),TEXT("Trace.Status"),*GLog);
			Action=TraceGate.confirmReady(FPlatformTime::Seconds(),GFrameCounter,EIBenchmarkTrace::CpuEnabled(),StatusOk);
		}
		if(Action==Event::Ready && bQualifyAssets)AssetWarmupHourStart=Clock?Clock->WorldHour:-1.0f;
		if(Action==Event::Ready)EIBenchmarkTrace::Marker(TEXT("EI_QUIET_READY"),TraceGate.readyWall,TraceGate.readyFrame,TraceGate.readyCpu,TraceGate.resets);
		if(Action==Event::Reset)EIBenchmarkTrace::Marker(TEXT("EI_QUIET_RESET"),FPlatformTime::Seconds(),GFrameCounter,EIBenchmarkTrace::CpuEnabled(),TraceGate.resets,TraceGate.reason);
		if(Action==Event::Abort){Finish();return;}
		if(Action==Event::Begin)
		{
			if(bQualifyAssets && StreamInventory)StreamInventory->BeginEvents();
			TraceChannelsStart=EIBenchmarkTrace::Channels();
			EIBenchmarkTrace::Marker(TEXT("EI_BENCH_MEASUREMENT_START"),TraceGate.startWall,TraceGate.startFrame,TraceGate.startCpu,TraceGate.resets);
			if(bQualifyAssets)
			{
				const auto BeginObservation=EIAssetReadiness::Observe();AssetAtStart=BeginObservation.Queues;
				AssetGate.beginMeasurement(Now,GFrameCounter);
				StreamAtStart=StreamInventory?StreamInventory->Sample(Now,false):ei::asset_readiness::StreamSnapshot{};
				AssetGate.observe(Now,GFrameCounter,AssetAtStart,AssetWorldReady(),StreamAtStart);
				EIBenchmarkAssets::Max(AssetMax,AssetAtStart);
				AssetWarmupHourEnd=Clock?Clock->WorldHour:-1.0f;
			}
			Elapsed=0.0;LastTime=Now;return; // boundary frame is warm-up; only following whole frames count
		}
		if(TraceGate.phase!=ei::bench_trace::Phase::Measuring)Elapsed=-Warmup;
	}
	if (Elapsed < 0.0 && GShaderCompilingManager && GShaderCompilingManager->GetNumRemainingJobs() > 0)
	{
		// Shaders still compiling in the background: hold the warm-up.
		ShaderWait += FrameMs / 1000.0;
		Elapsed = -Warmup;
		if (Clock)
		{
			Clock->WorldHour = StartHour;
		}
	}
	else if (Elapsed < 0.0 && FrameMs > 250.0)
	{
		// Shader compilation or streaming hitch: restart the full warm-up.
		Elapsed = -Warmup;
		if (Clock)
		{
			Clock->WorldHour = StartHour;
		}
	}
	else
	{
		Elapsed += FrameMs / 1000.0;
	}
	Place(FrameSeries && FrameHoldAt >= 0.0 ? FrameHoldAt * Seconds : FMath::Max(Elapsed, 0.0));
	if (Elapsed < 0.0)
	{
		return;
	}
	if (FrameSeries)
	{
		if (GSeriesFirstFrame == 0)
		{
			GSeriesFirstFrame = GFrameCounter;
		}
		FScreenshotRequest::RequestScreenshot(false);
	}
	WallMs += FrameMs;
	const int32 ShotCount = FParse::Param(FCommandLine::Get(), TEXT("EIGrassSweep")) ? 64 : 3;
	if (!ShotPath.IsEmpty() && ShotsTaken < ShotCount && Elapsed >= ShotsTaken * Seconds / ShotCount)
	{
		FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(ShotPath, TEXT("")) + FString::Printf(TEXT("_%d.png"), ShotsTaken), false, false);
		const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
		ShotHours.Add(Script ? Script->WorldHour : -1.0f);
		++ShotsTaken;
	}
	if (Frames.IsEmpty())
	{
		AEIGrass::ResetStreamStats(GetWorld());  // near grass streaming over the measured frames only
	}
	Frames.Add({FrameMs, FPlatformTime::ToMilliseconds(GGameThreadTime), FPlatformTime::ToMilliseconds(GRenderThreadTime),
		FPlatformTime::ToMilliseconds(GRHIThreadTime), FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0))});
	if (Elapsed >= Seconds)
	{
		Finish();
	}
}

static TSharedPtr<FJsonObject> Summary(TArray<double> V)
{
	V.Sort();
	double Total = 0;
	for (double X : V)
	{
		Total += X;
	}
	auto Pick = [&V](double Q) { return V.Num() ? V[FMath::Clamp(int32(Q * (V.Num() - 1)), 0, V.Num() - 1)] : 0.0; };
	TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
	O->SetNumberField(TEXT("mean"), V.Num() ? Total / V.Num() : 0.0);
	O->SetNumberField(TEXT("p50"), Pick(0.5));
	O->SetNumberField(TEXT("p95"), Pick(0.95));
	O->SetNumberField(TEXT("p99"), Pick(0.99));
	O->SetNumberField(TEXT("max"), V.Num() ? V.Last() : 0.0);
	return O;
}

void AEIBenchmark::Finish()
{
	bActive = false;
	CloseFrameSeries();
	TSharedPtr<FJsonObject> StreamEventReport;
	if(StreamInventory)StreamInventory->EndEvents();
	if(TraceGate.enabled())
	{
		TraceGate.finish(LastTime,GFrameCounter,EIBenchmarkTrace::CpuEnabled());TraceChannelsEnd=EIBenchmarkTrace::Channels();
		if(TraceGate.measurementStarted)EIBenchmarkTrace::Marker(TEXT("EI_BENCH_MEASUREMENT_END"),TraceGate.endWall,TraceGate.endFrame,TraceGate.endCpu,TraceGate.resets,TraceGate.reason);
	}
	if(bQualifyAssets)
	{
		const auto Observation=EIAssetReadiness::Observe();AssetAtEnd=Observation.Queues;EIBenchmarkAssets::Max(AssetMax,AssetAtEnd);
		StreamAtEnd=StreamInventory?StreamInventory->Sample(LastTime,false):ei::asset_readiness::StreamSnapshot{};
		if(AssetGate.phase==ei::bench_assets::Phase::Measuring)AssetGate.observe(LastTime,GFrameCounter,AssetAtEnd,AssetWorldReady(),StreamAtEnd);
		AssetGate.finish(LastTime,GFrameCounter);
		if(StreamInventory && StreamInventory->Events()){StreamInventory->Stop();StreamEventReport=EIBenchmarkAssets::EventFields(*StreamInventory);}
		StreamInventory.Reset();bInventoryStopped=true;const auto Clock=UEIScriptSubsystem::Get(this);AssetMeasureHourEnd=Clock?Clock->WorldHour:-1.0f;
	}
	TArray<double> FrameMs, GameMs, RenderMs, RhiMs, GpuMs;
	for (const FFrame& F : Frames)
	{
		FrameMs.Add(F.FrameMs);
		GameMs.Add(F.GameMs);
		RenderMs.Add(F.RenderMs);
		RhiMs.Add(F.RhiMs);
		GpuMs.Add(F.GpuMs);
	}
	TSharedPtr<FJsonObject> R = MakeShared<FJsonObject>();
	R->SetStringField(TEXT("engine"), TEXT("unreal"));
	R->SetStringField(TEXT("version"), FEngineVersion::Current().ToString());
	R->SetStringField(TEXT("build"), LexToString(FApp::GetBuildConfiguration()));
	R->SetStringField(TEXT("map"), MapName);
	// The objects the map's .mob placed: 0 is a bench of bare terrain (basegipat without bz1g's basecam).
	R->SetNumberField(TEXT("mob_objects"), Map && Map->MobData() ? double(Map->MobData()->objects.size()) : -1.0);
	R->SetStringField(TEXT("adapter"), GRHIAdapterName);
	R->SetStringField(TEXT("rhi"), GDynamicRHI ? GDynamicRHI->GetName() : TEXT(""));
	R->SetNumberField(TEXT("seconds"), Seconds);
	R->SetNumberField(TEXT("frames"), Frames.Num());
	R->SetNumberField(TEXT("fps"), WallMs > 0 ? Frames.Num() / (WallMs / 1000.0) : 0.0);
	R->SetNumberField(TEXT("first_frame_ms"), FirstFrameMs);
	R->SetStringField(TEXT("render_mode"), RenderMode);
	R->SetBoolField(TEXT("play_scene"), bPlayScene);
	R->SetNumberField(TEXT("shader_wait_s"), ShaderWait);
	if (SeriesFrames > 0)
	{
		R->SetNumberField(TEXT("series_frames"), SeriesFrames);
		R->SetNumberField(TEXT("series_resized"), SeriesResized);
	}
	UEIUnitMovement::AppendStats(GetWorld(), *R);
	UEIFigureComponent::AppendPoseStats(GetWorld(), *R);
	AEIGrass::AppendBenchStats(GetWorld(), *R);
	if (!ShotHours.IsEmpty())
	{
		TArray<TSharedPtr<FJsonValue>> Hours;
		for (float H : ShotHours)
		{
			Hours.Add(MakeShared<FJsonValueNumber>(H));
		}
		R->SetArrayField(TEXT("shot_hours"), Hours);
	}
	if (RenderMode == TEXT("pathtracing"))
	{
		R->SetNumberField(TEXT("path_samples_per_frame"), PathSamples);
		R->SetNumberField(TEXT("path_bounces"), PathBounces);
		R->SetBoolField(TEXT("path_denoiser"), bPathDenoise);
	}
	if (GEngine && GEngine->GameViewport)
	{
		FVector2D Size;
		GEngine->GameViewport->GetViewportSize(Size);
		TArray<TSharedPtr<FJsonValue>> Res;
		Res.Add(MakeShared<FJsonValueNumber>(Size.X));
		Res.Add(MakeShared<FJsonValueNumber>(Size.Y));
		R->SetArrayField(TEXT("resolution"), Res);
	}
	R->SetObjectField(TEXT("frame_ms"), Summary(FrameMs));
	R->SetObjectField(TEXT("game_thread_ms"), Summary(GameMs));
	R->SetObjectField(TEXT("render_thread_ms"), Summary(RenderMs));
	R->SetObjectField(TEXT("rhi_thread_ms"), Summary(RhiMs));
	R->SetObjectField(TEXT("gpu_ms"), Summary(GpuMs));
	if(TraceGate.enabled())
	{
		const auto Gate=MakeShared<FJsonObject>();
		Gate->SetNumberField(TEXT("schema"),1);Gate->SetBoolField(TEXT("expected_cpu"),TraceGate.expected==1);
		Gate->SetStringField(TEXT("status"),TraceGate.phase==ei::bench_trace::Phase::Complete?TEXT("complete"):TEXT("invalid"));
		Gate->SetBoolField(TEXT("valid"),TraceGate.valid && TraceGate.phase==ei::bench_trace::Phase::Complete);Gate->SetStringField(TEXT("reason"),UTF8_TO_TCHAR(TraceGate.reason));
		Gate->SetBoolField(TEXT("readiness_observed"),TraceGate.readyObserved);Gate->SetBoolField(TEXT("status_query_succeeded"),TraceGate.statusSucceeded);
		Gate->SetNumberField(TEXT("readiness_wall_s"),TraceGate.readyWall);Gate->SetNumberField(TEXT("readiness_frame"),double(TraceGate.readyFrame));Gate->SetBoolField(TEXT("actual_cpu_at_readiness"),TraceGate.readyCpu);
		Gate->SetNumberField(TEXT("measurement_start_wall_s"),TraceGate.startWall);Gate->SetNumberField(TEXT("start_frame"),double(TraceGate.startFrame));Gate->SetBoolField(TEXT("start_cpu"),TraceGate.startCpu);
		Gate->SetNumberField(TEXT("measurement_end_wall_s"),TraceGate.endWall);Gate->SetNumberField(TEXT("end_frame"),double(TraceGate.endFrame));Gate->SetBoolField(TEXT("end_cpu"),TraceGate.endCpu);
		Gate->SetNumberField(TEXT("configured_warmup_s"),TraceGate.configuredWarmup);Gate->SetNumberField(TEXT("completed_clean_warmup_s"),TraceGate.completedWarmup);
		Gate->SetNumberField(TEXT("configured_measurement_s"),TraceGate.duration);Gate->SetNumberField(TEXT("measured_state_mismatches"),TraceGate.mismatches);Gate->SetNumberField(TEXT("reset_count"),TraceGate.resets);
		Gate->SetStringField(TEXT("active_channels_start"),TraceChannelsStart);Gate->SetStringField(TEXT("active_channels_end"),TraceChannelsEnd);
		R->SetObjectField(TEXT("trace_gate"),Gate);
	}
	if(StreamEventReport)R->SetObjectField(TEXT("asset_stream_events"),StreamEventReport);
	if(bQualifyAssets)
	{
		const auto Q=MakeShared<FJsonObject>();Q->SetNumberField(TEXT("schema"),2);Q->SetStringField(TEXT("scope"),TEXT("known_cpu_queues_public_stream_states_and_untimed_route_only"));
		const bool Complete=AssetGate.phase==ei::bench_assets::Phase::Complete && TraceGate.phase==ei::bench_trace::Phase::Complete && TraceGate.valid;
		Q->SetBoolField(TEXT("valid"),Complete && AssetGate.valid);Q->SetStringField(TEXT("status"),Complete?TEXT("complete"):TEXT("invalid"));Q->SetStringField(TEXT("reason"),UTF8_TO_TCHAR(AssetGate.valid?TraceGate.reason:AssetGate.reason));
		Q->SetStringField(TEXT("last_block_reason"),UTF8_TO_TCHAR(AssetGate.lastBlockReason));Q->SetNumberField(TEXT("last_block_wall_s"),AssetGate.lastBlockWall);Q->SetNumberField(TEXT("last_block_frame"),double(AssetGate.lastBlockFrame));
		Q->SetBoolField(TEXT("route_samples_are_camera_requests"),true);Q->SetBoolField(TEXT("presented_route_views_observed"),false);
		Q->SetNumberField(TEXT("asset_deadline_s"),AssetGate.timeout);Q->SetNumberField(TEXT("trace_configured_wall_s"),AssetTraceConfiguredWall);
		Q->SetNumberField(TEXT("route_period_s"),AssetGate.routeSeconds);Q->SetNumberField(TEXT("route_logical_s"),AssetGate.routeTime);Q->SetNumberField(TEXT("route_samples"),AssetGate.routeSamples);Q->SetNumberField(TEXT("route_max_step_s"),AssetGate.routeStepMax);
		Q->SetNumberField(TEXT("route_start_wall_s"),AssetGate.routeStartWall);Q->SetNumberField(TEXT("route_end_wall_s"),AssetGate.routeEndWall);Q->SetNumberField(TEXT("route_start_frame"),double(AssetGate.routeStartFrame));Q->SetNumberField(TEXT("route_end_frame"),double(AssetGate.routeEndFrame));
		Q->SetNumberField(TEXT("clean_required_s"),AssetGate.cleanSeconds);Q->SetNumberField(TEXT("clean_since_wall_s"),AssetGate.cleanSince);Q->SetNumberField(TEXT("asset_ready_wall_s"),AssetGate.armedWall);Q->SetNumberField(TEXT("asset_ready_frame"),double(AssetGate.armedFrame));
		Q->SetBoolField(TEXT("streaming_wanted_observable"),false);Q->SetBoolField(TEXT("streaming_generation_observable"),false);Q->SetStringField(TEXT("stream_freshness_basis"),TEXT("stable_public_state_and_distinct_game_thread_frames"));
		Q->SetBoolField(TEXT("certified_empty_streaming"),AssetGate.streamEmpty);Q->SetNumberField(TEXT("distinct_public_stream_frames"),AssetGate.streamingUpdates);Q->SetNumberField(TEXT("clean_resets"),AssetGate.cleanResets);Q->SetNumberField(TEXT("measured_activity_samples"),AssetGate.measureActivity);
		Q->SetObjectField(TEXT("stream_before"),EIBenchmarkAssets::StreamFields(StreamBefore));Q->SetObjectField(TEXT("stream_start"),EIBenchmarkAssets::StreamFields(StreamAtStart));Q->SetObjectField(TEXT("stream_end"),EIBenchmarkAssets::StreamFields(StreamAtEnd));Q->SetObjectField(TEXT("stream_last"),EIBenchmarkAssets::StreamFields(StreamLast));Q->SetBoolField(TEXT("inventory_unregistered_before_exit"),bInventoryStopped);

		Q->SetNumberField(TEXT("observations"),AssetSamples);Q->SetNumberField(TEXT("unknown_observations"),AssetUnknownSamples);Q->SetObjectField(TEXT("before"),EIBenchmarkAssets::Fields(AssetBefore));Q->SetObjectField(TEXT("measurement_start"),EIBenchmarkAssets::Fields(AssetAtStart));Q->SetObjectField(TEXT("measurement_end"),EIBenchmarkAssets::Fields(AssetAtEnd));Q->SetObjectField(TEXT("max_observed"),EIBenchmarkAssets::Fields(AssetMax));
		Q->SetNumberField(TEXT("route_hour_start"),AssetRouteHourStart);Q->SetNumberField(TEXT("route_hour_end"),AssetRouteHourEnd);Q->SetNumberField(TEXT("clean_hour_start"),AssetCleanHourStart);Q->SetNumberField(TEXT("clean_hour_end"),AssetCleanHourEnd);Q->SetNumberField(TEXT("trace_warmup_hour_start"),AssetWarmupHourStart);Q->SetNumberField(TEXT("measurement_hour_start"),AssetWarmupHourEnd);Q->SetNumberField(TEXT("measurement_hour_end"),AssetMeasureHourEnd);
		Q->SetBoolField(TEXT("new_route_writes_clocks"),false);Q->SetBoolField(TEXT("legacy_warmup_can_reset_world_hour"),true);Q->SetBoolField(TEXT("global_gpu_completion_observed"),false);Q->SetBoolField(TEXT("global_rt_pso_and_blas_completion_observed"),false);
		TArray<TSharedPtr<FJsonValue>> AmbientRows;
		for(TActorIterator<AEIAmbientLife> It(GetWorld());It;++It){const auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("actor"),It->GetPathName());Row->SetStringField(TEXT("scope"),TEXT("cumulative_since_setup_including_untimed_route_and_warmup"));Row->SetNumberField(TEXT("active_particles"),It->Particles);Row->SetNumberField(TEXT("admission_rebuilds"),It->Rebuilds);Row->SetNumberField(TEXT("section_creates"),It->ParticleGeometryCreates);Row->SetNumberField(TEXT("section_updates"),It->ParticleGeometryUpdates);Row->SetNumberField(TEXT("vertex_uploads_requested"),double(It->ParticleVerticesRequested));Row->SetNumberField(TEXT("admission_and_gt_build_ms"),It->BuildMs);Row->SetBoolField(TEXT("gpu_update_completion_observed"),false);AmbientRows.Add(MakeShared<FJsonValueObject>(Row));}
		R->SetArrayField(TEXT("ambient_particle_buffers"),AmbientRows);
		R->SetObjectField(TEXT("asset_qualification"),Q);
	}
	// Read-only queue snapshot; not a GPU completion or readiness barrier.
	if (FParse::Param(FCommandLine::Get(), TEXT("EIBenchAssetReadiness")))
	{
		R->SetObjectField(TEXT("asset_readiness"), EIAssetReadiness::Capture());
	}
	// Explicit diagnostic opt-in, after Frames/WallMs were finalized. No per-frame
	// instrumentation, mutation of queries, registration or scheduler settings.
	if (FParse::Param(FCommandLine::Get(), TEXT("EISightPopulation")))
	{
		R->SetObjectField(TEXT("sight_population"), EISightDiagnostics::Capture(GetWorld()));
	}
	// Optional effective-state evidence, strictly after sampled times/counters.
	// Getter-only: this must not select a preset, restore settings or clear stats.
	if (FParse::Param(FCommandLine::Get(), TEXT("EIPresetTelemetry")))
	{
		const auto State = MakeShared<FJsonObject>();
		State->SetStringField(TEXT("capture_phase"), TEXT("after_timing"));
		EIPTPresets::Fields(GetWorld(), *State);
		EIRenderLighting::Fields(*State); // includes actual DLSS/RR state
		TArray<TSharedPtr<FJsonValue>> Reconstruction;
		for (const TCHAR* Name : {TEXT("r.ScreenPercentage"), TEXT("r.TemporalAA.Upscaler"), TEXT("r.TemporalAA.Upsampling"), TEXT("r.NGX.DLSS.Enable"), TEXT("r.NGX.DLSS.DenoiserMode"), TEXT("r.Shadow.Denoiser"), TEXT("r.Lumen.Reflections.ScreenSpaceReconstruction"), TEXT("r.Lumen.Reflections.Temporal"), TEXT("r.Lumen.Reflections.BilateralFilter"), TEXT("r.Lumen.Reflections.ExportHitT"), TEXT("r.SampledLighting.Denoiser")})
		{
			const FString CVarName = Name;
			if (CVarName.StartsWith(TEXT("r.NGX.")) && !State->GetBoolField(TEXT("dlss_supported"))) continue;
			if (CVarName.StartsWith(TEXT("r.SampledLighting.")) && !State->GetBoolField(TEXT("sampled_lighting_supported"))) continue;
			const IConsoleVariable* Value = IConsoleManager::Get().FindConsoleVariable(Name);
			if (!Value || Value->TestFlags(ECVF_Unregistered) || Value->TestFlags(ECVF_CreatedFromIni)) continue;
			const auto Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("name"), Name); Row->SetStringField(TEXT("value"), Value->GetString()); Row->SetNumberField(TEXT("flags"), uint32(Value->GetFlags()));
			Reconstruction.Add(MakeShared<FJsonValueObject>(Row));
		}
		State->SetArrayField(TEXT("reconstruction_cvars"), Reconstruction);
		R->SetObjectField(TEXT("preset_state"), State);
	}
	TSharedPtr<FJsonObject> Load = MakeShared<FJsonObject>();
	for (const auto& [Key, Value] : Map->Stats)
	{
		Load->SetNumberField(Key, Value);
	}
	R->SetObjectField(TEXT("load"), Load);
	FString Text;
	TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	FJsonSerializer::Serialize(R.ToSharedRef(), Writer);
	FFileHelper::SaveStringToFile(Text, *OutPath);
	UE_LOG(LogEIBench, Display, TEXT("EI_BENCH %s"), *Text);
	// The results are on disk; editor -game shutdown can stall in DDC maintenance.
	GLog->Flush();
	FPlatformMisc::RequestExit(true);
}
