#include "EIDiagnostics.h"
#include "EIShaderWarmup.h"
#include "PipelineStateCache.h"
#include "EIPadPanel.h"

#include "Dom/JsonObject.h"
#include "EIFormats_diagnostics.h"
#include "EIGameData.h"
#include "EIGameEngine.h"
#include "GameFramework/WorldSettings.h"
#include "EIGraphicsSettings.h"
#include "EIOptions.h"
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "EIStoneButton.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "Misc/CoreDelegates.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GeneralProjectSettings.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformOutputDevices.h"
#include "HAL/PlatformProcess.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/App.h"
#include "Misc/Base64.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Misc/OutputDeviceFile.h"
#include "Misc/Paths.h"
#include "RHI.h"
#include "Rendering/SlateRenderer.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#endif

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <commdlg.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogEIPerf, Display, All);
DEFINE_LOG_CATEGORY_STATIC(LogEIDiagnostics, Display, All);

namespace
{
FString DiagnosticsDir() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("crash")); }

FString DiagnosticsLogFile()
{
	return FPaths::ConvertRelativePathToFull(FPlatformOutputDevices::GetAbsoluteLogFilename());
}

// CrashReport.tail: the last lines of a log still being written.
const FString& DiagnosticsSession()
{
	static const FString Session = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	return Session;
}

FString LogTail(const FString& File, int32 Lines, const FString& Session = FString())
{
	FString Text;
	if (GLog) GLog->Flush();
	if (!FFileHelper::LoadFileToString(Text, *File, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite))
	{
		return FString();
	}
	if (!Session.IsEmpty() && !ei::diagnostics::logHasSession(TCHAR_TO_UTF8(*Text), TCHAR_TO_UTF8(*Session)))
	{
		return FString();
	}
	TArray<FString> Rows;
	Text.ParseIntoArrayLines(Rows, false);
	const int32 First = FMath::Max(0, Rows.Num() - Lines);
	FString Out;
	for (int32 I = First; I < Rows.Num(); ++I) Out += Rows[I] + LINE_TERMINATOR;
	return Out;
}

FString PreviousLogTail(const FString& File, const FString& Session, int32 Lines)
{
	// A legacy marker without a session ID still supplies report metadata.
	// A filename alone cannot tie its current contents to that marker.
	if (File.IsEmpty() || Session.IsEmpty()) return FString();
	if (File != DiagnosticsLogFile())
	{
		const FString Tail = LogTail(File, Lines, Session);
		if (!Tail.IsEmpty()) return Tail;
	}
	// Unreal rotates the shared filename at startup. Verify the session in each backup.
	const FString Folder = FPaths::GetPath(File);
	const FString Pattern = FPaths::GetBaseFilename(File) + BACKUP_LOG_FILENAME_POSTFIX + TEXT("*.") + FPaths::GetExtension(File);
	TArray<FString> Backups;
	IFileManager::Get().FindFiles(Backups, *FPaths::Combine(Folder, Pattern), true, false);
	Backups.Sort([](const FString& A, const FString& B) { return A > B; });
	for (const FString& Backup : Backups)
	{
		const FString Tail = LogTail(FPaths::Combine(Folder, Backup), Lines, Session);
		if (!Tail.IsEmpty()) return Tail;
	}
	return FString();
}

FString OptionsSummary()
{
	FString Out;
	for (const char* Name : {"display_mode", "resolution", "render_scale", "lighting_mode", "pt_mode", "rtx_upscaling", "rtx_frame_generation", "fsr_frame_generation", "camera_style", "control_mode", "vsync", "fps_limit"})
	{
		Out += FString::Printf(TEXT("%s=%d "), UTF8_TO_TCHAR(Name), EIOptions::Get(Name));
	}
	return Out;
}
}

UEIDiagnostics* UEIDiagnostics::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UEIDiagnostics>() : nullptr;
}

FString UEIDiagnostics::InfoText() const
{
	return FString::Printf(TEXT("version=%s\nsystem=%s\ngpu=%s\nrenderer=%s\noptions=%s\nlast=%s\nlog=%s\nlog_session=%s\npid=%d\ntime=%s\nstate=%s\nfocus=%s\n"), *EIFooter::Version(), *FPlatformMisc::GetOSVersion(),
		*GRHIAdapterName, GDynamicRHI ? GDynamicRHI->GetName() : TEXT("none"), *OptionsSummary(), *LastNote, *DiagnosticsLogFile(), *DiagnosticsSession(), FPlatformProcess::GetCurrentProcessId(), *FDateTime::Now().ToString(),
		*State, *Focus);
}

void UEIDiagnostics::WriteMarker()
{
	if (!Marker.IsEmpty()) FFileHelper::SaveStringToFile(InfoText(), *Marker, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

void UEIDiagnostics::ScanMarkers(const FString& Dir, bool bHandheld)
{
	// CrashReport.scan: a marker of a process that no longer runs is a session that
	// ended unexpectedly; another running instance's marker is left alone.
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Dir, TEXT("running_*.cfg")), true, false);
	const uint32 Own = FPlatformProcess::GetCurrentProcessId();
	// Markers record local time. Convert a legacy marker's UTC file timestamp to the same clock.
	const FTimespan LocalOffset = FTimespan::FromMinutes(FMath::RoundToInt((FDateTime::Now() - FDateTime::UtcNow()).GetTotalMinutes()));
	Crashes.Reset();
	PreviousClosed.Reset();
	for (const FString& File : Files)
	{
		const FString Path = FPaths::Combine(Dir, File);
		const int32 Pid = ei::diagnostics::markerPid(TCHAR_TO_UTF8(*File));
		// A phone runs one process of the app, and Android has no process query (a fatal error there): any other
		// marker is an earlier session's.
		if (Pid < 0 || uint32(Pid) == Own || (PLATFORM_DESKTOP && FPlatformProcess::IsApplicationRunning(uint32(Pid))))
		{
			continue;
		}
		TArray<uint8> Bytes;
		if (!FFileHelper::LoadFileToArray(Bytes, *Path) || Bytes.IsEmpty()) continue;
		FString Text;
		FFileHelper::BufferToString(Text, Bytes.GetData(), Bytes.Num());
		TArray<FString> Lines;
		if (!Text.ParseIntoArrayLines(Lines)) continue;
		std::vector<std::string> Utf8;
		for (const FString& L : Lines) Utf8.push_back(TCHAR_TO_UTF8(*L));
		const std::string Verdict = ei::diagnostics::leftMarkerVerdict(Utf8, bHandheld);
		if (Verdict == "crash")
		{
			const FDateTime WriteTime = IFileManager::Get().GetTimeStamp(*Path);
			FDateTime CrashTime = WriteTime != FDateTime::MinValue() ? WriteTime + LocalOffset : WriteTime;
			if (const FString* TimeRow = Lines.FindByPredicate([](const FString& Row) { return Row.StartsWith(TEXT("time="), ESearchCase::CaseSensitive); }))
			{
				FDateTime::Parse(TimeRow->RightChop(5), CrashTime);
			}
			Crashes.Add(FCrashMarker{Path, uint32(Pid), CrashTime, WriteTime, MoveTemp(Bytes), MoveTemp(Lines)});
			continue;
		}
		IFileManager::Get().Delete(*Path);
		if (Verdict != "standby")
		{
			PreviousClosed = UTF8_TO_TCHAR(Verdict.c_str());
			UE_LOG(LogTemp, Display, TEXT("EIDiagnostics: previous session %s (not a crash)"),
				Verdict == "background" ? TEXT("was closed by the system in the background") : TEXT("was closed without the focus, from the recent apps"));
		}
	}
	// CL-920: an interrupted launch must leave every unacknowledged session available.
	Crashes.Sort([](const FCrashMarker& A, const FCrashMarker& B)
	{
		if (A.Recorded != B.Recorded) return A.Recorded > B.Recorded;
		if (A.Written != B.Written) return A.Written > B.Written;
		return A.Path > B.Path;
	});
}

