#if WITH_DEV_AUTOMATION_TESTS
// CL-920: keep all evidence through interrupted startup. One acknowledgement retires just the files
// that still belong to those sessions, including after another instance has changed the directory.
#include "EIDiagnostics.h"
#include "Engine/GameInstance.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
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

	using EReport = UEIDiagnostics::EReport;
	IFileManager& Files = IFileManager::Get();
	if (!TestEqual(TEXT("three crashes await one decision"), Diagnostics->Crashes.Num(), 3)) return false;
	TestEqual(TEXT("the newest comes first"), Diagnostics->Crashes[0].Path, Newest);
	TestEqual(TEXT("the next newest follows"), Diagnostics->Crashes[1].Path, Middle);
	TestEqual(TEXT("the oldest comes last"), Diagnostics->Crashes[2].Path, Older);
	TestTrue(TEXT("startup keeps all markers"), Files.FileExists(*Newest) && Files.FileExists(*Middle) && Files.FileExists(*Older));
	TestFalse(TEXT("an invalid export cannot acknowledge anything"), Diagnostics->WriteReport(EReport::AllCrashes, Dir));
	TestTrue(TEXT("a failed save keeps the evidence"), Files.FileExists(*Newest) && Files.FileExists(*Middle) && Files.FileExists(*Older));

	// An unrelated current-session export must not consume any previous reports.
	TestTrue(TEXT("current report saved"), Diagnostics->WriteReport(EReport::CurrentSession, FPaths::Combine(Dir, TEXT("current.txt"))));
	TestTrue(TEXT("current export keeps all markers"), Files.FileExists(*Newest) && Files.FileExists(*Middle) && Files.FileExists(*Older));

	const FString Later = Marker(99999994, FDateTime(2026, 1, 4));
	const FString Own = Marker(int32(FPlatformProcess::GetCurrentProcessId()), FDateTime(2026, 1, 5));
	if (!TestTrue(TEXT("new markers written"), !Later.IsEmpty() && !Own.IsEmpty())) return false;
	// Change only the case and restore the timestamp: acknowledgement must compare the exact bytes.
	const FDateTime Written = Files.GetTimeStamp(*Middle);
	FString Changed;
	if (!TestTrue(TEXT("read the middle marker"), FFileHelper::LoadFileToString(Changed, *Middle))) return false;
	Changed.ReplaceInline(TEXT("zone1"), TEXT("ZONE1"), ESearchCase::CaseSensitive);
	if (!TestTrue(TEXT("replace the middle marker"), FFileHelper::SaveStringToFile(Changed, *Middle, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))) return false;
	Files.SetTimeStamp(*Middle, Written);
	Diagnostics->AcknowledgePrevious(EReport::AllCrashes);
	TestFalse(TEXT("OK retires the newest marker"), Files.FileExists(*Newest));
	TestFalse(TEXT("OK also retires the oldest marker"), Files.FileExists(*Older));
	TestTrue(TEXT("OK protects replacements and new sessions"), Files.FileExists(*Middle) && Files.FileExists(*Later) && Files.FileExists(*Own));

	Diagnostics->ScanMarkers(Dir, false);
	TestEqual(TEXT("a fresh launch sees only the two new crashes"), Diagnostics->Crashes.Num(), 2);
	TestTrue(TEXT("save all"), Diagnostics->WriteReport(EReport::AllCrashes, FPaths::Combine(Dir, TEXT("previous.txt"))));
	TestFalse(TEXT("one successful save retires all pending markers"), Files.FileExists(*Middle) || Files.FileExists(*Later));
	TestTrue(TEXT("a running session is left alone"), Files.FileExists(*Own));
	Diagnostics->ScanMarkers(Dir, false);
	TestFalse(TEXT("the next launch offers no stale dialog"), Diagnostics->HasPrevious());
	return !HasAnyErrors();
}
#endif
