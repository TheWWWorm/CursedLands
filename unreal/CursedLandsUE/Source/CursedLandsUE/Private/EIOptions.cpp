#include "EIOptions.h"
#include "EIRulesProfiles.h"
#include "EIRenderLighting.h"
#include "EIGraphicsSettings.h"
#include "EIVideoMemory.h"
#include "EIGfxDetect.h"
#include "EIShaderWarmup.h"
#include "EIDlss.h"
#include "EIDlssFG.h"
#include "EIPTPresets.h"
#include "EIPortable.h"

#include "EIAudioSubsystem.h"
#include "EIGameData.h"
#include "EIFsr.h"
#include "EIFormats_graphics_options.h"
#include "EIScreenRamp.h"
#include "Engine/Engine.h"
#include "Engine/PostProcessVolume.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/DelayedAutoRegister.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/GameUserSettings.h"
#include "Widgets/SWindow.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "UnrealClient.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "RHI.h"
#include <set>
#include "Sound/SoundWave.h"
#include "AudioDevice.h"

namespace
{
struct FStore
{
	bool bLoaded = false;
	ei::options::Values Values;
	ei::options::Values SavedValues;  // Last successful profile, before live edits and launch overrides.
	std::set<std::string> Written;  // the names in the player's file
	uint64 KeyRevision = 1;
	ei::options::KeyMap Keys;       // the key actions changed from the defaults
	int32 DisplayApplied = 0;
	FString LastCommitError;
	bool bScreenRamp = false;  // the ramp runs as the back buffer's pass
	// A Preview changed the frame cap or VSync (the graphics test's handheld limit): the Commit that follows applies
	// them, though its own comparison sees no change (AUD-d2ca941: before, the cap was saved and not applied).
	bool bScreenPreviewed = false;
	TArray<TWeakObjectPtr<USoundWave>> Waves[3];
};

FStore& Store()
{
	static FStore S;
	if (!S.bLoaded)
	{
		S.bLoaded = true;
		S.Values = EIOptions::Defaults();
		FString Text;
		if (FFileHelper::LoadFileToString(Text, *EIOptions::Path()))
		{
			const std::string Utf8 = TCHAR_TO_UTF8(*Text);
			S.Values = ei::options::parse(Utf8, EIOptions::Defaults());
			S.Keys = ei::options::parseKeys(Utf8);
			S.SavedValues = ei::options::parse(Utf8, {});
			for (const auto& [Name, Value] : S.SavedValues)
			{
				S.Written.insert(Name);
			}
		}
		// Test set-up: -EIOptionSet=name:value,name:value over the player's file.
		FString Set;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIOptionSet="), Set, false))
		{
			TArray<FString> Pairs;
			Set.ParseIntoArray(Pairs, TEXT(","));
			for (const FString& Pair : Pairs)
			{
				FString Name, Value;
				if (Pair.Split(TEXT(":"), &Name, &Value))
				{
					S.Values[TCHAR_TO_UTF8(*Name)] = FCString::Atoi(*Value);
					S.Written.insert(TCHAR_TO_UTF8(*Name));
				}
			}
		}
		S.Values["portable_saves"] = EIPortable::Current() ? 1 : 0;  // not in the file: the marker in the game's folder
	}
	return S;
}

const char* const VolumeNames[3] = {"volume_sfx", "volume_stream", "volume_voice"};

// Neither upscaler row in the player's file: DLSS, else FSR 4, else TSR (ei::fsr::autoUpscale), in
// memory only, so a new card or window size chooses again. A choice in Options is written and wins.
void ApplyAutoUpscaler()
{
	if (EIOptions::IsSet("rtx_upscaling") || EIOptions::IsSet("fsr_upscaling")) return;
	int32 Height = 0;
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport) Height = GEngine->GameViewport->Viewport->GetSizeXY().Y;
	if (Height <= 0 && UGameUserSettings::GetGameUserSettings()) Height = UGameUserSettings::GetGameUserSettings()->GetScreenResolution().Y;
	if (Height <= 0) return;
	const ei::fsr::AutoUpscale Pick = ei::fsr::autoUpscale(EIDlss::Supported(), EIFsr::Facts(), EIDlss::CommandLineOwnsSettings(), Height,
		EIOptions::IsSet("fsr_quality") ? EIOptions::Get("fsr_quality") : -1);
	if (Pick.rtx > 0) EIOptions::Set("rtx_upscaling", Pick.rtx);
	else if (Pick.fsr > 0)
	{
		EIOptions::Set("fsr_quality", Pick.fsrQuality);
		EIOptions::Set("fsr_upscaling", Pick.fsr);
	}
}

// Every game world's begin play: its ramp (the player's brightness / contrast / gamma).
const FDelayedAutoRegisterHelper GammaHook(EDelayedRegisterRunPhase::PreObjectSystemReady, []
{
	FWorldDelegates::OnPostWorldInitialization.AddLambda([](UWorld* World, const UWorld::InitializationValues)
	{
		if (World && World->IsGameWorld())
		{
			TWeakObjectPtr<UWorld> Weak(World);
			World->OnWorldBeginPlay.AddLambda([Weak]
			{
				EIGfxDetect::Recover();
				EIOptions::ApplyDisplay(Weak.Get());
				EIOptions::ApplyRenderScale();  // a console variable: not kept by the engine
				ApplyAutoUpscaler();
				EIDlss::ApplySaved();
				EIFsr::ApplySaved();
                EIGraphicsSettings::ApplySaved(Weak.Get());
                EIShaderWarmup::WorldBegan(Weak.Get());
			});
		}
	});
});