void UEIDiagnostics::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	UE_LOG(LogEIDiagnostics, Display, TEXT("session %s"), *DiagnosticsSession());
	if (GLog) GLog->Flush();
	// Test set-up: the marker a killed session would have left.
	if (FParse::Param(FCommandLine::Get(), TEXT("EICrashPlant")))
	{
		// -EICrashPlantState=background, -EICrashPlantFocus=out: a session the phone's system ended, or one closed from the
		// recent-apps screen.
		FString PlantState = TEXT("foreground"), PlantFocus = TEXT("in");
		FParse::Value(FCommandLine::Get(), TEXT("EICrashPlantState="), PlantState);
		FParse::Value(FCommandLine::Get(), TEXT("EICrashPlantFocus="), PlantFocus);
		FFileHelper::SaveStringToFile(FString::Printf(TEXT("version=test\nlast=zone planted\nlog=%s\nstate=%s\nfocus=%s\n"), *DiagnosticsLogFile(), *PlantState, *PlantFocus),
			*FPaths::Combine(DiagnosticsDir(), TEXT("running_99999999.cfg")));
	}
	// A phone or handheld; -EIHandheldMarkers tests that rule on a PC.
	const bool bHandheld = PLATFORM_ANDROID || PLATFORM_IOS || FParse::Param(FCommandLine::Get(), TEXT("EIHandheldMarkers"));
	ScanMarkers(DiagnosticsDir(), bHandheld);
	const uint32 Own = FPlatformProcess::GetCurrentProcessId();
	Marker = FPaths::Combine(DiagnosticsDir(), FString::Printf(TEXT("running_%u.cfg"), Own));
	WriteMarker();
	// CrashReport._notification: paused (background) and resumed, focus out and in; each writes the marker at once.
	LifeHandles[0] = FCoreDelegates::ApplicationWillEnterBackgroundDelegate.AddUObject(this, &UEIDiagnostics::SetLife, TEXT("background"), (const TCHAR*)nullptr);
	LifeHandles[1] = FCoreDelegates::ApplicationHasEnteredForegroundDelegate.AddUObject(this, &UEIDiagnostics::SetLife, TEXT("foreground"), (const TCHAR*)nullptr);
	LifeHandles[2] = FCoreDelegates::ApplicationWillDeactivateDelegate.AddUObject(this, &UEIDiagnostics::SetLife, (const TCHAR*)nullptr, TEXT("out"));
	LifeHandles[3] = FCoreDelegates::ApplicationHasReactivatedDelegate.AddUObject(this, &UEIDiagnostics::SetLife, (const TCHAR*)nullptr, TEXT("in"));
	// The two above are broadcast only on Android and iOS: on Windows a crash after Alt+Tab reported focus=in.
	if (FSlateApplication::IsInitialized())
	{
		ActivationHandle = FSlateApplication::Get().OnApplicationActivationStateChanged().AddUObject(this, &UEIDiagnostics::OnActivation);
	}
	Buckets.SetNumZeroed(int32(ei::diagnostics::buckets().size()) + 1);
	WindowStart = FPlatformTime::Seconds();
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UEIDiagnostics::Tick));
}

void UEIDiagnostics::SetLife(const TCHAR* NewState, const TCHAR* NewFocus)
{
	if (NewState) State = NewState;
	if (NewFocus) Focus = NewFocus;
	UE_LOG(LogTemp, Display, TEXT("EIDiagnostics: app %s"), NewState ? NewState : (FCString::Strcmp(NewFocus, TEXT("out")) == 0 ? TEXT("focus out") : TEXT("focus in")));
	if (GLog) GLog->Flush();
	WriteMarker();
}

void UEIDiagnostics::OnActivation(bool bActive)
{
	// Only a change: Slate also reports the state it already had.
	const TCHAR* NewFocus = bActive ? TEXT("in") : TEXT("out");
	if (Focus != NewFocus)
	{
		SetLife(nullptr, NewFocus);
	}
}

void UEIDiagnostics::Deinitialize()
{
	FCoreDelegates::ApplicationWillEnterBackgroundDelegate.Remove(LifeHandles[0]);
	FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Remove(LifeHandles[1]);
	FCoreDelegates::ApplicationWillDeactivateDelegate.Remove(LifeHandles[2]);
	FCoreDelegates::ApplicationHasReactivatedDelegate.Remove(LifeHandles[3]);
	if (ActivationHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(ActivationHandle);
	}
	FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
	// A clean quit removes the marker.
	if (!Marker.IsEmpty()) IFileManager::Get().Delete(*Marker);
	Super::Deinitialize();
}

void UEIDiagnostics::Note(const FString& What)
{
	LastNote = What;
	WriteMarker();
}

