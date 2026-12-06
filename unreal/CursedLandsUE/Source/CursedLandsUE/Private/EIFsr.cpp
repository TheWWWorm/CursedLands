#include "EIFsr.h"
#include "RHITypes.h"
#include "Fonts/SlateFontInfo.h"
#include "EICameraPawn.h"
#include "EICamp.h"
#include "EIDlss.h"
#include "EIBriefings.h"
#include "EIHUD.h"
#include "EICampaignViewController.h"
#include "EILoadingScreen.h"
#include "EIMovieSubsystem.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIShaderWarmup.h"
#include "EIText.h"
#include "EITravelMap.h"
#include "EIUnit.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "ImageUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "RHI.h"
#include "RenderingThread.h"
#include "Rendering/SlateRenderer.h"
#include "Slate/SlateViewportProvider.h"
#if EI_WITH_FSR
#include "Windows/WindowsHWrapper.h"
#include "FFXFrameInterpolationModule.h"
#include "IFFXFrameInterpolation.h"
#include "ffx_api.h"
#include "ffx_upscale.h"
#include "ffx_framegeneration.h"
#endif

namespace EIFsr
{
namespace
{
IConsoleVariable* FsrVariable(const TCHAR* Name) { return IConsoleManager::Get().FindConsoleVariable(Name); }
#if EI_WITH_FSR
// The ini's project settings outrank a plain game setting (EIGraphicsSettings::detail::SetOwned).
void FsrSetOwned(const TCHAR* Name, float Wanted)
{
	auto* V = FsrVariable(Name);
	if (!V || V->TestFlags(ECVF_Unregistered) || V->GetFloat() == Wanted) return;
	V->Set(Wanted, EConsoleVariableFlags(FMath::Max(uint32(ECVF_SetByGameSetting), uint32(V->GetFlags() & ECVF_SetByMask))));
}
struct FFsrPrevious
{
	bool bSaved = false;
	float Percentage = 100;
	int32 Upscaler = 1, Upsampling = 1, Method = 4;
};
FFsrPrevious FsrPrevious;
bool bGenerating = false;
ei::fsr::FramesState FramesRequest;  // the request the adapter last wrote
bool bFactsKnown = false;
ei::fsr::Facts Known;
FString VersionsFound;

bool PluginLoaded() { return FModuleManager::Get().IsModuleLoaded(TEXT("FFXFrameInterpolation")) && FModuleManager::Get().IsModuleLoaded(TEXT("FFXD3D12Backend")); }

// The SDK's own list of what this device can run: FSR 4 shows up only on hardware that has it.
void AddVersions(PfnFfxQuery Query, void* Device, uint64_t Effect, bool& Three, bool& Four)
{
	uint64_t Count = 0;
	ffxQueryDescGetVersions Desc = {};
	Desc.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
	Desc.createDescType = Effect;
	Desc.device = Device;
	Desc.outputCount = &Count;
	if (Query(nullptr, &Desc.header) != FFX_API_RETURN_OK || !Count) return;
	TArray<uint64_t> Ids;
	TArray<const char*> Names;
	Ids.SetNumZeroed(int32(Count));
	Names.SetNumZeroed(int32(Count));
	Desc.versionIds = Ids.GetData();
	Desc.versionNames = Names.GetData();
	if (Query(nullptr, &Desc.header) != FFX_API_RETURN_OK) return;
	for (int32 I = 0; I < int32(Count); ++I)
	{
		const FString Name = Names[I] ? UTF8_TO_TCHAR(Names[I]) : TEXT("");
		VersionsFound += (VersionsFound.IsEmpty() ? TEXT("") : TEXT(" ")) + Name;
		Three |= Name.StartsWith(TEXT("3."));
		Four |= Name.StartsWith(TEXT("4."));
	}
}
#endif

// -EIFsrShots=<folder> -EIFsrShotAt=<seconds>: the next back buffers as they are presented, for
// looking at generated frames (the first of an engine frame's two passes, the real one second).
FString ShotFolder;
double ShotAt = 0;
int32 ShotsLeft = 0;
uint64 ShotFrame = 0;
int32 ShotPass = 0;
void ShootBackBuffer(SWindow&, ISlateViewportProvider& Viewport)
{
	FRHITexture* Back = Viewport.GetBackBufferResource();
	if (!Back || FPlatformTime::Seconds() < ShotAt) return;
	if (ShotFrame != GFrameCounterRenderThread)
	{
		ShotFrame = GFrameCounterRenderThread;
		ShotPass = 0;
	}
	const int32 Pass = ShotPass++;
	if (ShotsLeft <= 0) return;
	--ShotsLeft;
	FRHICommandListImmediate& RHICmdList = FRHICommandListImmediate::Get();
	const FIntPoint Size(int32(Back->GetSizeX()), int32(Back->GetSizeY()));
	TArray<FColor> Pixels;
	RHICmdList.Transition(FRHITransitionInfo(Back, ERHIAccess::Unknown, ERHIAccess::CopySrc));
	RHICmdList.ReadSurfaceData(Back, FIntRect(FIntPoint::ZeroValue, Size), Pixels, FReadSurfaceDataFlags());
	RHICmdList.Transition(FRHITransitionInfo(Back, ERHIAccess::CopySrc, ERHIAccess::RTV));
	for (FColor& C : Pixels) C.A = 255;
	TArray64<uint8> Png;
	FImageUtils::PNGCompressImageArray(Size.X, Size.Y, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
	FFileHelper::SaveArrayToFile(Png, *FPaths::Combine(ShotFolder, FString::Printf(TEXT("frame%llu-pass%d.png"), (unsigned long long)ShotFrame, Pass)));
}

// FsrGraphics.campaign_gate plus _process's pause and focus: the view that may be interpolated.
ei::fsr::Gate ReadFsrGate()
{
	ei::fsr::Gate G;
	// One frame generator: a profile asking for both shows (and keeps) DLSS (ei::options::merged::frames), so FSR yields
	// (AUD-257de75: before, both gates admitted and each adapter could enable its provider).
	G.option = EIOptions::Get("fsr_frame_generation") > 0 && EIOptions::Get("rtx_frame_generation") <= 0;
	G.supported = ei::fsr::blockFrames(Facts(), EIOptions::Get("fsr_frame_generation")) == ei::fsr::Block::None;
	G.swapchain = SwapChainActive();
	static const bool bIgnoreFocus = FParse::Param(FCommandLine::Get(), TEXT("EIFsrIgnoreFocus"));
	G.focused = bIgnoreFocus || !FSlateApplication::IsInitialized() || FSlateApplication::Get().IsActive();
	UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	const AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	G.campaignView = World && World->IsGameWorld() && !World->bIsTearingDown && Hud;
	if (!G.campaignView) return G;
	G.loading = EIShaderWarmup::Active();
	const auto* Movie = UEIMovieSubsystem::Get(World);
	G.movie = Movie && Movie->IsPlaying();
	const auto* Camp = UEICampSubsystem::Get(World);
	const auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	G.hudPanel = !Hud->bShowHUD || Hud->IsJournalOpen() || Hud->IsGuideUp() || (Camp && Camp->IsOpen())
		|| (Mode && (Mode->IsEscMenuOpen() || Mode->IsObjectivesOpen() || Mode->IsEndOfGameUp() || Mode->IsGameOver()
			|| !Mode->EndingStage.IsEmpty() || (Mode->TravelMap && Mode->TravelMap->IsOpen())));
	// fsr_graphics.gd campaign_gate's hud.camera_blocked on this seat (AUD-ad440b4): the loading cover (a guest's new
	// baseline too), a conversation or briefing, the aim wheel and the local panels, which the HUD flags above miss.
	if (const auto* Seat = Cast<AEICampaignViewController>(PC); Seat && Seat->FieldCameraBlocked()) G.hudPanel = true;
	// CL-565: the one panel-like state that still stops generation; its shot changes cut the camera.
	if (const auto* Talk = UEIBriefingSubsystem::Get(World); Talk && Talk->IsActive()) G.conversation = true;
	if (const UEILoadingScreen* Cover = UEILoadingScreen::Get(World); Cover && Cover->BlocksGameplayInput()) G.loading = true;
	G.paused = World->IsPaused();
	return G;
}

void TickFsrGate()
{
	// -EIFsrSpin=<degrees per second>: a steadily turning camera for measuring generated frames.
	static const float Spin = []{float S = 0;FParse::Value(FCommandLine::Get(), TEXT("EIFsrSpin="), S);return S;}();
	if (Spin != 0 && GEngine && GEngine->GameViewport)
		if (UWorld* World = GEngine->GameViewport->GetWorld())
			if (APlayerController* PC = World->GetFirstPlayerController())
				if (auto* Camera = Cast<AEICameraPawn>(PC->GetPawn()))
					Camera->SetYaw(Camera->ViewYaw() + Spin * float(FApp::GetDeltaTime()));
	// -EIFsrHits: hit numbers over the party, for looking at them in generated frames.
	static const bool bHits = FParse::Param(FCommandLine::Get(), TEXT("EIFsrHits"));
	static double NextHit = 0;
	if (bHits && GEngine && GEngine->GameViewport && FPlatformTime::Seconds() >= NextHit)
		if (UWorld* World = GEngine->GameViewport->GetWorld())
			if (const auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>(); Mode && !Mode->Party.IsEmpty())
			{
				NextHit = FPlatformTime::Seconds() + 0.4;
				for (AEIUnit* Unit : Mode->Party) if (Unit) Unit->AddFlyingNumber(42, 0);
			}
#if EI_WITH_FSR
	if (EIOptions::Get("fsr_frame_generation") <= 0 && !bGenerating) return;
	const ei::fsr::Gate Gate = ReadFsrGate();
	const bool bOn = ei::fsr::generates(Gate);
	const ei::fsr::FramesState::Write Write = FramesRequest.update(bOn, EIOptions::Get("fsr_frame_generation"));
	if (!Write.any) return;
	bGenerating = Write.enabled;
	FString Why;
	for (const std::string& Blocker : ei::fsr::blockers(Gate)) Why += FString(TEXT(" ")) + UTF8_TO_TCHAR(Blocker.c_str());
	UE_LOG(LogTemp, Display, TEXT("EIFsr: frame generation %s%s"), bOn ? TEXT("on") : TEXT("off:"), *Why);
	if (Write.enabled) FsrSetOwned(TEXT("r.FidelityFX.FI.RequestProvider"), float(Write.provider));
	FsrSetOwned(TEXT("r.FidelityFX.FI.Enabled"), Write.enabled ? 1.0f : 0.0f);
#endif
}

const FDelayedAutoRegisterHelper FsrStartupHook(EDelayedRegisterRunPhase::PreObjectSystemReady, []
{
	FCoreDelegates::OnBeginFrame.AddStatic(&TickFsrGate);
	FString Folder;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIFsrShots="), Folder))
	{
		FCoreDelegates::GetOnPostEngineInit().AddLambda([Folder]
		{
			if (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().GetRenderer()) return;
			ShotFolder = Folder;
			double At = 25;
			FParse::Value(FCommandLine::Get(), TEXT("EIFsrShotAt="), At);
			ShotAt = FPlatformTime::Seconds() + At;
			ShotsLeft = 6;
			FParse::Value(FCommandLine::Get(), TEXT("EIFsrShotCount="), ShotsLeft);
			FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddStatic(&ShootBackBuffer);
		});
	}
});
}

ei::fsr::Facts Facts()
{
#if EI_WITH_FSR
	if (bFactsKnown) return Known;
	ei::fsr::Facts F;
	F.engine = PluginLoaded();
	F.api = F.engine && !GUsingNullRHI && GDynamicRHI && GDynamicRHI->GetInterfaceType() == ERHIInterfaceType::D3D12;
	if (F.api)
	{
		// The plugin keeps this library loaded from its own folder.
		if (const HMODULE Loader = GetModuleHandleW(L"amd_fidelityfx_loader_dx12.dll"))
			if (const auto Query = reinterpret_cast<PfnFfxQuery>(GetProcAddress(Loader, "ffxQuery")))
			{
				void* Device = GDynamicRHI->RHIGetNativeDevice();
				AddVersions(Query, Device, FFX_API_EFFECT_ID_UPSCALE, F.sr3, F.sr4);
				AddVersions(Query, Device, FFX_API_EFFECT_ID_FRAMEGENERATION, F.fg3, F.fg4);
			}
	}
	if (F.engine && GDynamicRHI)
	{
		Known = F;
		bFactsKnown = true;
	}
	return F;
#else
	return {};
#endif
}

namespace
{
const TCHAR* FsrBlockText(ei::fsr::Block Reason)
{
	using ei::fsr::Block;
	switch (Reason)
	{
	case Block::NotInBuild: return TEXT("This build does not include AMD FSR.");
	case Block::NeedsApi: return TEXT("AMD FSR requires Direct3D 12.");
	case Block::NeedsUpscaler: return TEXT("The selected FSR upscaler is unavailable on this GPU or driver, or its runtime could not be loaded.");
	case Block::NeedsFrames: return TEXT("The selected FSR frame-generation version is unavailable on this GPU, operating system or driver.");
	case Block::SelectFirst: return TEXT("Select FSR 3.1 or FSR 4 upscaling first.");
	case Block::DlssSelected: return TEXT("Set NVIDIA DLSS to Off before selecting FSR upscaling.");
	case Block::Launch: return TEXT("A launch option controls upscaling for this session.");
	default: return nullptr;
	}
}
bool FsrLaunchOwns() { return EIDlss::CommandLineOwnsSettings(); }
bool FsrDlssSelected() { return EIOptions::Get("rtx_upscaling") != 0 || EIDlss::Enabled(); }
}

const TCHAR* SelectionBlock(const char* Name, int32 DlssQuality, int32 FsrVersion)
{
	const FString N = UTF8_TO_TCHAR(Name);
	const ei::fsr::Facts F = Facts();
	const bool bDlss = DlssQuality < 0 ? FsrDlssSelected() : DlssQuality != 0;
	if (FsrVersion < 0) FsrVersion = EIOptions::Get("fsr_upscaling");
	if (N == TEXT("fsr_upscaling")) return FsrBlockText(ei::fsr::blockUpscaling(F, 0, bDlss, FsrLaunchOwns()));
	if (N == TEXT("fsr_quality")) return FsrBlockText(ei::fsr::blockQuality(F, FsrVersion, bDlss, FsrLaunchOwns()));
	if (N == TEXT("fsr_frame_generation")) return FsrBlockText(ei::fsr::blockFrames(F, 0));
	return nullptr;
}

bool ApplyUpscaling(int32 Version, int32 Quality)
{
#if EI_WITH_FSR
	const ei::fsr::Facts F = Facts();
	if (Version > 0 && !ei::fsr::upscalingActive(F, Version, FsrDlssSelected(), FsrLaunchOwns())) return false;
	if (!F.engine || !FsrVariable(TEXT("r.FidelityFX.FSR.Enabled"))) return Version == 0;
	if (Version > 0)
	{
		if (!FsrPrevious.bSaved)
		{
			FsrPrevious.bSaved = true;
			if (const auto* V = FsrVariable(TEXT("r.ScreenPercentage"))) FsrPrevious.Percentage = V->GetFloat();
			if (const auto* V = FsrVariable(TEXT("r.TemporalAA.Upscaler"))) FsrPrevious.Upscaler = V->GetInt();
			if (const auto* V = FsrVariable(TEXT("r.TemporalAA.Upsampling"))) FsrPrevious.Upsampling = V->GetInt();
			if (const auto* V = FsrVariable(TEXT("r.AntiAliasingMethod"))) FsrPrevious.Method = V->GetInt();
		}
		// The plugin takes over a temporal upscale, so one has to be on (its readme's Usage).
		FsrSetOwned(TEXT("r.AntiAliasingMethod"), float(ei::graphics_options::UpscalerAaMethod));
		FsrSetOwned(TEXT("r.TemporalAA.Upscaler"), 1.0f);
		FsrSetOwned(TEXT("r.TemporalAA.Upsampling"), 1.0f);
		FsrSetOwned(TEXT("r.FidelityFX.FSR.RequestProvider"), float(ei::fsr::upscalerProvider(Version)));
		FsrSetOwned(TEXT("r.FidelityFX.FSR.QualityMode"), float(FMath::Clamp(Quality, 0, 3)));
		FsrSetOwned(TEXT("r.FidelityFX.FSR.Enabled"), 1.0f);
		// The quality's fraction, also when the plugin was not yet initialised to write it.
		FsrSetOwned(TEXT("r.ScreenPercentage"), ei::fsr::scale(Quality) * 100.0f);
		FsrSetOwned(TEXT("r.FidelityFX.FSR.Sharpness"), ei::fsr::sharpness(Quality));
	}
	else
	{
		FsrSetOwned(TEXT("r.FidelityFX.FSR.Enabled"), 0.0f);
		if (FsrPrevious.bSaved)
		{
			FsrSetOwned(TEXT("r.ScreenPercentage"), FsrPrevious.Percentage);
			FsrSetOwned(TEXT("r.TemporalAA.Upscaler"), float(FsrPrevious.Upscaler));
			FsrSetOwned(TEXT("r.TemporalAA.Upsampling"), float(FsrPrevious.Upsampling));
			FsrSetOwned(TEXT("r.AntiAliasingMethod"), float(FsrPrevious.Method));
			FsrPrevious.bSaved = false;
		}
		EIOptions::ApplyRenderScale();
	}
	return true;
#else
	return Version == 0;
#endif
}

void ApplySaved()
{
	if (EIOptions::IsSet("fsr_upscaling") && EIOptions::Get("fsr_upscaling") > 0)
		ApplyUpscaling(EIOptions::Get("fsr_upscaling"), EIOptions::Get("fsr_quality"));
	// UPS-6f40884: the next start runs without FSR's swap chain (ei::fsr::storedFramesStale).
	if (ei::fsr::storedFramesStale(Facts(), EIOptions::Get("fsr_frame_generation")))
	{
		UE_LOG(LogTemp, Display, TEXT("EIFsr: stored frame generation %d cannot run here; stored as Off"), EIOptions::Get("fsr_frame_generation"));
		EIOptions::Keep("fsr_frame_generation", 0);
	}
}

bool UpscalingActive()
{
#if EI_WITH_FSR
	const auto* V = FsrVariable(TEXT("r.FidelityFX.FSR.Enabled"));
	return V && !V->TestFlags(ECVF_Unregistered) && V->GetInt() != 0 && Facts().engine;
#else
	return false;
#endif
}

ei::fsr::Gate ViewGate() {return ReadFsrGate();}

bool Generating()
{
#if EI_WITH_FSR
	return bGenerating;
#else
	return false;
#endif
}

bool SwapChainActive()
{
#if EI_WITH_FSR
	// The plugin picks its proxy at startup from the read-only variable or its launch switch.
	static const bool bActive = []
	{
		const auto* Proxy = FsrVariable(TEXT("r.FidelityFX.FI.OverrideSwapChainDX12"));
		return !GUsingNullRHI && !GIsEditor && Proxy && !Proxy->TestFlags(ECVF_Unregistered)
			&& (Proxy->GetInt() != 0 || FParse::Param(FCommandLine::Get(), TEXT("fsrswapchain")));
	}();
	return bActive;
#else
	return false;
#endif
}

bool RestartPending()
{
	return RestartNeeded(EIOptions::Get("fsr_frame_generation"));
}

bool RestartNeeded(int32 FrameGeneration)
{
	return ei::fsr::restartNeeded(FrameGeneration, Facts(), SwapChainActive());
}

float PresentedFps()
{
#if EI_WITH_FSR
	if (!bGenerating) return -1.0f;
	if (auto* Module = FModuleManager::GetModulePtr<IFFXFrameInterpolationModule>(TEXT("FFXFrameInterpolation")))
		if (IFFXFrameInterpolation* Impl = Module->GetImpl())
		{
			float Ms = 0, Fps = -1;
			if (Impl->GetAverageFrameTimes(Ms, Fps) && Fps > 0) return Fps;
		}
#endif
	return -1.0f;
}

void Fields(FJsonObject& Out)
{
	const ei::fsr::Facts F = Facts();
	Out.SetBoolField(TEXT("fsr_in_build"), bool(EI_WITH_FSR));
	Out.SetBoolField(TEXT("fsr_engine"), F.engine);
	Out.SetBoolField(TEXT("fsr_api"), F.api);
	Out.SetBoolField(TEXT("fsr_sr3"), F.sr3);
	Out.SetBoolField(TEXT("fsr_sr4"), F.sr4);
	Out.SetBoolField(TEXT("fsr_fg3"), F.fg3);
	Out.SetBoolField(TEXT("fsr_fg4"), F.fg4);
	Out.SetNumberField(TEXT("option_fsr_upscaling"), EIOptions::Get("fsr_upscaling"));
	Out.SetNumberField(TEXT("option_fsr_quality"), EIOptions::Get("fsr_quality"));
	Out.SetNumberField(TEXT("option_fsr_frame_generation"), EIOptions::Get("fsr_frame_generation"));
	Out.SetBoolField(TEXT("fsr_upscaling_active"), UpscalingActive());
	Out.SetBoolField(TEXT("fsr_generating"), Generating());
	Out.SetBoolField(TEXT("fsr_restart_pending"), RestartPending());
	Out.SetBoolField(TEXT("fsr_swap_chain"), SwapChainActive());
	Out.SetNumberField(TEXT("fsr_presented_fps"), PresentedFps());
	TArray<TSharedPtr<FJsonValue>> Blockers;
	for (const std::string& B : ei::fsr::blockers(ReadFsrGate())) Blockers.Add(MakeShared<FJsonValueString>(UTF8_TO_TCHAR(B.c_str())));
	Out.SetArrayField(TEXT("fsr_blockers"), Blockers);
#if EI_WITH_FSR
	Out.SetStringField(TEXT("fsr_versions"), VersionsFound);
#endif
	for (const TCHAR* Name : {TEXT("r.FidelityFX.FSR.Enabled"), TEXT("r.FidelityFX.FI.Enabled"), TEXT("r.FidelityFX.FI.OverrideSwapChainDX12"), TEXT("r.FidelityFX.FI.AllowAsyncWorkloads"), TEXT("r.FidelityFX.FI.UIMode"), TEXT("r.FidelityFX.FSR.QualityMode"), TEXT("r.FidelityFX.FSR.RequestProvider")})
		if (const auto* V = FsrVariable(Name); V && !V->TestFlags(ECVF_Unregistered)) Out.SetNumberField(FString(TEXT("fsr_cvar_")) + Name, V->GetInt());
	if (const auto* V = FsrVariable(TEXT("r.ScreenPercentage"))) Out.SetNumberField(TEXT("fsr_screen_percentage"), V->GetFloat());
	if (const auto* V = FsrVariable(TEXT("r.FidelityFX.FSR.Sharpness")); V && !V->TestFlags(ECVF_Unregistered)) Out.SetNumberField(TEXT("fsr_sharpness"), V->GetFloat());
}
}