// CL-637: the screen the game window is on becomes the settings' display (ei::options::screenAt; Godot's
// window_get_current_screen). UGameUserSettings sizes GetDesktopResolution and names r.SetRes's monitor from its
// DisplayID/DisplayIndex, which nothing set: both meant the primary. With the window on a second, landscape screen,
// exclusive fullscreen took a portrait primary's 2160 x 3840, and with that screen's size it was checked against the
// primary's modes and fell back to their first (400 x 720). The size list and the refresh lookup followed the primary
// too. Before the window exists, the saved display stays (StageLaunchDisplayMode opens the window there).
UGameUserSettings* OnWindowScreen()
{
	UGameUserSettings* U = UGameUserSettings::GetGameUserSettings();
	const TSharedPtr<SWindow> Window = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr;
	if (!U || !Window.IsValid() || !FSlateApplication::IsInitialized()) return U;
	FDisplayMetrics Metrics;
	FSlateApplication::Get().GetCachedDisplayMetrics(Metrics);
	std::vector<ei::options::ScreenRect> Screens;
	for (const FMonitorInfo& M : Metrics.MonitorInfo)
		Screens.push_back({M.DisplayRect.Left, M.DisplayRect.Top, M.DisplayRect.Right, M.DisplayRect.Bottom});
	const FVector2D Centre = Window->GetPositionInScreen() + Window->GetSizeInScreen() * 0.5;
	const int32 I = ei::options::screenAt(Screens, Centre.X, Centre.Y);
	if (I >= 0) U->SetDisplayProperties(Metrics.MonitorInfo[I].ID, I);
	return U;
}

// The monitor's refresh rate (fps_limit "Display refresh"): the highest the RHI lists at the window's screen size.
float DisplayRefresh()
{
	FScreenResolutionArray Modes;
	float Best = 60.0f;
	if (RHIGetAvailableResolutions(Modes, false))
	{
		const UGameUserSettings* U = OnWindowScreen();
		const FIntPoint Desktop = U ? U->GetDesktopResolution() : FIntPoint::ZeroValue;
		for (const FScreenResolutionRHI& M : Modes)
		{
			if ((Desktop.X <= 0 || (int32(M.Width) == Desktop.X && int32(M.Height) == Desktop.Y)) && float(M.RefreshRate) > Best)
			{
				Best = float(M.RefreshRate);
			}
		}
	}
	return Best;
}
}  // namespace