bool UEIDiagnostics::Tick(float Dt)
{
	// PerformanceLog: a bounded wall-clock histogram, no renderer queries.
	// CL-557: the whole frame (Dt is the last world step's slice when the engine split the frame).
	const double Ms = double(Cast<UEIGameEngine>(GEngine) ? UEIGameEngine::ShownFrameSeconds() : Dt) * 1000.0;
	// -EIHitchLog: each frame of 100 ms or more (-EIHitchLogMs=N: N ms or more), with the loading and shader work still
	// pending, at its time in the log.
	static const bool bHitchLog = FParse::Param(FCommandLine::Get(), TEXT("EIHitchLog"));
	static const double HitchMs = [] {double V = 100.0; FParse::Value(FCommandLine::Get(), TEXT("EIHitchLogMs="), V); return V;}();
	if (bHitchLog && Ms >= HitchMs)
		UE_LOG(LogEIPerf, Display, TEXT("slow frame %.0f ms async=%d precache=%d warmup=%d"), Ms, GetNumAsyncPackages(),
			int32(PipelineStateCache::NumActivePrecacheRequests()), EIShaderWarmup::Active() ? 1 : 0);
	// -EIFocusSmoke: Slate's activation as Alt+Tab sends it, out and back in; the marker file is read after each.
	static const bool bFocusSmoke = FParse::Param(FCommandLine::Get(), TEXT("EIFocusSmoke"));
	if (bFocusSmoke && FSlateApplication::IsInitialized() && FocusSmokeFrames < 2 && ++FocusSmokeStep >= 60)
	{
		FSlateApplication::Get().OnApplicationActivationChanged(FocusSmokeFrames == 1);
		FString File;
		FFileHelper::LoadFileToString(File, *Marker);
		(FocusSmokeFrames == 0 ? FocusSmokeOut : FocusSmokeIn) = File.Contains(TEXT("\nfocus=out")) ? TEXT("out") : File.Contains(TEXT("\nfocus=in")) ? TEXT("in") : TEXT("none");
		++FocusSmokeFrames;
	}
	++Frames;
	TotalMs += Ms;
	MaxMs = FMath::Max(MaxMs, Ms);
	Over25 += Ms > 25.0;
	Over50 += Ms > 50.0;
	Over100 += Ms > 100.0;
	++Buckets[ei::diagnostics::bucketOf(Ms)];
	const double Now = FPlatformTime::Seconds();
	static const double Interval = [] { double V = 30.0; FParse::Value(FCommandLine::Get(), TEXT("EIPerfInterval="), V); return V; }();
	// CL-557: the game world's pace over the same window, so a report saved during a slowdown tells a slow frame
	// from a slow clock: the world's seconds per real second, its speed (time dilation) and the world steps the
	// engine ran before each frame's own (UEIGameEngine, a long frame at the fast speed is split into many).
	const UWorld* PaceWorld = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr;
	const double WorldNow = PaceWorld ? PaceWorld->GetTimeSeconds() : 0.0;
	const auto* Stepper = Cast<UEIGameEngine>(GEngine);
	const int32 StepsNow = Stepper ? Stepper->StepsRun : 0;
	static const UWorld* WorldAtStart = nullptr;
	static double WorldSecondsAtStart = 0.0;
	static int32 StepsAtStart = 0;
	if (Now - WindowStart >= Interval && Frames > 0)
	{
		const std::vector<int> Counts(Buckets.GetData(), Buckets.GetData() + Buckets.Num());
		// A window that began in another world (a load) has no rate: -1.
		const double Real = FMath::Max(1e-3, Now - WindowStart);
		const double WorldRate = PaceWorld && PaceWorld == WorldAtStart ? (WorldNow - WorldSecondsAtStart) / Real : -1.0;
		const AWorldSettings* Settings = PaceWorld ? PaceWorld->GetWorldSettings() : nullptr;
		UE_LOG(LogEIPerf, Display, TEXT("perf: frames %d avg %.1f ms p95 %.1f ms max %.1f ms over25 %d over50 %d over100 %d world_rate %.2f dilation %.3f steps_per_frame %.2f held_frames %d dropped_ticks %lld step_ms %.1f"), Frames, TotalMs / Frames,
			ei::diagnostics::p95(Counts, Frames, MaxMs), MaxMs, Over25, Over50, Over100, WorldRate,
			Settings ? Settings->GetEffectiveTimeDilation() : 1.0f, double(StepsNow - StepsAtStart) / Frames,
			// CL-557: the frames whose early steps were held back as too dear, the ticks they dropped (since start),
			// and what an early world step costs.
			UEIGameEngine::StepCost.heldFrames, UEIGameEngine::StepCost.droppedTicks, UEIGameEngine::StepCost.cost * 1000.0);
		++PerfLines;
		WindowStart = Now;
		WorldAtStart = PaceWorld;
		WorldSecondsAtStart = WorldNow;
		StepsAtStart = StepsNow;
		Frames = Over25 = Over50 = Over100 = 0;
		TotalMs = MaxMs = 0.0;
		FMemory::Memzero(Buckets.GetData(), Buckets.Num() * sizeof(int32));
	}
	return true;
}

int32 UEIDiagnostics::ReportCount(EReport Scope) const
{
	if (Scope == EReport::CurrentSession) return 0;
	return Scope == EReport::LatestCrash ? FMath::Min(1, Crashes.Num()) : Crashes.Num();
}

FString UEIDiagnostics::ReportText(EReport Scope, int32 LogLines) const
{
	FString Out = TEXT("Cursed Lands report\n\nThis session:\n") + InfoText();
	for (int32 I = 0; I < ReportCount(Scope); ++I)
	{
		const TArray<FString>& Previous = Crashes[I].Lines;
		Out += TEXT("\nThe session that closed unexpectedly:\n") + FString::Join(Previous, TEXT("\n")) + TEXT("\n");
		FString File, Session;
		for (const FString& Row : Previous)
		{
			FString Key, Value;
			if (!Row.Split(TEXT("="), &Key, &Value)) continue;
			if (Key == TEXT("log")) File = Value;
			if (Key == TEXT("log_session")) Session = Value;
		}
		const FString Tail = PreviousLogTail(File, Session, LogLines);
		if (!Tail.IsEmpty()) Out += TEXT("\n--- its log ---\n") + Tail;
	}
	Out += TEXT("\n--- this log ---\n") + LogTail(DiagnosticsLogFile(), LogLines);
	return Out;
}

void UEIDiagnostics::AcknowledgePrevious(EReport Scope)
{
	// A second instance may have replaced a file or started using its PID since the dialog opened.
	// Keep the snapshot for another copy/save, but never retire the same path twice.
	for (int32 I = 0; I < ReportCount(Scope); ++I)
	{
		FCrashMarker& Crash = Crashes[I];
		if (Crash.Path.IsEmpty() || (PLATFORM_DESKTOP && FPlatformProcess::IsApplicationRunning(Crash.Pid))) continue;
		TArray<uint8> Bytes;
		if (IFileManager::Get().GetTimeStamp(*Crash.Path) == Crash.Written &&
			FFileHelper::LoadFileToArray(Bytes, *Crash.Path) && Bytes == Crash.Bytes &&
			IFileManager::Get().Delete(*Crash.Path))
		{
			Crash.Path.Reset();
		}
	}
}

bool UEIDiagnostics::WriteReport(EReport Scope, const FString& Path)
{
	if (!FFileHelper::SaveStringToFile(ReportText(Scope, ei::diagnostics::FileLines), *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
		return false;
	++ReportsSaved;
	LastSaved = Path;
	AcknowledgePrevious(Scope);
	return true;
}

FString UEIDiagnostics::SaveReport(EReport Scope)
{
	// CrashReport.save_dirs: where the player can reach it. -EICrashSaveDir for tests.
	TArray<FString> Dirs;
	FString Override;
	if (FParse::Value(FCommandLine::Get(), TEXT("EICrashSaveDir="), Override)) Dirs.Add(Override);
	const FString Home = FPlatformProcess::UserHomeDir();
	Dirs.Add(FPaths::Combine(Home, TEXT("Downloads")));
	Dirs.Add(FPlatformProcess::UserDir());
	Dirs.Add(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("reports")));
	const FString Name = FDateTime::Now().ToString(TEXT("CursedLands-report-%Y%m%d-%H%M%S.txt"));
	for (const FString& Dir : Dirs)
	{
		IFileManager::Get().MakeDirectory(*Dir, true);
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(Dir, Name));
		if (WriteReport(Scope, Path)) return Path;
	}
	return FString();
}

void UEIDiagnostics::CopyReport(EReport Scope)
{
	FPlatformApplicationMisc::ClipboardCopy(*ReportText(Scope, ei::diagnostics::ClipLines));
}

