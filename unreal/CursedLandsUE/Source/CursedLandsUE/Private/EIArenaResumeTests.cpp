#if WITH_DEV_AUTOMATION_TESTS
// AUD-a1bbddf: the Arena landing offered Continue for any nonempty save file, a damaged one and a finished run's too.
// EIArenaSave::Resumable (the landing's gate) needs a readable save of a run still being played.
#include "EIArenaSave.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaResumeTest, "CursedLands.Arena.ContinueNeedsPlayableSave",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaResumeTest::RunTest(const FString& Parameters)
{
	const FString File = EIArenaSave::Path(0);
	TArray<uint8> Kept;
	const bool bHad = FFileHelper::LoadFileToArray(Kept, *File);
	ON_SCOPE_EXIT
	{
		if (bHad) FFileHelper::SaveArrayToFile(Kept, *File);
		else IFileManager::Get().Delete(*File);
	};
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(File), true);
	const auto Save = [&File](const FString& Text) {return FFileHelper::SaveStringToFile(Text, *File);};
	const auto Run = [](const char* Stage)
	{
		FString Json;
		EIArenaSave::Encode(ei::arena::Value::Object{{"version", ei::arena::Version}, {"stage", Stage}, {"wave", 4}}, Json);
		return Json;
	};
	if (!TestTrue(TEXT("a run in preparation"), Save(Run("prepare")))) return false;
	TestTrue(TEXT("offers Continue"), EIArenaSave::Resumable(0));
	Save(Run("fight"));
	TestTrue(TEXT("an interrupted fight too"), EIArenaSave::Resumable(0));
	Save(Run("won"));
	TestTrue(TEXT("a finished run's file is there"), EIArenaSave::Exists(0));
	TestFalse(TEXT("but offers no Continue (before: it did)"), EIArenaSave::Resumable(0));
	Save(Run("lost"));
	TestFalse(TEXT("nor a lost run"), EIArenaSave::Resumable(0));
	Save(TEXT("{\"version\": 17, \"stage\": \"prep"));
	TestFalse(TEXT("nor a damaged file (before: it did)"), EIArenaSave::Resumable(0));
	IFileManager::Get().Delete(*File);
	TestFalse(TEXT("nor no file"), EIArenaSave::Resumable(0));
	return !HasAnyErrors();
}
#endif