namespace EIOptions
{
#if WITH_DEV_AUTOMATION_TESTS
// A test's failing options write (AUD-48e2bae): Commit refuses as when the file cannot be written.
bool GCommitFailsForTest = false;
// PAR-139de0d: the file write fails after the new upscaler was applied.
bool GWriteFailsForTest = false;
// Scoped renderer substitute for failure injection. Exercise the actual transition sequence.
TFunction<bool(bool, int32, int32)> ApplyForTest;
TFunction<void(int32)> ApplyWindowForTest;
#endif
int32 UpscalerRestores = 0;  // PAR-139de0d: the previous upscaler put back after a failed Apply
int32 UpscalerRefusals = 0;  // UPS-a4ac929: Applies a refused upscaler failed
FString Path()
{
	FString File;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIOptionsFile="), File) && !File.IsEmpty())
	{
		return File;
	}
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EIOptions.cfg"));
}

ei::options::Values Defaults()
{
	return ei::options::platformDefaults(PLATFORM_ANDROID || PLATFORM_IOS);
}

const ei::options::Values& Values()
{
	return Store().Values;
}

int32 Preference(const char* Name)
{
	const auto It = Store().Values.find(Name);
	return It != Store().Values.end() ? It->second : 0;
}

int32 Get(const char* Name)
{
 int32 Value=Preference(Name);EIRulesProfiles::Override(Name,Value);return Value;
}

bool IsSet(const char* Name)
{
	return Store().Written.count(Name) > 0;
}

void Override(const char* Name, int32& Value)
{
 if(EIRulesProfiles::Override(Name,Value))return;
	if (IsSet(Name))
	{
		Value = Get(Name);
	}
}

namespace
{
// The window rule's frame generation input (ei::options::windowMode): the option, or generation that already ran
// this session (CL-163: Fullscreen stays borderless until the next launch once the Streamline proxy presented).
bool HoldsBorderless(int32 FrameGeneration)
{
	return ei::options::holdsBorderless(FrameGeneration, FrameGeneration > 0 && EIDlssFG::CanGenerate(), EIDlssFG::GeneratedThisSession());
}

// CL-919: frame generation can only change how a live Fullscreen window is presented.
// A windowed launch can have a different mode stored for next time.
bool ApplyWindowChange(bool bModePicked, bool bFramesChanged, int32 LiveModeBefore)
{
	if (!bModePicked && !(bFramesChanged && LiveModeBefore == 1)) return false;
	const int32 Mode = bModePicked ? Get("display_mode") : LiveModeBefore;
	if (ei::options::windowMode(Mode, HoldsBorderless(Get("rtx_frame_generation"))) == ActualWindowMode()) return false;
#if WITH_DEV_AUTOMATION_TESTS
	if (ApplyWindowForTest)
	{
		ApplyWindowForTest(Mode);
		return true;
	}
#endif
	ApplyDisplayMode(Mode);
	ApplyResolution();
	return true;
}
}

bool Set(const char* Name, int32 Value)
{
 if(EIRulesProfiles::Running() && EIRulesProfiles::PerGame(Name)) {
  ei::ruleprofiles::Snapshot Current;if(!ei::ruleprofiles::decode(TCHAR_TO_UTF8(*EIRulesProfiles::Capture()),Current))return false;
  Current.rules[Name]=Value;return EIRulesProfiles::ApplyRun(Current.rules,GEngine&&GEngine->GameViewport?GEngine->GameViewport->GetWorld():nullptr);
 }
	const std::string N = Name;
	if (N == "lighting_mode")
	{
		if (!EIRenderLighting::ApplyPlayerMode(Value)) return false;
		EIDlss::ApplySaved();
	}
	if (N == "rtx_upscaling" && !EIDlss::Apply(Value, Get("pt_ray_reconstruction"))) return false;
	// UPS-4609869: Off is set where Ray Reconstruction is unsupported too (before: every value was refused there).
	if (N == "pt_ray_reconstruction" && (Value < 0 || Value > ei::options::ReconstructionAutomatic || (Get("rtx_upscaling") != 0 &&
		((ei::options::reconstructionNeedsSupport(Value) && EIDlss::SelectionBlock(true)) || !EIDlss::Apply(Get("rtx_upscaling"), Value))))) return false;
	if (N == "fsr_upscaling" && !EIFsr::ApplyUpscaling(Value, Get("fsr_quality"))) return false;
	if (N == "fsr_quality" && Get("fsr_upscaling") > 0 && !EIFsr::ApplyUpscaling(Get("fsr_upscaling"), Value)) return false;
	FStore& S = Store();
	const int32 Was = Get(Name);
	const int32 LiveModeBefore = N == "rtx_frame_generation" ? CurrentDisplayMode() : 0;
	S.Values[Name] = Value;
	if (Was == Value || !ei::options::live(Name))
	{
		return true;
	}
	if (N.rfind("volume_", 0) == 0)
	{
		ApplyVolumes();
	}
	else if (N == "display_mode" || N == "rtx_frame_generation")
	{
		ApplyWindowChange(N == "display_mode", N == "rtx_frame_generation", LiveModeBefore);
	}
	else if (N == "resolution")
	{
		S.Written.insert(N);
		ApplyResolution();
	}
	else if (N == "render_scale")
	{
		S.Written.insert(N);
		ApplyRenderScale();
	}
	else if (N == "vsync" || N == "fps_limit")
	{
		S.Written.insert(N);
		ApplyScreen();
	}
	else if (N == "brightness" || N == "contrast" || N == "gamma")
	{
		ApplyDisplay(GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr);
	}
	else if (N == "reverse_stereo" || N == "cave_echo")
	{
		UEIAudioSubsystem::ApplySoundOptions(GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr);
	}
	return true;
}

void ApplyDisplay(UWorld* World)
{
	// GameData._apply_display: the ramp's screen layer above everything: the
	// back buffer's pass after Slate (EIScreenRamp, the interface ramped too);
	// where it cannot run (a null RHI, HDR output), an unbound post-process
	// volume with M_EIGamma after tonemapping (the 3D view only). FSR's swap chain also takes
	// the volume: it tells the interface from the 3D view by comparing the frames before and
	// after the interface, and a pass over the whole window would read as all interface.
	if (!World || !World->IsGameWorld())
	{
		return;
	}
	const ei::options::GammaRamp Ramp = ei::options::gammaRamp(Get("brightness"), Get("contrast"), Get("gamma"));
	const bool bScreen = !EIFsr::SwapChainActive() && EIScreenRamp::Set(FVector4f(Ramp.bright, Ramp.k, Ramp.off, Ramp.e));
	Store().bScreenRamp = bScreen;
	const ei::options::GammaRamp R = bScreen ? ei::options::GammaRamp() : Ramp;  // the volume off under the pass
	APostProcessVolume* Volume = nullptr;
	for (TActorIterator<APostProcessVolume> It(World); It; ++It)
	{
		if (It->Tags.Contains(TEXT("EIGamma")))
		{
			Volume = *It;
		}
	}
	if (!Volume && R.identity())
	{
		++Store().DisplayApplied;  // nothing for the volume to do
		return;
	}
	if (!Volume)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Volume = World->SpawnActor<APostProcessVolume>(Params);
		if (!Volume)
		{
			return;
		}
		Volume->bUnbound = true;
		Volume->Priority = 1000.0f;
		Volume->Tags.Add(TEXT("EIGamma"));
	}
	Volume->Settings.WeightedBlendables.Array.Reset();
	Volume->bEnabled = !R.identity();
	if (UMaterialInterface* Base = R.identity() ? nullptr : UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIGamma.M_EIGamma")))
	{
		UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base, Volume);
		M->SetScalarParameterValue(TEXT("Bright"), R.bright);
		M->SetScalarParameterValue(TEXT("K"), R.k);
		M->SetScalarParameterValue(TEXT("Off"), R.off);
		M->SetScalarParameterValue(TEXT("E"), R.e);
		Volume->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.0f, M));
	}
	++Store().DisplayApplied;
}

