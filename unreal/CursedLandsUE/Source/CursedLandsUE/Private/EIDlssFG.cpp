#include "EIDlssFG.h"
#include "EIDlss.h"
#include "EIFsr.h"
#include "EIOptions.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Framework/Application/SlateApplication.h"
#if EI_WITH_DLSSG
#include "StreamlineLibraryDLSSG.h"
#include "StreamlineLibraryReflex.h"
#endif

namespace EIDlssFG
{
namespace
{
bool bDlssgGenerating = false;
bool bGeneratedThisSession = false;
FString LastBlockers;
#if EI_WITH_DLSSG
bool bReflexOwned = false;
bool bRuntimeError = false;
ei::dlssg::Watch Watchdog;
double ReleaseReflexAfter = 0.0;
FViewport* LastViewport = nullptr;
FIntPoint LastSize = FIntPoint::ZeroValue;
double EnableAfter = 0.0;
double NextWindowFix = 0.0;
constexpr double ViewportSettleSeconds = 0.25;
// CL-643 test switch (development builds): the watchdog sees no generated present until its first stall, so a live
// run in a still view goes through the stall, the held state and the timed retry (test_unreal_frame_generation_toggle).
bool PresentsHiddenForTest()
{
#if UE_BUILD_SHIPPING
	return false;
#else
	static const bool bHide = FParse::Param(FCommandLine::Get(), TEXT("EIDlssgHidePresentsUntilStall"));
	static bool bStalled = false;  // the count itself goes back to 0 once generation works again (CL-665)
	bStalled |= Watchdog.stalls > 0;
	return bHide && !bStalled;
#endif
}

void ApplyMode(bool bOn, const FString& Why)
{
	if (bOn == bDlssgGenerating) return;
	bDlssgGenerating = bOn;
	bGeneratedThisSession |= bOn;
	UE_LOG(LogTemp, Display, TEXT("EIDlssFG: frame generation %s%s"), bOn ? TEXT("on") : TEXT("off:"), *Why);
	if (bOn)
	{
		// The plugin asserts on transient status failures. The presentation watchdog
		// below disables generation when the runtime cannot produce frames.
		if (IConsoleVariable* Check = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Streamline.DLSSG.CheckStatusPerFrame")))
			Check->Set(0, EConsoleVariableFlags(Check->GetFlags() & ECVF_SetByMask));
		UStreamlineLibraryDLSSG::SetDLSSGMode(EStreamlineDLSSGMode::On2X);
		ei::dlssg::start(Watchdog, FPlatformTime::Seconds());
	}
	else
	{
		UStreamlineLibraryDLSSG::SetDLSSGMode(EStreamlineDLSSGMode::Off);
		ReleaseReflexAfter = FPlatformTime::Seconds() + ViewportSettleSeconds;
	}
}
#endif

ei::dlssg::Block DlssFGSupportBlock()
{
	return ei::dlssg::block(Facts(), EIOptions::Get("rtx_upscaling"));
}

// RtxGraphics._process: the option, its reason, then FsrGraphics.campaign_gate's view (pause,
// focus, menus, loading, movies). Applied only when the answer changes, at a frame boundary.
// CL-163: losing focus in exclusive fullscreen turns the swap chain windowed outside the game's frame. The gate
// below sees the lost focus only at the next frame's start, and Streamline's asynchronous DLSS-G present could meet
// the windowed swap chain first; its retry failed with DXGI_ERROR_INVALID_CALL, which the plugin treats as fatal.
// Generation now stops when the deactivation message arrives; the gate brings it back once focus returns.
void StopOnDeactivation(bool bActive)
{
	if (!bActive && bDlssgGenerating) SuspendForViewportChange();
}

void TickGate()
{
	static bool bActivationHooked = false;
	if (!bActivationHooked && FSlateApplication::IsInitialized())
	{
		bActivationHooked = true;
		FSlateApplication::Get().OnApplicationActivationStateChanged().AddStatic(&StopOnDeactivation);
	}
#if EI_WITH_DLSSG
	const bool bRequested = EIOptions::Get("rtx_frame_generation") > 0;
	if (!bRequested && !bRuntimeError) ei::dlssg::turnedOff(Watchdog);
	if (!bRequested && !bDlssgGenerating && !bReflexOwned) return;
	ei::fsr::Gate Gate = EIFsr::ViewGate();
	Gate.option = bRequested;
	Gate.supported = DlssFGSupportBlock() == ei::dlssg::Block::None;
	Gate.swapchain = !EIFsr::SwapChainActive();
	FString Why;
	for (const std::string& Blocker : ei::fsr::blockers(Gate)) Why += FString(TEXT(" ")) + UTF8_TO_TCHAR(Blocker.c_str());
	UGameViewportClient* Client = GEngine ? GEngine->GameViewport.Get() : nullptr;
	FViewport* Viewport = Client ? Client->Viewport : nullptr;
	const FIntPoint Size = Viewport ? Viewport->GetSizeXY() : FIntPoint::ZeroValue;
	const double Now = FPlatformTime::Seconds();
	const bool bNeedsReflex = bRequested && Gate.supported && Gate.swapchain;
	if (bNeedsReflex && UStreamlineLibraryReflex::GetReflexMode() == EStreamlineReflexMode::Off)
	{
		UStreamlineLibraryReflex::SetReflexMode(EStreamlineReflexMode::Enabled);
		bReflexOwned = UStreamlineLibraryReflex::GetReflexMode() != EStreamlineReflexMode::Off;
		// Streamline submits Reflex options during the engine's subsequent tick.
		EnableAfter = Now + ViewportSettleSeconds;
	}
	// CL-163: never in exclusive fullscreen (ei::options::windowMode). A window still exclusive here (a launch with the
	// stored mode, or a mode change in flight) is moved to borderless and generation waits for it.
	const bool bExclusive = EIOptions::ActualWindowMode() == 1;
	// UPS-db36c3c: only where generation can run; elsewhere the stored choice leaves exclusive fullscreen alone.
	if (bExclusive && bRequested && Gate.supported && EIOptions::Get("display_mode") == 1 && Now >= NextWindowFix)
	{
		NextWindowFix = Now + 2.0;
		EIOptions::ApplyDisplayMode(1);
		EIOptions::ApplyResolution();
	}
	if (bExclusive && Why.IsEmpty()) Why = TEXT(" exclusive fullscreen");
	const bool bReady = ei::fsr::generates(Gate) && Size.X > 0 && Size.Y > 0 && !bExclusive
		&& UStreamlineLibraryReflex::GetReflexMode() != EStreamlineReflexMode::Off;
	const bool bResized = LastViewport != Viewport || LastSize != Size;
	if (!bReady || bResized)
	{
		EnableAfter = Now + ViewportSettleSeconds;
		// UPS-72d1cea: a gate block or a resize retries generation held after a stall.
		ei::dlssg::viewChanged(Watchdog, bResized);
	}
	LastViewport = Viewport;
	LastSize = Size;
	// CL-643: a still view never changes, so a held stall is also retried after a while.
	if (ei::dlssg::retryDue(Watchdog, Now)) UE_LOG(LogTemp, Display, TEXT("EIDlssFG: retrying frame generation after a stall (%d)"), Watchdog.stalls);
	bool bOn = bReady && !Watchdog.held && Now >= EnableAfter;
	// Streamline also stops generating without an error, and a long hitch is one frame: ei::dlssg::observe counts
	// rendered frames and seconds, and only repeated stalls at one size are a runtime failure.
	if (bOn && bDlssgGenerating && ei::dlssg::observe(Watchdog, PresentedFps() > 0.0f && !PresentsHiddenForTest(), Now))
	{
		bOn = false;
		bRuntimeError = ei::dlssg::failed(Watchdog);
		Why = bRuntimeError ? TEXT(" Streamline did not present generated frames") : TEXT(" no generated frames, retrying shortly");
	}
	if (!bOn && Watchdog.held && Why.IsEmpty()) Why = TEXT(" held after a stall, retrying shortly");
	if (!bOn && Why.IsEmpty()) Why = TEXT(" viewport or Reflex settling");
	LastBlockers = Why.TrimStart();
	ApplyMode(bOn, Why);
	if ((!bNeedsReflex || bRuntimeError) && bReflexOwned && Now >= ReleaseReflexAfter)
	{
		if (UStreamlineLibraryReflex::GetReflexMode() == EStreamlineReflexMode::Enabled)
			UStreamlineLibraryReflex::SetReflexMode(EStreamlineReflexMode::Off);
		bReflexOwned = false;
	}
#endif
}

const FDelayedAutoRegisterHelper DlssFgStartupHook(EDelayedRegisterRunPhase::PreObjectSystemReady, []
{
	FCoreDelegates::OnBeginFrame.AddStatic(&TickGate);
});
}

ei::dlssg::Facts Facts()
{
	ei::dlssg::Facts F;
#if EI_WITH_DLSSG
	F.engine = true;
	F.sr = EIDlss::Supported();
	F.fg = UStreamlineLibraryDLSSG::IsDLSSGModeSupported(EStreamlineDLSSGMode::On2X);
	F.reflex = UStreamlineLibraryReflex::IsReflexSupported();
	F.runtimeError = bRuntimeError;
#endif
	return F;
}

const TCHAR* SelectionBlock(int32 DlssQuality)
{
	if (DlssQuality < 0) DlssQuality = EIOptions::Get("rtx_upscaling");
	switch (ei::dlssg::block(Facts(), DlssQuality))
	{
	case ei::dlssg::Block::Unavailable: return TEXT("This build does not include NVIDIA DLSS.");
	case ei::dlssg::Block::NeedSr: return TEXT("DLSS is unavailable on this GPU or driver, or its runtime could not be loaded.");
	case ei::dlssg::Block::NeedFg: return TEXT("Frame generation is unavailable. Check GPU compatibility, the driver and Windows GPU scheduling.");
	case ei::dlssg::Block::FailedFg: return TEXT("Frame generation stopped after a runtime error. Restart the game to retry.");
	case ei::dlssg::Block::EnableSr: return TEXT("Select DLSS or DLAA first.");
	default: break;
	}
	if (EIFsr::SwapChainActive()) return TEXT("Turn off AMD FSR frame generation and restart to use DLSS frame generation.");
	return nullptr;
}

bool Generating() {return bDlssgGenerating;}

bool GeneratedThisSession() {return bGeneratedThisSession;}

bool CanGenerate() {return DlssFGSupportBlock() == ei::dlssg::Block::None;}

void SuspendForViewportChange()
{
#if EI_WITH_DLSSG
	EnableAfter = FPlatformTime::Seconds() + ViewportSettleSeconds;
	ApplyMode(false, TEXT(" viewport change"));
#endif
}

float PresentedFps(int32* FrameCount)
{
	int32 FramesPresented = 0;
	float Fps = 0.0f;
#if EI_WITH_DLSSG
	if (Generating()) UStreamlineLibraryDLSSG::GetDLSSGFrameTiming(Fps, FramesPresented);
#endif
	if (FrameCount) *FrameCount = FramesPresented;
	return FramesPresented > 1 && FMath::IsFinite(Fps) && Fps > 0.0f ? Fps : -1.0f;
}

void Fields(FJsonObject& Out)
{
	const ei::dlssg::Facts F = Facts();
	Out.SetBoolField(TEXT("dlssg_engine"), F.engine);
	Out.SetBoolField(TEXT("dlssg_supported"), F.fg);
	Out.SetBoolField(TEXT("dlssg_reflex_supported"), F.reflex);
	Out.SetBoolField(TEXT("dlssg_generating"), bDlssgGenerating);
	Out.SetNumberField(TEXT("option_rtx_frame_generation"), EIOptions::Get("rtx_frame_generation"));
	const TCHAR* Block = SelectionBlock();
	Out.SetStringField(TEXT("dlssg_block"), Block ? Block : TEXT(""));
	Out.SetStringField(TEXT("dlssg_blockers"), LastBlockers);
	int32 FramesPresented = 0;
	const float Fps = PresentedFps(&FramesPresented);
#if EI_WITH_DLSSG
	Out.SetNumberField(TEXT("dlssg_mode"), int32(UStreamlineLibraryDLSSG::GetDLSSGMode()));
	Out.SetNumberField(TEXT("dlssg_reflex_mode"), int32(UStreamlineLibraryReflex::GetReflexMode()));
#endif
	Out.SetNumberField(TEXT("dlssg_frames_presented"), FramesPresented);
	Out.SetNumberField(TEXT("dlssg_presented_fps"), Fps);
}
}
