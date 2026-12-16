#if WITH_DEV_AUTOMATION_TESTS
// Leftover crash markers from several killed sessions: startup keeps only the latest for the crash report and deletes
// the older ones, so old crashes do not pile up in the crash folder or reopen the dialog on every launch.
#include "EIDiagnostics.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDiagnosticsMarkersTest, "CursedLands.Diagnostics.StaleCrashMarkersDeleted",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIDiagnosticsMarkersTest::RunTest(const FString& Parameters)
{
	const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("crash-tests"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
	IFileManager::Get().MakeDirectory(*Dir, true);
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Dir, false, true); };

	const auto Marker = [&Dir](int32 Pid, const FDateTime& Time)
	{
		const FString Path = FPaths::Combine(Dir, FString::Printf(TEXT("running_%d.cfg"), Pid));
		const FString Text = FString::Printf(TEXT("version=test\nlast=zone1\ntime=%s\nstate=foreground\nfocus=in\n"), *Time.ToString());
		return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) ? Path : FString();
	};
	const FString Older = Marker(99999991, FDateTime(2026, 1, 1, 12, 0, 0));
	const FString Newest = Marker(99999992, FDateTime(2026, 1, 3, 12, 0, 0));
	const FString Middle = Marker(99999993, FDateTime(2026, 1, 2, 12, 0, 0));
	if (!TestTrue(TEXT("three leftover crash markers written"), !Older.IsEmpty() && !Newest.IsEmpty() && !Middle.IsEmpty())) return false;

	// A subsystem is owned by a game instance (its ClassWithin); the scan needs no live instance.
	UGameInstance* Owner = NewObject<UGameInstance>();
	UEIDiagnostics* Diagnostics = NewObject<UEIDiagnostics>(Owner);
	if (!TestNotNull(TEXT("diagnostics object"), Diagnostics)) return false;
	Diagnostics->ScanMarkers(Dir, false);

	TestEqual(TEXT("the newest crash marker is kept for the report"), Diagnostics->PreviousMarker, Newest);
	TestTrue(TEXT("its lines are the report's previous session"), Diagnostics->Previous.Contains(TEXT("last=zone1")));
	TestTrue(TEXT("the newest marker still exists"), IFileManager::Get().FileExists(*Newest));
	TestFalse(TEXT("an older crash marker is deleted"), IFileManager::Get().FileExists(*Older));
	TestFalse(TEXT("the middle crash marker is deleted"), IFileManager::Get().FileExists(*Middle));
	return !HasAnyErrors();
}
#endif