int32 DisplayApplied()
{
	return Store().DisplayApplied;
}

bool ScreenRamp()
{
	return Store().bScreenRamp;
}

const ei::options::KeyMap& Keys()
{
	return Store().Keys;
}

uint64 KeyRevision()
{
	return Store().KeyRevision;
}

// Publish the saved snapshot only after the write succeeds. A quick preference
// must preserve the last accepted profile while Options previews a different one.
static bool WritePreferences(FStore& S, ei::options::Values Rows)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (GWriteFailsForTest) return false;
#endif
	const std::string Text = ei::options::serialize(Rows) + ei::options::serializeKeys(S.Keys);
	if (!FFileHelper::SaveStringToFile(FString(UTF8_TO_TCHAR(Text.c_str())), *Path(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)) return false;
	S.SavedValues = MoveTemp(Rows);
	return true;
}

bool CommitImpl(const ei::options::Values& InValues, const ei::options::KeyMap* ChangedKeys, bool bDisplayModePicked, bool ExplicitPreset, bool ExplicitLegacyLighting = false)
{
	FStore& S = Store();
 S.LastCommitError.Reset();
 std::optional<ei::ruleprofiles::Rules> RunDraft;
 if(EIRulesProfiles::Running()) {ei::ruleprofiles::Snapshot Current;
  if(!ei::ruleprofiles::decode(TCHAR_TO_UTF8(*EIRulesProfiles::Capture()),Current))return false;
  for(const auto& [K,V]:InValues)if(EIRulesProfiles::PerGame(K))Current.rules[K]=V;
  UWorld* RuleWorld=GEngine&&GEngine->GameViewport?GEngine->GameViewport->GetWorld():nullptr;
  if(!EIRulesProfiles::ValidateRun(Current.rules,RuleWorld)){S.LastCommitError=TEXT("Change this rule at the permitted place and time.");return false;}
  RunDraft=Current.rules;
 }
 const bool PathWasWritten=S.Written.count("pt_mode")!=0;
 const bool ReplaceOffPreset=ExplicitLegacyLighting && EIPTPresets::SavedOff();
 const bool OwnPreset=ei::path_presets::ownsPreset(PathWasWritten,ExplicitPreset) && !ReplaceOffPreset;
 const auto WantedPath=InValues.find("pt_mode");
 const int32 NextPath=WantedPath==InValues.end()?S.Values.at("pt_mode"):ei::path_presets::mode(WantedPath->second);
 // Under -EIPtTuning a changed tuning row re-applies the active preset with the new value.
 auto Incoming=[&](const char* Key){const auto It=InValues.find(Key);return It==InValues.end()?S.Values.at(Key):It->second;};
 const EIPTPresets::FTuning Tuned{Incoming("pt_accumulation"),Incoming("pt_restir"),Incoming("pt_sharc"),Incoming("pt_refraction")};
 const bool TuningChanged=EIPTPresets::Tuning() && OwnPreset && ei::path_presets::mode(NextPath)!=ei::path_presets::Off &&
  (Tuned.Accumulation!=S.Values.at("pt_accumulation") || Tuned.Restir!=S.Values.at("pt_restir") ||
   Tuned.Sharc!=S.Values.at("pt_sharc") || Tuned.Refraction!=S.Values.at("pt_refraction"));
 const bool PathChanged=OwnPreset && (ExplicitPreset || TuningChanged || (WantedPath!=InValues.end() && NextPath!=S.Values.at("pt_mode")));
 const int32 PreviousPath=S.Values.at("pt_mode");
 UWorld* World=GEngine && GEngine->GameViewport?GEngine->GameViewport->GetWorld():nullptr;
 EIPTPresets::FChange PathChange;
 if(PathChanged && !PathChange.Apply(NextPath,World,S.LastCommitError,&Tuned))return false;
 const int32 PreviousLighting=EIRenderLighting::EffectiveMode();
 const bool ChangeLighting = ReplaceOffPreset || (!OwnPreset && Incoming("lighting_mode") != S.Values.at("lighting_mode"));
 if(ChangeLighting && !EIRenderLighting::ApplyPlayerMode(Incoming("lighting_mode")))return false;
	const auto OldKeys = S.Keys;
	const auto OldWritten = S.Written;
	if (ChangedKeys)
	{
		S.Keys = *ChangedKeys;
	}
	const ei::options::Values Old = S.Values;
	const int32 LiveModeBefore = CurrentDisplayMode();
	for (const auto& [Name, Value] : InValues)
	{
  if(RunDraft && EIRulesProfiles::PerGame(Name))continue;
  // The Options screen's own request; the graphics test's and the presets' saved rows must not move the files.
  if(Name=="portable_saves"){S.Values[Name]=EIPortable::Current()?1:0;continue;}
  if(Name=="pt_mode" && !OwnPreset)continue;
		if (const ei::options::Option* O = ei::options::find(Name))
		{
			const int32 Clamped = ei::options::clampValue(*O, Value);
			// AUD-9849813: an unchanged automatic upscaler pick stays the start's choice, not the player's.
			if (ei::options::commitWritesRow(Name, Clamped, S.Values[Name], S.Written)) S.Written.insert(Name);
			S.Values[Name] = Clamped;
		}
	}
 ei::options::Values ToPersist=ei::options::persisted(S.Values,S.Written);
 if(ReplaceOffPreset)ToPersist.erase("pt_mode");
#if WITH_DEV_AUTOMATION_TESTS
    if(GCommitFailsForTest){S.Values=Old;S.Keys=OldKeys;S.Written=OldWritten;if(PathChanged)PathChange.Rollback();if(ChangeLighting)EIRenderLighting::ApplyPlayerMode(PreviousLighting);return false;}
#endif
    // UPS-a4ac929: a newly chosen upscaler is applied before the file is written. One the renderer refuses after the
    // row's own check (DLSS unavailable at this output size, a different effective quality, FSR's runtime) fails the
    // Apply with its reason and leaves the settings, the file and the previous upscaler as they were. Before, the
    // refusal was dropped: the file and the row said DLSS while it was off, and FSR was blocked by that value.
    const bool NewDlss = S.Values["rtx_upscaling"] > 0 && (S.Values["rtx_upscaling"] != Old.at("rtx_upscaling")
        || S.Values["pt_ray_reconstruction"] != Old.at("pt_ray_reconstruction")) && !EIDlss::CommandLineOwnsSettings();
    const bool NewFsr = S.Values["fsr_upscaling"] > 0 && S.Values["rtx_upscaling"] == 0
        && (S.Values["fsr_upscaling"] != Old.at("fsr_upscaling") || S.Values["fsr_quality"] != Old.at("fsr_quality"));
    const auto ApplyProvider = [](bool Dlss, int32 Mode, int32 Detail)
    {
#if WITH_DEV_AUTOMATION_TESTS
        if (ApplyForTest) return ApplyForTest(Dlss, Mode, Detail);
#endif
        return Dlss ? EIDlss::Apply(Mode, Detail) : EIFsr::ApplyUpscaling(Mode, Detail);
    };
    // CL-686: retire the live competitor before validating its replacement. Roll back
    // in the opposite order, including a provider that changed state before refusing.
    const bool Switching = NewDlss || NewFsr;
    const auto Active = [&](bool Dlss)
    {
#if WITH_DEV_AUTOMATION_TESTS
        if (ApplyForTest) return Old.at(Dlss ? "rtx_upscaling" : "fsr_upscaling") > 0;
#endif
        return Dlss ? EIDlss::Enabled() : EIFsr::UpscalingActive();
    };
    const bool HadDlss = Switching && Active(true);
    const bool HadFsr = Switching && Active(false);
    bool Attempted = false;
    const auto RestoreUpscaler = [&]
    {
        if (!Switching) return;
        ++UpscalerRestores;
        if (Attempted && NewDlss && !HadDlss) ApplyProvider(true, 0, 0);
        if (Attempted && NewFsr && !HadFsr) ApplyProvider(false, 0, Old.at("fsr_quality"));
        if (HadDlss) ApplyProvider(true, Old.at("rtx_upscaling"), Old.at("pt_ray_reconstruction"));
        else if (HadFsr) ApplyProvider(false, Old.at("fsr_upscaling"), Old.at("fsr_quality"));
    };
    {
        const bool Released = (!NewDlss || !HadFsr || ApplyProvider(false, 0, Old.at("fsr_quality")))
            && (!NewFsr || !HadDlss || ApplyProvider(true, 0, 0));
        Attempted = Released && Switching;
        const bool Refused = !Released
            || (NewDlss && !ApplyProvider(true, S.Values["rtx_upscaling"], S.Values["pt_ray_reconstruction"]))
            || (NewFsr && !ApplyProvider(false, S.Values["fsr_upscaling"], S.Values["fsr_quality"]));
        if (Refused)
        {
            S.Values = Old;
            S.Keys = OldKeys;
            S.Written = OldWritten;
            if (PathChanged) PathChange.Rollback();
            if (ChangeLighting) EIRenderLighting::ApplyPlayerMode(PreviousLighting);
            RestoreUpscaler();
            ++UpscalerRefusals;
            S.LastCommitError = TEXT("The upscaler could not be turned on at this output size. The previous settings were kept.");
            return false;
        }
    }
    const bool Saved = WritePreferences(S, MoveTemp(ToPersist));
    if(Saved){if(PathChanged)PathChange.Keep();}
    else if(PathChanged){
     if(!PathChange.Rollback())S.LastCommitError=TEXT("Renderer settings changed elsewhere. Close options and try again.");
     S.Values["pt_mode"]=PreviousPath;if(PathWasWritten)S.Written.insert("pt_mode");else S.Written.erase("pt_mode");
    }
    if(Saved && ReplaceOffPreset)S.Written.erase("pt_mode");
    if (!Saved)
    {
        S.Values = Old;
        S.Keys = OldKeys;
        S.Written = OldWritten;
        if (ChangeLighting) EIRenderLighting::ApplyPlayerMode(PreviousLighting);
        RestoreUpscaler();
        return false;
    }
    // Publish new bindings only once both the settings and their saved copy have succeeded.
    if (OldKeys != S.Keys) ++S.KeyRevision;
    const bool DlssChanged = S.Values["rtx_upscaling"] != Old.at("rtx_upscaling")
        || S.Values["pt_ray_reconstruction"] != Old.at("pt_ray_reconstruction");
    const bool FsrChanged = S.Values["fsr_upscaling"] != Old.at("fsr_upscaling")
        || S.Values["fsr_quality"] != Old.at("fsr_quality");
    const bool UseFsr = S.Values["fsr_upscaling"] != 0 && S.Values["rtx_upscaling"] == 0;
    if ((FsrChanged || DlssChanged) && !UseFsr && EIFsr::UpscalingActive())
        EIFsr::ApplyUpscaling(0, S.Values["fsr_quality"]);
    if (DlssChanged || PathChanged || ChangeLighting) EIDlss::ApplySaved();
    if ((FsrChanged || DlssChanged) && UseFsr) EIFsr::ApplySaved();
	ApplyVolumes();
	ApplyDisplay(GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr);
	UEIAudioSubsystem::ApplySoundOptions(GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr);
	if (S.Values["vsync"] != Old.at("vsync") || S.Values["fps_limit"] != Old.at("fps_limit") || S.bScreenPreviewed)
	{
		S.bScreenPreviewed = false;
		ApplyScreen();
	}
	const bool bModeChanged = bDisplayModePicked || S.Values["display_mode"] != Old.at("display_mode");
	const bool bFramesChanged = S.Values["rtx_frame_generation"] != Old.at("rtx_frame_generation");
	if (!ApplyWindowChange(bModeChanged, bFramesChanged, LiveModeBefore))
	{
		if (S.Values["resolution"] != Old.at("resolution")) ApplyResolution();
		else if (S.Values["render_scale"] != Old.at("render_scale")) ApplyRenderScale();
	}
    if(Saved&&RunDraft)EIRulesProfiles::ApplyRun(*RunDraft,World);
    // GH-345. Only a successful change to the affected rows or the safeguard releases the caps.
    // Saving e.g. a volume slider must not keep restarting the step-down.
    if (S.Values["auto_vram"] != Old.at("auto_vram") || S.Values["q_shadows"] != Old.at("q_shadows")
        || S.Values["gfx_hd_textures"] != Old.at("gfx_hd_textures")) EIVideoMemory::ResetCaps();
    EIGraphicsSettings::ApplySaved(GEngine && GEngine->GameViewport?GEngine->GameViewport->GetWorld():nullptr);
    return Saved;
}

