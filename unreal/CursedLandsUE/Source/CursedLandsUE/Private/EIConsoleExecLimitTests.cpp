#if WITH_DEV_AUTOMATION_TESTS
#include "EIConsoleSubsystem.h"
#include "EIText.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIConsoleExecLimitTest, "CursedLands.Development.Console.ExecLimitIsBytes",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIConsoleExecLimitTest::RunTest(const FString& Parameters)
{
	UEIConsoleSubsystem* Console = nullptr;
	if (GEngine) for (const FWorldContext& C : GEngine->GetWorldContexts())
		if (UWorld* W = C.World(); W && W->GetGameInstance() && (Console = W->GetGameInstance()->GetSubsystem<UEIConsoleSubsystem>())) break;
	if (!TestNotNull(TEXT("console"), Console)) return false;
	const TArray<FString> SavedLines = Console->Lines;
	const bool bWasUnlocked = Console->bUnlocked;
	const FString Name = TEXT("aud_206684b.txt"), Path = FPaths::Combine(Console->Directory(), Name);
	IFileManager::Get().MakeDirectory(*Console->Directory(), true);
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); Console->Lines = SavedLines; Console->bUnlocked = bWasUnlocked; };
	Console->bUnlocked = true;
	const FString Refused = EIText::T(TEXT("Could not read or write the console file."));
	const auto RunFile = [&](const FString& Text)
	{
		FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		Console->Lines.Reset();
		Console->Run(TEXT("exec ") + Name);
		return Console->Lines;
	};
	// 40,000 Cyrillic letters: 80,000 bytes but 40,000 characters (the old check counted characters).
	FString Cyrillic;
	for (int32 I = 0; I < 40000; ++I) Cyrillic.AppendChar(TCHAR(0x0430));
	if (!TestEqual(TEXT("the file is 80,000 bytes"), int64(80000 + 0), (FFileHelper::SaveStringToFile(Cyrillic, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM), IFileManager::Get().FileSize(*Path)))) return false;
	TestEqual(TEXT("multibyte past 64 KiB is refused whole (before: its row ran)"), RunFile(Cyrillic), TArray<FString>{Refused});
	// The ASCII edges: exactly 65,536 bytes is read (its one row is not a command), 65,537 is refused.
	const TArray<FString> AtLimit = RunFile(FString::ChrN(65536, TCHAR('x')));
	TestFalse(TEXT("65,536 bytes is still read"), AtLimit.Contains(Refused));
	TestEqual(TEXT("65,537 bytes is refused"), RunFile(FString::ChrN(65537, TCHAR('x'))), TArray<FString>{Refused});
	return !HasAnyErrors();
}
#endif