TSharedRef<SWidget> UEIDiagnostics::MakeBox(UWorld*, bool bPreviousSession, TFunction<void()> OnClose)
{
	const EReport Scope = bPreviousSession ? EReport::AllCrashes : EReport::CurrentSession;
	const FSlateFontInfo Font = EIUIFont::Info(FMath::Max(16, FSlateApplication::IsInitialized() ? 18 : 18));
	const auto Label = [&Font](const TCHAR* Text) { return SNew(STextBlock).Text(FText::FromString(EIText::T(Text))).Font(Font).ColorAndOpacity(EIUIFont::TextColor).Justification(ETextJustify::Center); };
	TSharedRef<SWidget> Box = SNew(SOverlay)
		+ SOverlay::Slot()[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(0, 0, 0, 0.6f))]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(640.0f)
			[
				SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(FColor(0x18, 0x14, 0x10))).Padding(20.0f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 12)[SNew(STextBlock).Text(FText::FromString(EIText::T(bPreviousSession ? TEXT("The game closed unexpectedly last time.") : TEXT("Export log")))).Font(Font).AutoWrapText(true).ColorAndOpacity(EIUIFont::TextColor).Justification(ETextJustify::Center)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[SNew(SButton).ToolTipText(FText::FromString(EIText::T(TEXT("Saves the report as a text file in a folder you can open: Download on Android, Downloads on a computer. The box shows where."))))
						.OnClicked_Lambda([this, Scope]() { SaveReport(Scope); return FReply::Handled(); })[Label(TEXT("Save report"))]]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[SNew(SButton).ToolTipText(FText::FromString(EIText::T(TEXT("Copies the system information and the log's last lines, to paste into a message or a bug report."))))
						.OnClicked_Lambda([this, Scope]() { CopyReport(Scope); return FReply::Handled(); })[Label(TEXT("Copy to clipboard"))]]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[SNew(SButton).Visibility(bPreviousSession ? EVisibility::Visible : EVisibility::Collapsed)
						.ToolTipText(FText::FromString(EIText::T(TEXT("Turns off enhanced graphics and automatic detection, then continues startup."))))
						.OnClicked_Lambda([OnClose]()
						{
							// CrashReportBox's recovery (gfx_detect.gd original_recovery_values): the Low preset without
							// automatic detection or antialiasing, the first frame cap, render scale at most 2.
							ei::options::Values Basic = EIOptions::Values();
							const int32 Scale = Basic.count("render_scale") ? Basic["render_scale"] : 2;
							for (const auto& [Name, Value] : EIGraphicsSettings::PresetValues(2)) Basic[Name] = Value;
							Basic["auto_graphics"] = 0;
							Basic["q_aa"] = 0;
							Basic["fps_limit"] = 1;
							Basic["render_scale"] = FMath::Min(Scale, 2);
							if (EIOptions::Commit(Basic) && OnClose) OnClose();  // AUD-c3c9731
							return FReply::Handled();
						})[Label(TEXT("Use basic graphics"))]]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)[SNew(STextBlock).Text_Lambda([this]() { return FText::FromString(LastSaved); }).Font(Font).AutoWrapText(true).ColorAndOpacity(EIUIFont::TextColor)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[SNew(SButton).OnClicked_Lambda([OnClose]() { if (OnClose) OnClose(); return FReply::Handled(); })[Label(TEXT("OK"))]]
				]
			]
		];
	const TSharedRef<SEIPadControls> Pad = SNew(SEIPadControls)[Box];
	Pad->OnCancel = OnClose;
	return Pad;
}

void UEIDiagnostics::Fields(FJsonObject& J) const
{
	J.SetBoolField(TEXT("crash_marker"), !Marker.IsEmpty() && IFileManager::Get().FileExists(*Marker));
	J.SetNumberField(TEXT("crash_previous_lines"), HasPrevious() ? Crashes[0].Lines.Num() : 0);
	J.SetStringField(TEXT("crash_previous_closed"), PreviousClosed);  // "background", "recent_apps": noted, not offered
	J.SetStringField(TEXT("crash_marker_state"), State + TEXT("/") + Focus);
	J.SetStringField(TEXT("crash_focus_smoke"), FocusSmokeOut + TEXT("/") + FocusSmokeIn);  // -EIFocusSmoke: the file after out, after in
	J.SetNumberField(TEXT("perf_lines"), PerfLines);
	J.SetNumberField(TEXT("reports_saved"), ReportsSaved);
	J.SetStringField(TEXT("report_last"), LastSaved);
}

// ---- Save export and import (ui/save_transfer.gd)
namespace EISaveTransfer
{
namespace
{
class FBackupSaveReader : public FMemoryReader
{
public:
	explicit FBackupSaveReader(const TArray<uint8>& Bytes) : FMemoryReader(Bytes, true)
	{
		ArMaxSerializeSize = Bytes.Num();
	}
};

bool IsWorldMember(const FString& Name)
{
	return Name.EndsWith(TEXT(".sav")) && !Name.EndsWith(TEXT(".info.sav"));
}

bool IsCampaignSave(const TArray<uint8>& Bytes, const FString& CampaignId)
{
	if (!ei::diagnostics::engineSave(Bytes.GetData(), size_t(Bytes.Num()))) return false;
	FBackupSaveReader Reader(Bytes);
	// GameplayStatics' UE5 GVAS header. Its loader does not surface archive errors,
	// so read the header and the known campaign class with a checked archive.
	Reader.Seek(4); // GVAS
	int32 HeaderVersion = 0;
	Reader << HeaderVersion;
	if (HeaderVersion != 3) return false;
	FPackageFileVersion PackageVersion;
	FEngineVersion EngineVersion;
	int32 CustomVersionFormat = 0;
	Reader << PackageVersion;
	Reader << EngineVersion;
	Reader << CustomVersionFormat;
	if (Reader.IsError() || CustomVersionFormat != int32(ECustomVersionSerializationFormat::Optimized)) return false;
	const int64 VersionsOffset = Reader.Tell();
	int32 VersionCount = 0;
	Reader << VersionCount;
	constexpr int64 VersionBytes = 5 * sizeof(int32); // FGuid and version number
	if (Reader.IsError() || VersionCount < 0 || VersionCount > (Reader.TotalSize() - Reader.Tell()) / VersionBytes) return false;
	Reader.Seek(VersionsOffset);
	FCustomVersionContainer CustomVersions;
	CustomVersions.Serialize(Reader, ECustomVersionSerializationFormat::Optimized);
	Reader.SetUEVer(PackageVersion);
	Reader.SetEngineVer(EngineVersion);
	Reader.SetCustomVersions(CustomVersions);
	FString ClassName;
	Reader << ClassName;
	if (Reader.IsError() || ClassName != UEISaveGame::StaticClass()->GetPathName() || Reader.AtEnd()) return false;
	FObjectAndNameAsStringProxyArchive Archive(Reader, false);
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->Serialize(Archive);
	return !Archive.IsError() && Reader.AtEnd() && UEISaveGame::Readable(Save->Version)
		&& !Save->Map.IsEmpty() && Save->CampaignId == CampaignId;
}

bool BuildBackup(FString& Out, FString& Error, const FString& Directory, const FString& CampaignId)
{
	Out.Reset();
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Directory, TEXT("*")), true, false);
	TSharedRef<FJsonObject> Members = MakeShared<FJsonObject>();
	long long Encoded = 0;
	for (const FString& File : Files)
	{
		if (!ei::diagnostics::validSaveMember(TCHAR_TO_UTF8(*File))) continue;
		if (Members->Values.Num() >= ei::diagnostics::BackupMemberLimit)
		{
			Error = EIText::T(TEXT("The saves are too large for one backup. Delete some saves and export again."));
			return false;
		}
		TArray<uint8> Bytes;
		// Audit 2026-11-10 P2: an unreadable member fails the export; its readable sidecars never go alone.
		if (!FFileHelper::LoadFileToArray(Bytes, *FPaths::Combine(Directory, File)))
		{
			Error = EIText::T(TEXT("A save could not be read. Nothing was exported."));
			return false;
		}
		Encoded += ei::diagnostics::base64Chars(Bytes.Num());
		if (!ei::diagnostics::backupFits(Encoded))
		{
			Error = EIText::T(TEXT("The saves are too large for one backup. Delete some saves and export again."));
			return false;
		}
		Members->SetStringField(File, FBase64::Encode(Bytes));
	}
	TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("format"), UTF8_TO_TCHAR(ei::diagnostics::BackupFormat));
	Root->SetNumberField(TEXT("version"), 1);
	Root->SetStringField(TEXT("campaign_id"), CampaignId);
	Root->SetObjectField(TEXT("files"), Members);
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
	FJsonSerializer::Serialize(Root, Writer);
	// The envelope too: Restore refuses a text longer than the limit.
	if (!ei::diagnostics::backupFits(Out.Len()))
	{
		Out.Reset();
		Error = EIText::T(TEXT("The saves are too large for one backup. Delete some saves and export again."));
		return false;
	}
	return true;
}