void Preview(const ei::options::Values& InValues)
{
	// The graphics test's tiers: in force, not written. A Commit or another Preview follows.
	FStore& S = Store();
	for (const auto& [Name, Value] : InValues)
	{
		if (const ei::options::Option* O = ei::options::find(Name))
		{
			const int32 Clamped = ei::options::clampValue(*O, Value);
			if ((Name == "fps_limit" || Name == "vsync") && S.Values[Name] != Clamped) S.bScreenPreviewed = true;
			S.Values[Name] = Clamped;
			if (Name == "render_scale") S.Written.insert(Name);
		}
	}
	ApplyRenderScale();
}

bool Keep(const char* Name, int32 Value)
{
	FStore& S = Store();
	const ei::options::Option* O = ei::options::find(Name);
	if (!O) return false;
	const int32 Pick = ei::options::clampValue(*O, Value);
	ei::options::Values Rows = S.SavedValues;
	Rows[Name] = Pick;
	if (!WritePreferences(S, MoveTemp(Rows))) return false;
	S.Values[Name] = Pick;
	S.Written.insert(Name);
	return true;
}

bool Commit(const ei::options::Values& InValues, const ei::options::KeyMap* ChangedKeys, bool bDisplayModePicked)
{
	return CommitImpl(InValues, ChangedKeys, bDisplayModePicked, false);
}
bool CommitPreset(const ei::options::Values& InValues, const ei::options::KeyMap* ChangedKeys, bool bDisplayModePicked)
{
	return CommitImpl(InValues, ChangedKeys, bDisplayModePicked, true);
}
bool CommitLegacyLighting(const ei::options::Values& InValues, const ei::options::KeyMap* ChangedKeys, bool bDisplayModePicked)
{
	return EIPTPresets::SavedOff() && InValues.count("lighting_mode") && CommitImpl(InValues, ChangedKeys, bDisplayModePicked, false, true);
}
FString CommitError(){return Store().LastCommitError;}

