// AMD FSR's frame-pacing swap chain is chosen once, by a read-only variable the plugin consults for
// the first window. A session that starts without frame generation keeps the engine's own swap
// chain; generating frames on that one asserts in the plugin, so EIFsr then waits for a restart.
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "GenericPlatform/GenericPlatformDriver.h"
#include "HAL/PlatformMisc.h"
#include "Misc/App.h"
#include "Misc/SecureHash.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DelayedAutoRegister.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "EIPortable.h"
#include "EIServerLaunch.h"

namespace
{
bool GPortableChosen = false, GPortableFailed = false;

// GitHub #372. The engine fixes the user folder at its first question, which the pak loader asks (<Saved>/Paks) before
// FileSystemReady. OnOutputDevicesInit is the last moment before that with the command line and the project known.
void ChoosePortableFolder()
{
	FString Given;
	if (FParse::Value(FCommandLine::Get(), TEXT("UserDir="), Given) || FParse::Param(FCommandLine::Get(), TEXT("run"))) return;
	const FString Home = EIPortable::HomeDir();
	if (EIPortable::State() == ei::portable::State::Off) return;
	// FPaths::ProjectUserDir as an installed game has it; asking it would fix the answer.
	const FString User = FPaths::Combine(FPlatformProcess::UserSettingsDir(), FApp::GetProjectName(), TEXT("Saved"));
	const ei::portable::Start Start = ei::portable::start(EIPortable::Native(Home), EIPortable::Native(FPaths::ConvertRelativePathToFull(User)));
	GPortableFailed = Start.failed;
	GPortableChosen = Start.portable;
	if (!Start.portable) return;
	FCommandLine::Append(*FString::Printf(TEXT(" -UserDir=\"%s/\""), *Home));
	FPaths::ProjectUserDir();  // the engine keeps the answer now: Shipping rewrites the command line later
}
#if PLATFORM_WINDOWS || PLATFORM_LINUX
const FDelayedAutoRegisterHelper PortableFolder(EDelayedRegisterRunPhase::StartOfEnginePreInit, []
{
	FCoreDelegates::OnOutputDevicesInit.AddStatic(&ChoosePortableFolder);
});
#endif

// GH-309. Shipping rebuilds the command line after FileSystemReady when the
// bootstrap executable passes the project name. Install server flags after
// that rewrite and before AppInit caches FApp::CanEverRender.
const FDelayedAutoRegisterHelper ServerLaunch(EDelayedRegisterRunPhase::TaskGraphSystemReady, []
{
	if (EIServer::Requested())
		FCommandLine::Append(TEXT(" -nullrhi -nosound -nosplash -RenderOffscreen -unattended -EINoStartMovies -EINoShaderWarmup -EINoRT"));
});

#if PLATFORM_ANDROID
// A phone draws at its screen's own size, as Godot does: the engine's device profiles draw 1280 wide and upsample,
// which looked blurry against Godot (owner, 2026-11-08). render_scale still scales the 3D view from there. A
// command-line value (-dpcvars is lower, -ini or ExecCmds higher) is left to the test that set it.
const FDelayedAutoRegisterHelper NativePhoneResolution(EDelayedRegisterRunPhase::PreRHIInit, []
{
	IConsoleVariable* Scale = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MobileContentScaleFactor"));
	if (Scale && !FParse::Param(FCommandLine::Get(), TEXT("EIEngineContentScale")))
	{
		Scale->Set(0.0f, ECVF_SetByCode);
	}
	// Hardware occlusion queries on the Retroid Pocket 5 cost more than they cull: in zone1 the render thread spent
	// 6.7 ms in InitViews and 4.2 ms waiting for query results, the GPU 6.6 ms more; without them zone1 and zone19 hold
	// 60 FPS at 1080p (records/android-rp5-2026-11-08.md). Godot culls by frustum alone.
	IConsoleVariable* Occlusion = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AllowOcclusionQueries"));
	if (Occlusion && !FParse::Param(FCommandLine::Get(), TEXT("EIEngineOcclusion")))
	{
		Occlusion->Set(0, ECVF_SetByCode);
	}
});
#endif
#if PLATFORM_DESKTOP
const FDelayedAutoRegisterHelper MigrateLocalSaves(EDelayedRegisterRunPhase::PreRHIInit, []
{
	if (EIServer::Requested()) return;
	FString CustomProfile;
	if (!FApp::IsInstalled() || FParse::Value(FCommandLine::Get(), TEXT("UserDir="), CustomProfile) || IsRunningCommandlet()) return;
	if (GPortableChosen) return;  // portable: Shipping dropped the switch from the line
	const FString Local = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("Saved"));
	const FString User = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	if (FPaths::IsSamePath(Local, User)) return;

	IFileManager& Files = IFileManager::Get();
	if (!Files.DirectoryExists(*(Local / TEXT("SaveGames")))) return;
	const FString Receipt = User / (TEXT("LocalSaves-") + FMD5::HashAnsiString(*Local) + TEXT(".txt"));
	if (Files.FileExists(*Receipt)) return;

	// Copy sidecars first. An existing global slot and its sidecars always win.
	TArray<FString> Saves;
	Files.FindFilesRecursive(Saves, *(Local / TEXT("SaveGames")), TEXT("*.sav"), true, false);
	bool bCopied = true;
	auto Copy = [&Files, &bCopied](const FString& Source, const FString& Target)
	{
		if (!Files.FileExists(*Source) || Files.FileExists(*Target)) return true;
		const FString Temp = Target + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const bool bOk = Files.MakeDirectory(*FPaths::GetPath(Target), true)
			&& Files.Copy(*Temp, *Source, false) == COPY_OK
			&& (Files.Move(*Target, *Temp, false) || Files.FileExists(*Target));
		Files.Delete(*Temp, false, false, true);
		bCopied &= bOk;
		return bOk;
	};
	for (const FString& Save : Saves)
	{
		if (Save.EndsWith(TEXT(".info.sav"))) continue;
		const FString Relative = Save.Mid(Local.Len() + 1);
		const FString Target = User / Relative;
		if (Files.FileExists(*Target)) continue;
		const FString SourceStem = FPaths::GetBaseFilename(Save, false);
		const FString TargetStem = FPaths::GetBaseFilename(Target, false);
		if (Copy(SourceStem + TEXT(".info.sav"), TargetStem + TEXT(".info.sav"))
			&& Copy(SourceStem + TEXT(".shot.png"), TargetStem + TEXT(".shot.png")))
		{
			Copy(Save, Target);
		}
	}
	for (const TCHAR* Relative : {TEXT("SaveGames/godot_import.txt"), TEXT("EICampaignRoots.cfg"), TEXT("EIOptions-GameFolder.txt"), TEXT("EIOptions.cfg")})
		Copy(Local / Relative, User / Relative);
	if (bCopied) FFileHelper::SaveStringToFile(Local, *Receipt);
});
#endif