FString Restore(const FString& Text, int32* OutCount, const FString& Directory, const FString& CampaignId,
	const FString& Prefix, TFunctionRef<bool(const TArray<uint8>&, const FString&)> Write)
{
	if (OutCount) *OutCount = 0;
	if (Text.Len() > ei::diagnostics::BackupLimit) return EIText::T(TEXT("Save backup is too large."));
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	int32 Version = 0;
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid() || Root->GetStringField(TEXT("format")) != UTF8_TO_TCHAR(ei::diagnostics::BackupFormat) || !Root->TryGetNumberField(TEXT("version"), Version) || Version != 1)
	{
		return EIText::T(TEXT("This is not a Cursed Lands save backup."));
	}
	if (Root->GetStringField(TEXT("campaign_id")) != CampaignId)
	{
		return EIText::T(TEXT("This backup belongs to a different campaign. Switch game files before importing it."));
	}
	const TSharedPtr<FJsonObject>* Members = nullptr;
	if (!Root->TryGetObjectField(TEXT("files"), Members) || !Members->IsValid()) return EIText::T(TEXT("Invalid file in the save backup."));
	if ((*Members)->Values.Num() > ei::diagnostics::BackupMemberLimit) return EIText::T(TEXT("Too many saves in the backup."));
	TMap<FString, TArray<uint8>> Decoded;
	int64 Total = 0;
	for (const auto& Pair : (*Members)->Values)
	{
		const FString Member(*Pair.Key);
		FString Encoded;
		if (!ei::diagnostics::validSaveMember(TCHAR_TO_UTF8(*Member)) || !Pair.Value->TryGetString(Encoded)) return EIText::T(TEXT("Invalid file in the save backup."));
		TArray<uint8> Bytes;
		if (!FBase64::Decode(Encoded, Bytes) || Bytes.IsEmpty() || FBase64::Encode(Bytes) != Encoded) return EIText::T(TEXT("Damaged save backup."));
		if (IsWorldMember(Member) && !IsCampaignSave(Bytes, CampaignId))
		{
			return EIText::T(TEXT("The backup contains an invalid save or a save from a different campaign."));
		}
		Total += Bytes.Num();
		if (Total > ei::diagnostics::BackupLimit) return EIText::T(TEXT("Save backup is too large."));
		Decoded.Add(Member, MoveTemp(Bytes));
	}
	for (const auto& Pair : Decoded)
	{
		if (IFileManager::Get().FileExists(*FPaths::Combine(Directory, Prefix + Pair.Key))) return EIText::T(TEXT("These saves were just imported. Try again in a moment."));
	}
	IFileManager::Get().MakeDirectory(*Directory, true);
	TArray<FString> Written;
	int32 Count = 0;
	for (const auto& Pair : Decoded)
	{
		const FString Dest = FPaths::Combine(Directory, Prefix + Pair.Key);
		// The writer can fail after creating the destination and writing part of it.
		Written.Add(Dest);
		if (!Write(Pair.Value, Dest))
		{
			for (const FString& Path : Written) IFileManager::Get().Delete(*Path);
			return EIText::T(TEXT("Could not write saves. Check free storage."));
		}
		Count += IsWorldMember(Pair.Key);
	}
	if (OutCount) *OutCount = Count;
	FString Message = EIText::T(TEXT("%d saves imported into new slots."));
	Message.ReplaceInline(TEXT("%d"), *FString::FromInt(Count));
	return Message;
}
}

bool BuildBackup(FString& Out, FString& Error)
{
	return BuildBackup(Out, Error, EISaves::Directory(), EISaves::CampaignId());
}

FString Backup()
{
	FString Out, Error;
	return BuildBackup(Out, Error) ? Out : FString();
}