float Gain(ESound Sound)
{
	// The category's slider. The master volume is the audio device's (MasterGain), which every sound passes through.
	return FMath::Clamp(float(Get(VolumeNames[int32(Sound)])) / 100.0f, 0.0f, 1.0f);
}

float MasterGain()
{
	return FMath::Clamp(float(Get("volume_master")) / 100.0f, 0.0f, 1.0f);
}

void Track(USoundWave* Wave, ESound Sound)
{
	if (!Wave)
	{
		return;
	}
	Wave->Volume = Gain(Sound);
	TArray<TWeakObjectPtr<USoundWave>>& List = Store().Waves[int32(Sound)];
	if (List.Num() >= 256)
	{
		List.RemoveAll([](const TWeakObjectPtr<USoundWave>& W) { return !W.IsValid(); });
	}
	List.Add(Wave);
}

void ApplyVolumes()
{
	// The master volume is the device's: it scales every sound once, the tracked ones and what no slider tracks.
	if (GEngine)
	{
		if (FAudioDeviceHandle Device = GEngine->GetMainAudioDevice())
		{
			Device->SetTransientPrimaryVolume(MasterGain());
		}
	}
	// USoundWave::Parse reads Volume every audio frame: the playing sounds follow at once.
	for (int32 I = 0; I < 3; ++I)
	{
		const float G = Gain(ESound(I));
		TArray<TWeakObjectPtr<USoundWave>>& List = Store().Waves[I];
		List.RemoveAll([](const TWeakObjectPtr<USoundWave>& W) { return !W.IsValid(); });
		for (const TWeakObjectPtr<USoundWave>& W : List)
		{
			W->Volume = G;
		}
	}
}

