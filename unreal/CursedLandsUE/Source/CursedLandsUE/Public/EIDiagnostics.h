#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "EIDiagnostics.generated.h"

class FJsonObject;
class SWidget;
class UWorld;

// platform/crash_report.gd, performance_log.gd and ui/crash_report_box.gd: a marker
// while the session runs, a report offered after a session that ended unexpectedly,
// Options > Remake > Export log, and a low-frequency frame histogram in the log.
UCLASS()
class CURSEDLANDSUE_API UEIDiagnostics : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static UEIDiagnostics* Get(const UObject* WorldContext);
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// The recovery dialog covers one scan. A single-session export can still take just the newest crash.
	enum class EReport { CurrentSession, LatestCrash, AllCrashes };
	bool HasPrevious() const { return !Crashes.IsEmpty(); }
	FString ReportText(EReport Scope, int32 LogLines) const;
	// Downloads, else Documents, else the game's folder. Returns the file, empty on failure.
	FString SaveReport(EReport Scope);
	void CopyReport(EReport Scope);
	void AcknowledgePrevious(EReport Scope);
	void Note(const FString& What);
	// The box: over the menu after a crash (once), or from Export log.
	TSharedRef<SWidget> MakeBox(UWorld* World, bool bPreviousSession, TFunction<void()> OnClose);
	void Fields(FJsonObject& J) const;

	int32 PerfLines = 0, ReportsSaved = 0;
	FString LastSaved;

private:
	friend class FEIWorldStepsFrameTimeTest;  // CL-557
	friend class FEIDiagnosticsMarkersTest;  // stale crash markers
	struct FCrashMarker
	{
		FString Path;
		uint32 Pid;
		FDateTime Recorded, Written;
		TArray<uint8> Bytes;
		TArray<FString> Lines;
	};
	TArray<FCrashMarker> Crashes;
	FString Marker, LastNote;
	// CrashReport.info state / focus: Android and iOS may end a paused app at any time, which is not a crash.
	FString State = TEXT("foreground"), Focus = TEXT("in");
	FTSTicker::FDelegateHandle Ticker;
	FDelegateHandle LifeHandles[4];
	// Windows and the other desktops: the core delegates above fire only on phones, so Alt+Tab reaches the marker
	// through Slate's application activation (focus out / in).
	FDelegateHandle ActivationHandle;
	void SetLife(const TCHAR* NewState, const TCHAR* NewFocus);
	void OnActivation(bool bActive);
	int32 FocusSmokeStep = 0, FocusSmokeFrames = 0;
	FString FocusSmokeOut, FocusSmokeIn;
	// The previous session's end when it was not offered as a crash ("background", "recent_apps"), for the smoke log.
	FString PreviousClosed;
	double WindowStart = 0.0;
	int32 Frames = 0, Over25 = 0, Over50 = 0, Over100 = 0;
	double TotalMs = 0.0, MaxMs = 0.0;
	TArray<int32> Buckets;
	bool Tick(float Dt);
	void WriteMarker();
	void ScanMarkers(const FString& Dir, bool bHandheld);
	int32 ReportCount(EReport Scope) const;
	bool WriteReport(EReport Scope, const FString& Path);
	FString InfoText() const;
};

// ui/save_transfer.gd: every save of this campaign in one file, and back into new slots.
namespace EISaveTransfer
{
CURSEDLANDSUE_API FString Backup();
// The backup text, or false with the player's message (an unreadable save, or too large to import again).
CURSEDLANDSUE_API bool BuildBackup(FString& Out, FString& Error);
// A message for the player (translated). New slot names: a backup never overwrites.
CURSEDLANDSUE_API FString Restore(const FString& Text, int32* OutCount = nullptr);
CURSEDLANDSUE_API FString ExportToFile(const FString& Path);
CURSEDLANDSUE_API FString ImportFromFile(const FString& Path, int32* OutCount = nullptr);
// The system's file dialogs. False when cancelled.
CURSEDLANDSUE_API bool ChooseFile(bool bSave, FString& InOutPath);
}

// ui/build_version.gd and ui/update_notice.gd: the menu's footer.
namespace EIFooter
{
CURSEDLANDSUE_API FString Version();
CURSEDLANDSUE_API FString AvailableVersion();
// bUpdates: the update notice beside the version (BuildVersion.show_updates, the main menu's).
CURSEDLANDSUE_API TSharedRef<SWidget> Make(UWorld* World, bool bUpdates = true, class UTexture2D* Rim = nullptr, class UTexture2D* Face = nullptr);
// BuildVersion.footer_height with the update notice, in pixels.
CURSEDLANDSUE_API float Height();
// UpdateNotice.pad_targets / activate: the last made check button (null without one) and its press.
CURSEDLANDSUE_API TSharedPtr<SWidget> UpdateButton();
CURSEDLANDSUE_API void PressUpdate();
}