FString Restore(const FString& Text, int32* OutCount)
{
	const FString Prefix = FString::Printf(TEXT("import_%lld_"), FDateTime::UtcNow().ToUnixTimestamp());
	return Restore(Text, OutCount, EISaves::Directory(), EISaves::CampaignId(), Prefix,
		[](const TArray<uint8>& Bytes, const FString& Path) { return FFileHelper::SaveArrayToFile(Bytes, *Path); });
}

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
constexpr TCHAR TestCampaign[] = TEXT("cursed_lands");
constexpr TCHAR TestPrefix[] = TEXT("import_test_");
constexpr auto BackupTestFlags = (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter;

FString BackupTestDirectory()
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("SaveGames/Tests"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
}

TArray<uint8> BackupTestSave(const TCHAR* Campaign)
{
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->CampaignId = Campaign;
	Save->Map = TEXT("zone1");
	Save->Mob = TEXT("zone1");
	TArray<uint8> Bytes;
	UGameplayStatics::SaveGameToMemory(Save, Bytes);
	return Bytes;
}

FString BackupTestText(const TArray<uint8>& World)
{
	return FString::Printf(TEXT("{\"format\":\"%s\",\"version\":1,\"campaign_id\":\"%s\",\"files\":{\"quick.info.sav\":\"AQ==\",\"quick.sav\":\"%s\"}}"),
		UTF8_TO_TCHAR(ei::diagnostics::BackupFormat), TestCampaign, *FBase64::Encode(World));
}

bool WriteBackupTestFile(const TArray<uint8>& Bytes, const FString& Path)
{
	return FFileHelper::SaveArrayToFile(Bytes, *Path);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBackupRejectsInvalidWorld, "CursedLands.Development.Saves.BackupRejectsInvalidWorld", BackupTestFlags)
bool FEIBackupRejectsInvalidWorld::RunTest(const FString& Parameters)
{
	const FString Directory = BackupTestDirectory();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const TArray<uint8> Whole = BackupTestSave(TestCampaign);
	const TArray<uint8> TagOnly = {'G', 'V', 'A', 'S', 3};
	TArray<uint8> Truncated = Whole;
	Truncated.SetNum(Whole.Num() - 1);
	const TArray<uint8> Foreign = BackupTestSave(TEXT("lost_in_astral"));
	TestTrue(TEXT("the old tag check accepts the five-byte save"), ei::diagnostics::engineSave(TagOnly.GetData(), TagOnly.Num()));
	const FString Expected = EIText::T(TEXT("The backup contains an invalid save or a save from a different campaign."));
	int32 Count = INDEX_NONE;
	for (const TArray<uint8>* World : {&TagOnly, static_cast<const TArray<uint8>*>(&Truncated), &Foreign})
	{
		TestEqual(TEXT("the world is refused before any member is written"), Restore(BackupTestText(*World), &Count,
			Directory, TestCampaign, TestPrefix, WriteBackupTestFile), Expected);
		TestEqual(TEXT("the failed backup imports zero worlds"), Count, 0);
		TestFalse(TEXT("no destination created"), IFileManager::Get().DirectoryExists(*Directory));
	}
	Restore(BackupTestText(Whole), &Count, Directory, TestCampaign, TestPrefix, WriteBackupTestFile);
	TestEqual(TEXT("a current campaign save imports"), Count, 1);
	TestTrue(TEXT("the world now exists"), IFileManager::Get().FileExists(*FPaths::Combine(Directory, TEXT("import_test_quick.sav"))));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBackupRollsBackPartialWrite, "CursedLands.Development.Saves.BackupRollsBackPartialWrite", BackupTestFlags)
bool FEIBackupRollsBackPartialWrite::RunTest(const FString& Parameters)
{
	const FString Directory = BackupTestDirectory();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Text = BackupTestText(BackupTestSave(TestCampaign));
	int32 Count = INDEX_NONE, Writes = 0;
	const FString Failed = Restore(Text, &Count, Directory, TestCampaign, TestPrefix,
		[this, &Writes](const TArray<uint8>& Bytes, const FString& Path)
		{
			if (++Writes == 1)
			{
				TestTrue(TEXT("the sidecar is written first"), Path.EndsWith(TEXT(".info.sav")));
				return WriteBackupTestFile(Bytes, Path);
			}
			TestTrue(TEXT("the main slot gets a short write"), IsWorldMember(Path));
			const TArray<uint8> Partial(Bytes.GetData(), 5);
			TestTrue(TEXT("the failed writer creates a partial destination"), WriteBackupTestFile(Partial, Path));
			return false;
		});
	TestEqual(TEXT("the error reaches the player"), Failed, EIText::T(TEXT("Could not write saves. Check free storage.")));
	TestEqual(TEXT("the failed backup imports zero worlds"), Count, 0);
	TestEqual(TEXT("both members reached the writer"), Writes, 2);
	TArray<FString> Left;
	IFileManager::Get().FindFiles(Left, *FPaths::Combine(Directory, TEXT("*.sav")), true, false);
	TestEqual(TEXT("neither a ghost save nor its sidecar remains"), Left.Num(), 0);
	Restore(Text, &Count, Directory, TestCampaign, TestPrefix, WriteBackupTestFile);
	TestEqual(TEXT("retry can reuse the exact same slot names"), Count, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBackupMemberLimit, "CursedLands.Development.Saves.BackupMemberLimit", BackupTestFlags)
bool FEIBackupMemberLimit::RunTest(const FString& Parameters)
{
	const FString Directory = BackupTestDirectory();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	const FString Source = FPaths::Combine(Directory, TEXT("source"));
	const FString Destination = FPaths::Combine(Directory, TEXT("destination"));
	IFileManager::Get().MakeDirectory(*Source, true);
	TestTrue(TEXT("a real save is present"), WriteBackupTestFile(BackupTestSave(TestCampaign), FPaths::Combine(Source, TEXT("quick.sav"))));
	const TArray<uint8> Sidecar = {1};
	for (int32 I = 0; I < 999; ++I)
	{
		if (!TestTrue(TEXT("small sidecar fixture"), WriteBackupTestFile(Sidecar, FPaths::Combine(Source, FString::Printf(TEXT("save%d.info.sav"), I))))) return false;
	}
	FString Text, Error;
	TestTrue(TEXT("1,000 members can export"), BuildBackup(Text, Error, Source, TestCampaign));
	TestTrue(TEXT("well below the size limit"), Text.Len() < 1024 * 1024);
	int32 Count = INDEX_NONE;
	Restore(Text, &Count, Destination, TestCampaign, TestPrefix, WriteBackupTestFile);
	TestEqual(TEXT("the boundary export restores its world"), Count, 1);
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Destination, TEXT("*")), true, false);
	TestEqual(TEXT("the boundary export restores all members"), Files.Num(), 1000);
	TestTrue(TEXT("one extra member"), WriteBackupTestFile(Sidecar, FPaths::Combine(Source, TEXT("extra.shot.png"))));
	TestFalse(TEXT("1,001 members cannot export"), BuildBackup(Text, Error, Source, TestCampaign));
	TestTrue(TEXT("no text is offered for the oversized bundle"), Text.IsEmpty());
	return true;
}

// AUD-dc6a8fc, FIX-bcc7213: an export that its own import could not take back, or that misses a save, fails.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBackupWholeOrNothing, "CursedLands.Development.Saves.BackupIsWholeOrNothing", BackupTestFlags)
bool FEIBackupWholeOrNothing::RunTest(const FString& Parameters)
{
	const FString Directory = BackupTestDirectory();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	IFileManager::Get().MakeDirectory(*Directory, true);
	const FString Held = FPaths::Combine(Directory, TEXT("quick.sav"));
	TestTrue(TEXT("two saves"), WriteBackupTestFile(BackupTestSave(TestCampaign), Held)
		&& WriteBackupTestFile(BackupTestSave(TestCampaign), FPaths::Combine(Directory, TEXT("slot1.sav"))));
	FString Text, Error;
	TestTrue(TEXT("they export"), BuildBackup(Text, Error, Directory, TestCampaign) && Error.IsEmpty());
	{
		// Another program holds one of them and shares it with nobody.
		const TUniquePtr<IFileHandle> Lock(IPlatformFile::GetPlatformPhysical().OpenWrite(*Held, true, false));
		if (!TestTrue(TEXT("one is held"), Lock.IsValid())) return false;
		Error.Reset();
		TestFalse(TEXT("a save that cannot be read fails the export (before: it was left out)"), BuildBackup(Text, Error, Directory, TestCampaign));
		TestTrue(TEXT("with nothing to write, and a reason"), Text.IsEmpty() && !Error.IsEmpty());
	}
	Error.Reset();
	TestTrue(TEXT("let go, they export again"), BuildBackup(Text, Error, Directory, TestCampaign));
	TArray<uint8> Large;
	Large.SetNumZeroed(50 * 1024 * 1024);  // 64 MiB is the import's limit, and 48 MiB fill it as base64
	if (!TestTrue(TEXT("a large save"), WriteBackupTestFile(Large, FPaths::Combine(Directory, TEXT("slot2.sav"))))) return false;
	TestFalse(TEXT("a bundle the import would refuse fails the export (before: it succeeded)"), BuildBackup(Text, Error, Directory, TestCampaign));
	TestTrue(TEXT("with nothing to write, and a reason"), Text.IsEmpty() && !Error.IsEmpty());
	return !HasAnyErrors();
}
#endif

FString ExportToFile(const FString& Path)
{
	FString Text, Error;
	if (!BuildBackup(Text, Error)) return Error;
	return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ? EIText::T(TEXT("Saves exported.")) : EIText::T(TEXT("Could not export saves."));
}