void ApplyScreen()
{
	UGameUserSettings* U = UGameUserSettings::GetGameUserSettings();
	if (!U || !(IsSet("vsync") || IsSet("fps_limit")))
	{
		return;  // a profile without them keeps the engine's
	}
	if (IsSet("vsync")) U->SetVSyncEnabled(Get("vsync") > 0);
	if (IsSet("fps_limit"))
	{
		const int32 Limit = ei::options::fpsLimit(Get("fps_limit"));
		U->SetFrameRateLimit(Limit < 0 ? DisplayRefresh() : float(Limit));
	}
	U->ApplyNonResolutionSettings();
}

void ApplyDisplayMode(int32 Mode)
{
	UGameUserSettings* U = OnWindowScreen();
	if (!U)
	{
		return;
	}
	const int32 Window = ei::options::windowMode(Mode, HoldsBorderless(Get("rtx_frame_generation")));
	const EWindowMode::Type M = Window == 0 ? EWindowMode::Windowed : Window == 1 ? EWindowMode::Fullscreen : EWindowMode::WindowedFullscreen;
	if (U->GetFullscreenMode() == M && CurrentDisplayMode() == Mode && ActualWindowMode() == Window)
	{
		return;
	}
	EIDlssFG::SuspendForViewportChange();
	U->SetFullscreenMode(M);
	if (M != EWindowMode::Windowed)
	{
		U->SetScreenResolution(U->GetDesktopResolution());
	}
	U->ApplyResolutionSettings(false);
	U->SaveSettings();
}

void StageLaunchDisplayMode()
{
	// A game process only, and only before its window exists: the editor's own viewport is not the player's window.
	if (GIsEditor || !GEngine || GEngine->GameViewport) return;
	// A launch that names its window (every smoke and test run: -windowed -ResX/-ResY -ForceRes) keeps it. CL-636's
	// first version staged over it: smokes opened borderless at the primary display's size (steep_look's 1920 x 1080
	// shots came out 2160 x 3840 on a portrait primary).
	const TCHAR* Cmd = FCommandLine::Get();
	int32 Ignored = 0;
	if (FParse::Param(Cmd, TEXT("windowed")) || FParse::Param(Cmd, TEXT("fullscreen")) || FParse::Param(Cmd, TEXT("ForceRes"))
		|| FParse::Value(Cmd, TEXT("ResX="), Ignored) || FParse::Value(Cmd, TEXT("ResY="), Ignored)
		|| FParse::Value(Cmd, TEXT("WinX="), Ignored) || FParse::Value(Cmd, TEXT("WinY="), Ignored))
	{
		return;
	}
	UGameUserSettings* U = UGameUserSettings::GetGameUserSettings();
	if (!U) return;
	const int32 Window = ei::options::windowMode(Get("display_mode"), HoldsBorderless(Get("rtx_frame_generation")));
	const EWindowMode::Type M = Window == 0 ? EWindowMode::Windowed : Window == 1 ? EWindowMode::Fullscreen : EWindowMode::WindowedFullscreen;
	FIntPoint Size = M == EWindowMode::Windowed ? U->GetScreenResolution() : U->GetDesktopResolution();
	if (Size.X <= 0 || Size.Y <= 0) Size = U->GetDesktopResolution();
	if (Size.X <= 0 || Size.Y <= 0) return;
	U->SetFullscreenMode(M);
	U->SetScreenResolution(Size);
	// GSystemResolution is what CreateGameWindow reads: its r.SetRes sink runs at once. The saved display (CL-637) is
	// the monitor it opens on, the screen GetDesktopResolution measured.
	UGameUserSettings::RequestResolutionChange(Size.X, Size.Y, M, false, U->GetClosestMonitorIndex());
	IConsoleManager::Get().CallAllConsoleVariableSinks();
	UE_LOG(LogTemp, Display, TEXT("EIOptions: the game window opens in display mode %d (window %d), %dx%d"), Get("display_mode"), Window, Size.X, Size.Y);
}

