// CL-603: the launcher's optional graphics check uses the game's own SDK queries.
// It never runs in an ordinary game. A real rendered viewport is required; no
// timer-only or NullRHI success, and no claim that this is a scene benchmark.
#include "CoreMinimal.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/CoreDelegates.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "RHI.h"
#include "DynamicRHI.h"
#include "RHIGlobals.h"
#include "EIAtomicFile.h"
#include "EIDlss.h"
#include "EIDlssFG.h"
#include "EIFsr.h"
#include "EIPTPresets.h"
#include "EIShaderWarmup.h"

namespace EILauncherProbe
{
FString Output;
TWeakObjectPtr<UWorld> ProbeWorld;
FDelegateHandle DrawHandle;
bool Finished = false;
int32 Frames = 0;
double Started = 0;

void Finish(bool Drawn, const FString& Error)
{
	if (Finished) return;
	Finished = true;
	UGameViewportClient::OnViewportRendered().Remove(DrawHandle);
	auto Out = MakeShared<FJsonObject>();
	Out->SetNumberField(TEXT("protocol"), 1);
	Out->SetBoolField(TEXT("ok"), Drawn);
	Out->SetBoolField(TEXT("drawn"), Drawn);
	Out->SetNumberField(TEXT("rendered_frames"), Frames);
	Out->SetStringField(TEXT("error"), Error);
	Out->SetStringField(TEXT("adapter"), GRHIAdapterName);
	Out->SetStringField(TEXT("driver"), GRHIAdapterUserDriverVersion);
	Out->SetStringField(TEXT("api"), GDynamicRHI ? GDynamicRHI->GetName() : TEXT("none"));
	Out->SetNumberField(TEXT("vendor_id"), GRHIVendorId);
	Out->SetNumberField(TEXT("device_id"), GRHIDeviceId);
	if (Drawn)
	{
		// These are the same capability rules the in-game options screen calls.
		EIDlss::Fields(*Out);
		EIDlssFG::Fields(*Out);
		EIFsr::Fields(*Out);
		Out->SetBoolField(TEXT("path_tracing"), EIPTPresets::CapabilityBlock(ProbeWorld.Get()) == nullptr);
		const auto Nvidia = EIDlssFG::Facts();
		Out->SetBoolField(TEXT("nvidia_fg"), Nvidia.engine && Nvidia.sr && Nvidia.fg && Nvidia.reflex && !Nvidia.runtimeError);
	}
	FString Text;
	FJsonSerializer::Serialize(Out, TJsonWriterFactory<>::Create(&Text));
	const bool Written = EIAtomicFile::WriteString(Output, Text);
	UE_LOG(LogTemp, Display, TEXT("EILauncherProbe: %s (%d rendered frames), report %s"), Drawn ? TEXT("ready") : TEXT("failed"), Frames, Written ? TEXT("saved") : TEXT("write failed"));
	// CL-614: the launcher waits for this process to exit (120 s) before it reads the report, and an ordinary
	// shutdown waited up to 100 s on pipeline work still queued. The probe profile is thrown away, so once the
	// report is on disk nothing is left to save: end the process at once (the forced exit flushes the log).
	FPlatformMisc::RequestExitWithStatus(Written, Drawn && Written ? 0 : 1);
}

const FDelayedAutoRegisterHelper Hook(EDelayedRegisterRunPhase::PreObjectSystemReady, []
{
	if (!FParse::Value(FCommandLine::Get(), TEXT("EILauncherProbe="), Output) || Output.IsEmpty()) return;
	Started = FPlatformTime::Seconds();
	FWorldDelegates::OnPostWorldInitialization.AddLambda([](UWorld* World, const UWorld::InitializationValues)
	{
		if (!World || !World->IsGameWorld() || Finished) return;
		// Standalone startup creates a dummy game world before loading the map.
		// Follow the newest real game world even while the old one awaits GC.
		ProbeWorld = World;
		UGameViewportClient::OnViewportRendered().Remove(DrawHandle);
		DrawHandle = UGameViewportClient::OnViewportRendered().AddLambda([](FViewport* Viewport)
		{
			const UWorld* World = ProbeWorld.Get();
			const UGameViewportClient* Client = World ? World->GetGameViewport() : nullptr;
			if (Finished || !World || !World->HasBegunPlay() || !Client || Client->Viewport != Viewport || Client->bDisableWorldRendering ||
				!Viewport || Viewport->GetSizeXY().GetMin() <= 0 || GUsingNullRHI || EIShaderWarmup::Active()) return;
			if (++Frames >= 8) Finish(true, TEXT(""));
		});
	});
	FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
	{
		if (!Finished && FPlatformTime::Seconds() - Started > 90.0) Finish(false, TEXT("The graphics check did not render a viewport within 90 seconds."));
		return !Finished;
	}));
	FCoreDelegates::OnEnginePreExit.AddLambda([]
	{
		if (!Finished) Finish(false, TEXT("The graphics process ended before rendering a viewport."));
	});
});
}