FString ImportFromFile(const FString& Path, int32* OutCount)
{
	FString Text;
	if (IFileManager::Get().FileSize(*Path) > ei::diagnostics::BackupLimit || !FFileHelper::LoadFileToString(Text, *Path))
	{
		return EIText::T(TEXT("The backup cannot be read or is too large."));
	}
	return Restore(Text, OutCount);
}

bool ChooseFile(bool bSave, FString& InOutPath)
{
#if PLATFORM_WINDOWS
	TCHAR Buffer[1024] = {};
	FCString::Strncpy(Buffer, *InOutPath, 1024);
	const FString Kind = EIText::T(TEXT("Cursed Lands saves"));
	FString Filter = Kind + TEXT("|*.eisaves|");
	TArray<TCHAR> FilterChars(*Filter, Filter.Len() + 2);
	for (TCHAR& C : FilterChars) if (C == TEXT('|')) C = 0;
	FilterChars.Last() = 0;
	OPENFILENAMEW Dialog = {};
	Dialog.lStructSize = sizeof(Dialog);
	Dialog.lpstrFilter = FilterChars.GetData();
	Dialog.lpstrFile = Buffer;
	Dialog.nMaxFile = 1024;
	Dialog.lpstrDefExt = TEXT("eisaves");
	Dialog.Flags = OFN_NOCHANGEDIR | (bSave ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
	const bool bChosen = bSave ? GetSaveFileNameW(&Dialog) != 0 : GetOpenFileNameW(&Dialog) != 0;
	if (bChosen) InOutPath = Buffer;
	return bChosen;
#else
	return false;
#endif
}
}

// ---- The menu's footer: the version and the update check.
namespace EIFooter
{
FString Version()
{
	return GetDefault<UGeneralProjectSettings>()->ProjectVersion;
}

namespace
{
struct FUpdateState
{
	enum EState { Idle, Checking, Current, Available, Failed } State = Idle;
	FString Latest;
	double LastAttempt = -1000.0;
	ei::diagnostics::ReleaseCache Cache;
	bool bLoaded = false;
};
FUpdateState& Update() { static FUpdateState S; return S; }
using ei::diagnostics::ReleasePlatform;
#if PLATFORM_WINDOWS && PLATFORM_CPU_X86_FAMILY
constexpr ReleasePlatform BuildPlatform = ReleasePlatform::Windows;
#elif PLATFORM_LINUX && PLATFORM_CPU_X86_FAMILY
constexpr ReleasePlatform BuildPlatform = ReleasePlatform::Linux;
#elif PLATFORM_MAC && PLATFORM_CPU_ARM_FAMILY
constexpr ReleasePlatform BuildPlatform = ReleasePlatform::Mac;
#elif PLATFORM_ANDROID && PLATFORM_CPU_ARM_FAMILY
constexpr ReleasePlatform BuildPlatform = ReleasePlatform::Android;
#else
constexpr ReleasePlatform BuildPlatform = ReleasePlatform::Unknown;
#endif
int64 UnixNow() { return FDateTime::UtcNow().ToUnixTimestamp(); }
// ReleaseCheck.CACHE (user://release-check.cfg): the tag, the attempt, its result and the retry time.
FString CachePath() { return FPaths::ProjectSavedDir() / TEXT("release-check.json"); }
void SaveCache()
{
	const ei::diagnostics::ReleaseCache& C = Update().Cache;
	const FString Text = FString::Printf(TEXT("{\"package\":\"%s\",\"tag\":\"%s\",\"attempt\":%lld,\"ok\":%s,\"retry_at\":%lld}"),
		UTF8_TO_TCHAR(ei::diagnostics::packageSuffix(BuildPlatform)),
		*FString(UTF8_TO_TCHAR(C.tag.c_str())).ReplaceCharWithEscapedChar(), C.attempt, C.ok ? TEXT("true") : TEXT("false"), C.retryAt);
	FFileHelper::SaveStringToFile(Text, *CachePath());
}
// _restore_state: Available when the cached tag is newer, Current after a good check.
void RestoreState()
{
	FUpdateState& S = Update();
	S.Latest = UTF8_TO_TCHAR(S.Cache.tag.c_str());
	S.State = ei::diagnostics::newerStable(S.Cache.tag, TCHAR_TO_UTF8(*Version())) ? FUpdateState::Available
		: S.Cache.ok ? FUpdateState::Current : FUpdateState::Idle;
}
void LoadCache()
{
	FUpdateState& S = Update();
	if (S.bLoaded) return;
	S.bLoaded = true;
	FString Text, Package;
	TSharedPtr<FJsonObject> Json;
	if (FFileHelper::LoadFileToString(Text, *CachePath()) && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Json) && Json.IsValid())
	{
		FString Tag;
		double Attempt = 0, Retry = 0;
		bool bOk = false;
		Json->TryGetStringField(TEXT("package"), Package);
		Json->TryGetStringField(TEXT("tag"), Tag);
		Json->TryGetNumberField(TEXT("attempt"), Attempt);
		Json->TryGetNumberField(TEXT("retry_at"), Retry);
		Json->TryGetBoolField(TEXT("ok"), bOk);
		S.Cache = {TCHAR_TO_UTF8(*Tag), int64(Attempt), bOk, int64(Retry)};
	}
	ei::diagnostics::restorePlatformRelease(S.Cache, TCHAR_TO_UTF8(*Package), BuildPlatform, UnixNow());
	RestoreState();
}

bool ReadRelease(const FString& Body)
{
	TSharedPtr<FJsonObject> Json;
	const TArray<TSharedPtr<FJsonValue>>* Assets = nullptr;
	FString Tag;
	bool bDraft = true, bPre = true;
	if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Body), Json) || !Json.IsValid()
		|| !Json->TryGetStringField(TEXT("tag_name"), Tag) || !Json->TryGetBoolField(TEXT("draft"), bDraft)
		|| !Json->TryGetBoolField(TEXT("prerelease"), bPre) || bDraft || bPre
		|| !Json->TryGetArrayField(TEXT("assets"), Assets)) return false;
	const auto ReleaseTag = ei::diagnostics::versionParts(TCHAR_TO_UTF8(*Tag));
	if (!ReleaseTag.valid || !ReleaseTag.preview.empty()) return false;
	std::vector<std::string> Names;
	for (const auto& Entry : *Assets)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		FString Name;
		if (Entry && Entry->TryGetObject(Object) && Object->IsValid() && (*Object)->TryGetStringField(TEXT("name"), Name))
			Names.emplace_back(TCHAR_TO_UTF8(*Name));
	}
	// A release without a game package for this platform offers no update here.
	auto& Cache = Update().Cache;
	Cache.tag = ei::diagnostics::platformVersion(Names, BuildPlatform);
	Cache.ok = true;
	return true;
}
const TCHAR* ReleasesApi = TEXT("https://api.github.com/repos/TheWWWorm/CursedLands/releases/latest");
const TCHAR* ReleasesPage = TEXT("https://github.com/TheWWWorm/CursedLands/releases");