namespace
{
ei::options::Size NativeSize()
{
	const UGameUserSettings* U = OnWindowScreen();
	const FIntPoint D = U ? U->GetDesktopResolution() : FIntPoint::ZeroValue;
	return D.X > 0 && D.Y > 0 ? ei::options::Size{D.X, D.Y} : ei::options::Size{1920, 1080};
}

float GScreenPercentage = 0.0f;
}

TArray<FIntPoint> Resolutions()
{
	TArray<FIntPoint> Out;
	for (const ei::options::Size& S : ei::options::resolutions(NativeSize()))
	{
		Out.Add(FIntPoint(S.w, S.h));
	}
	return Out;
}

void ApplyResolution()
{
	UGameUserSettings* U = OnWindowScreen();
	if (!U)
	{
		return;
	}
	// A -windowed launch can override the actual window without changing
	// UGameUserSettings' stored mode. Resolution edits retain the real mode.
	EIDlssFG::SuspendForViewportChange();
	const int32 ActualMode = ActualWindowMode();
	U->SetFullscreenMode(ActualMode == 0 ? EWindowMode::Windowed : ActualMode == 1 ? EWindowMode::Fullscreen : EWindowMode::WindowedFullscreen);
	const std::vector<ei::options::Size> List = ei::options::resolutions(NativeSize());
	const int32 I = ei::options::resolutionIndex(List, Get("resolution"));
	const TSharedPtr<SWindow> Window = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr;
	if (CurrentDisplayMode() == 0)
	{
		if (I == 0)
		{
			// Native: the whole work area (GameData._place_window: maximised).
			if (Window.IsValid())
			{
				Window->Maximize();
			}
		}
		else
		{
			if (Window.IsValid() && Window->IsWindowMaximized())
			{
				Window->Restore();
			}
			U->SetScreenResolution(FIntPoint(List[size_t(I)].w, List[size_t(I)].h));
			U->ApplyResolutionSettings(false);
		}
	}
	else if (U->GetScreenResolution() != U->GetDesktopResolution())
	{
		// Fullscreen keeps the screen's size; the 3D view takes the chosen one.
		U->SetScreenResolution(U->GetDesktopResolution());
		U->ApplyResolutionSettings(false);
	}
	U->SaveSettings();
	ApplyRenderScale();
}

void ApplyRenderScale()
{
	if (EIDlss::Enabled() || EIFsr::UpscalingActive()) return;  // the upscaler owns the input size while active.
	// A profile without render_scale draws at its default, 100 %, as game_data.gd's apply does. The
	// engine's own automatic percentage (r.ScreenPercentage 0) drew a 1440p window at about 60 %.
	FString Dlss;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIDLSS="), Dlss))
	{
		return;  // -EIDLSS sets its own input size
	}
	const std::vector<ei::options::Size> List = ei::options::resolutions(NativeSize());
	const int32 I = ei::options::resolutionIndex(List, Get("resolution"));
#if PLATFORM_ANDROID
	// A phone's anti-aliasing is FXAA or TAA (ei::graphics_options::mobileAaMethod), never an upscaler: no 67 % input.
	const float Scale = ei::options::viewScale(Get("render_scale"), CurrentDisplayMode(), List[size_t(I)], List[0]);
#else
	const float Scale = ei::graphics_options::aaViewScale(Get("q_aa"), ei::options::viewScale(Get("render_scale"), CurrentDisplayMode(), List[size_t(I)], List[0]));
#endif
	if (IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenPercentage")))
	{
		if (V->TestFlags(ECVF_ReadOnly) || (V->GetFlags() & ECVF_SetByMask) >= ECVF_SetByCommandline) return;
		const EConsoleVariableFlags Priority = EConsoleVariableFlags(FMath::Max(uint32(ECVF_SetByGameSetting), uint32(V->GetFlags() & ECVF_SetByMask)));
		V->Set(Scale * 100.0f, Priority);
		GScreenPercentage = Scale * 100.0f;
	}
}

float RenderScaleApplied()
{
	return GScreenPercentage;
}

int32 CurrentDisplayMode()
{
	// The option the window stands for: a borderless window kept for frame generation still reads as Fullscreen.
	const int32 Actual = ActualWindowMode();
	const int32 Stored = Get("display_mode");
	return Actual != Stored && ei::options::windowMode(Stored, HoldsBorderless(Get("rtx_frame_generation"))) == Actual ? Stored : Actual;
}

int32 ActualWindowMode()
{
	// The window as it is (a -windowed run's, not only the stored setting).
	EWindowMode::Type M = EWindowMode::Windowed;
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->GetWindow().IsValid())
	{
		M = GEngine->GameViewport->GetWindow()->GetWindowMode();
	}
	else if (const UGameUserSettings* U = UGameUserSettings::GetGameUserSettings())
	{
		M = U->GetFullscreenMode();
	}
	else
	{
		return Get("display_mode");
	}
	switch (M)
	{
	case EWindowMode::Windowed:
		return 0;
	case EWindowMode::Fullscreen:
		return 1;
	default:
		return 2;
	}
}
}  // namespace EIOptions