#if PLATFORM_WINDOWS
// GitHub #147: the engine's bad-driver prompt only once per adapter and driver version. EIDriverWarning.cpp notes
// the started adapter and its driver; when the same adapter still has that driver, the prompt is turned off before
// the renderer starts (r.WarnOfBadDrivers is read there). A new driver, or a profile without the note, checks again.
const FDelayedAutoRegisterHelper KnownDriverPrompt(EDelayedRegisterRunPhase::PreRHIInit, []
{
	if (EIServer::Requested()) return;
	FString Text;
	TArray<FString> Lines;
	if (!FFileHelper::LoadFileToString(Text, *FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EIDriverWarning.txt")))
		|| Text.ParseIntoArrayLines(Lines) < 2)
	{
		return;
	}
	const FGPUDriverInfo Now = FPlatformMisc::GetGPUDriverInfo(Lines[0], false);
	IConsoleVariable* Warn = IConsoleManager::Get().FindConsoleVariable(TEXT("r.WarnOfBadDrivers"));
	if (Warn && Now.IsValid() && Now.UserDriverVersion == Lines[1])
	{
		Warn->Set(0, ECVF_SetByCode);
		UE_LOG(LogTemp, Display, TEXT("EIDriverWarning: known driver %s, prompt off"), *Lines[1]);
	}
});
#endif

// The plugin registers the variable after this module loads; both are done before the renderer.
const FDelayedAutoRegisterHelper FsrSwapChainChoice(EDelayedRegisterRunPhase::PreRHIInit, []
{
	if (EIServer::Requested()) return;
	IConsoleVariable* Proxy = IConsoleManager::Get().FindConsoleVariable(TEXT("r.FidelityFX.FI.OverrideSwapChainDX12"));
	if (!Proxy || Proxy->TestFlags(ECVF_Unregistered))
	{
		return;
	}
	FString File, Text;
	if (!FParse::Value(FCommandLine::Get(), TEXT("EIOptionsFile="), File) || File.IsEmpty())
	{
		File = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EIOptions.cfg"));  // EIOptions::Path
	}
	TArray<FString> Lines;
	if (FFileHelper::LoadFileToString(Text, *File) && Text.ParseIntoArrayLines(Lines) > 0)
	{
		// Match the merged row and the runtime gate. A conflicting profile belongs to DLSS
		// regardless of row order, before either provider can claim the first swap chain.
		bool bFsr = false, bDlss = false;
		for (const FString& Line : Lines)
		{
			if (Line.StartsWith(TEXT("fsr_frame_generation="))) bFsr = FCString::Atoi(*Line + 21) > 0;
			if (Line.StartsWith(TEXT("rtx_frame_generation="))) bDlss = FCString::Atoi(*Line + 21) > 0;
		}
		if (bFsr && !bDlss) Proxy->Set(1, ECVF_SetByCode);
	}
});
}

bool EIPortable::Chosen() { return GPortableChosen; }
bool EIPortable::StartFailed() { return GPortableFailed; }

IMPLEMENT_MODULE(FDefaultModuleImpl, CursedLandsEarly);