void CheckNow(bool bManual = true)
{
	// ReleaseCheck.check_now: read-only; only an explicit click opens a browser.
	LoadCache();
	FUpdateState& S = Update();
	const int64 Now = UnixNow();
	if (!ei::diagnostics::releaseDue(S.Cache, bManual, S.State == FUpdateState::Checking, Now)) return;
	S.Cache.attempt = Now;
	S.Cache.ok = false;
	SaveCache();
	S.State = FUpdateState::Checking;
	S.LastAttempt = FPlatformTime::Seconds();
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(ReleasesApi);
	Request->SetVerb(TEXT("GET"));
	Request->SetHeader(TEXT("Accept"), TEXT("application/vnd.github+json"));
	Request->SetHeader(TEXT("User-Agent"), TEXT("CursedLands"));
	Request->OnProcessRequestComplete().BindLambda([](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
		{
			FUpdateState& S = Update();
			S.State = FUpdateState::Failed;
			const int32 Code = Response.IsValid() ? Response->GetResponseCode() : 0;
			if (Code == 403 || Code == 429)
			{
				// GitHub's rate limit: the next try after Retry-After or the limit's reset.
				const FString After = Response->GetHeader(TEXT("Retry-After")), Reset = Response->GetHeader(TEXT("X-RateLimit-Reset"));
				S.Cache.retryAt = ei::diagnostics::releaseRetry(UnixNow(), After.IsNumeric() ? FCString::Atoi64(*After) : -1, Reset.IsNumeric() ? FCString::Atoi64(*Reset) : -1);
			}
			ON_SCOPE_EXIT
			{
				SaveCache();
				if (S.State == FUpdateState::Failed && ei::diagnostics::newerStable(S.Cache.tag, TCHAR_TO_UTF8(*Version()))) RestoreState();
			};
			if (!bOk || !Response.IsValid() || Code != 200 || Response->GetContentLength() > 524288) return;
			if (ReadRelease(Response->GetContentAsString())) RestoreState();
		});
	Request->ProcessRequest();
}
}

// BuildVersion._layout: UiScale.font_px(k, 0), 16 pixels at least, in a corner 16 pixels in.
static int32 Pixels()
{
	FVector2D Size(800.0, 600.0);
	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->GetViewportSize(Size);
	}
	const float K = FMath::Min(float(Size.X) / 800.0f, float(Size.Y) / 600.0f);
	return FMath::Max(16, FMath::RoundToInt(800.0f * K * 0.01733f));
}

float Height()
{
	return FMath::Max(36.0f, float(Pixels()) * 1.8f) + 16.0f;
}

TWeakPtr<SWidget> UpdateButtonWidget;

TSharedPtr<SWidget> UpdateButton()
{
	return UpdateButtonWidget.Pin();
}

void PressUpdate()
{
	FUpdateState& S = Update();
	if (S.State == FUpdateState::Available) FPlatformProcess::LaunchURL(ReleasesPage, nullptr, nullptr);
	else if (S.State != FUpdateState::Checking) CheckNow(true);
}

FString AvailableVersion()
{
	return Update().State == FUpdateState::Available ? Update().Latest : FString();
}

void AutomaticUpdateCheck()
{
	// ReleaseCheck.automatic: tools, smoke runs, unattended and editor runs never contact GitHub on their own.
	LoadCache();
	const TCHAR* Cmd = FCommandLine::Get();
	FString Fixture;
	if (FApp::IsUnattended() && FParse::Value(Cmd, TEXT("EIReleaseFixture="), Fixture))
	{
		// Exercise the real footer offline, leaving the on-disk cache alone.
		FString Body;
		if (FFileHelper::LoadFileToString(Body, *Fixture) && ReadRelease(Body)) RestoreState();
		else Update().State = FUpdateState::Failed;
		return;
	}
	if (GIsEditor || IsRunningCommandlet() || FApp::IsUnattended() || FParse::Param(Cmd, TEXT("EINoUpdateCheck")) || FCString::Stristr(Cmd, TEXT("-EIPlay"))
		|| FCString::Stristr(Cmd, TEXT("-EIMenu")) || FCString::Stristr(Cmd, TEXT("-EISmoke")) || FCString::Stristr(Cmd, TEXT("-EIArena"))
		|| FCString::Stristr(Cmd, TEXT("-EICoop")) || FParse::Param(Cmd, TEXT("nullrhi")))
	{
		return;
	}
	CheckNow(false);
}

TSharedRef<SWidget> Make(UWorld*, bool bUpdates, UTexture2D* Rim, UTexture2D* Face)
{
	if (bUpdates)
	{
		AutomaticUpdateCheck();
	}
	const TSharedRef<SBox> Root = SNew(SBox);
	const TWeakPtr<SBox> Weak = Root;
	const auto Dpi = [Weak]
	{
		const TSharedPtr<SBox> Box = Weak.Pin();
		return Box.IsValid() && Box->GetCachedGeometry().Scale > 0.01f ? Box->GetCachedGeometry().Scale : 1.0f;
	};
	const auto UpdateText = []
	{
		const FUpdateState& S = Update();
		FString Latest = S.Latest;
		Latest.RemoveFromStart(TEXT("v"));
		FString Text = EIText::T(S.State == FUpdateState::Checking ? TEXT("Checking for updates…") : S.State == FUpdateState::Current ? TEXT("Up to date")
			: S.State == FUpdateState::Failed ? TEXT("Check failed. Try again") : S.State == FUpdateState::Available ? TEXT("Download update %s") : TEXT("Check for updates"));
		Text.ReplaceInline(TEXT("%s"), *Latest);
		return Text;
	};
	const TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
	if (bUpdates)
	{
		// UpdateNotice: at the left, as tall as typography() makes it, in the menu's stone (CampaignChoices.style_button).
		const TSharedRef<SEIStoneButton> Check = SNew(SEIStoneButton)
			.Text_Lambda(UpdateText)
			.Pixels_Lambda([UpdateText]
			{
				const float Px = float(Pixels());
				const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
				return FVector2D(Measure->Measure(UpdateText(), EIUIFont::Info(Pixels())).X + 40.0, FMath::Max(36.0f, Px * 1.8f));
			})
			.Scale_Lambda([] { return float(Pixels()) / 20.0f; })
			.OnClicked(FSimpleDelegate::CreateStatic(&PressUpdate));
		Check->SetTextures(Rim, Face);
		UpdateButtonWidget = Check;
		Check->SetToolTipText(FText::FromString(EIText::T(TEXT("Checks GitHub for a newer stable release. You can keep playing while it checks."))));
		Row->AddSlot().AutoWidth().VAlign(VAlign_Bottom)[Check];
	}
	Row->AddSlot().FillWidth(1.0f).HAlign(HAlign_Right).VAlign(VAlign_Bottom)
	[
		SNew(STextBlock)
		.Font_Lambda([Dpi] { return EIUIFont::Info(FMath::RoundToInt(float(Pixels()) / Dpi())); })
		.ColorAndOpacity(EIUIFont::TextColor).ShadowColorAndOpacity(EIUIFont::ShadowColor).ShadowOffset(FVector2D(1, 1))
		.Text_Lambda([]() { FString T = EIText::T(TEXT("Version %s")); T.ReplaceInline(TEXT("%s"), *Version()); return FText::FromString(T); })
	];
	Root->SetVAlign(VAlign_Bottom);
	Root->SetPadding(TAttribute<FMargin>::CreateLambda([Dpi] { return FMargin(16.0f / Dpi()); }));
	Root->SetContent(Row);
	return Root;
}
}
