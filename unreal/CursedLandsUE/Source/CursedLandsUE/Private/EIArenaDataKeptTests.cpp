#if WITH_DEV_AUTOMATION_TESTS
// LDP-ef4ef95: starting a second run reuses the merged database; before, every ActivateArena copied the whole database.
#include "EIArenaSave.h"
#include "EIGameData.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Engine/Engine.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaMergedDatabaseKeptTest, "CursedLands.Arena.Data.RunStartReusesTheMergedDatabase",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaMergedDatabaseKeptTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db) { Data = Open; break; }
	if (!TestNotNull(TEXT("an open game"), Data)) return false;
	UObject* Owner = NewObject<UPackage>(GetTransientPackage());  // any object: the run's owner
	FString Error;
	const uint64 First = Data->ActivateArena(Owner, FString(), Error);
	if (!TestTrue(FString::Printf(TEXT("the first run's data (%s)"), *Error), First != 0)) return false;
	const std::shared_ptr<ei::Database> Merged = Data->Game().db;  // held: a rebuilt copy cannot reuse its address
	Data->ReleaseArena(Owner, First);
	TestTrue(TEXT("leaving puts the campaign's own database back"), Data->Game().db != Merged);
	const uint64 Second = Data->ActivateArena(Owner, FString(), Error);
	if (!TestTrue(FString::Printf(TEXT("the second run's data (%s)"), *Error), Second != 0)) return false;
	ON_SCOPE_EXIT { Data->ReleaseArena(Owner, Second); };
	TestTrue(TEXT("the second run uses the same merged database (before: a new copy of every table)"), Data->Game().db == Merged);
	TestTrue(TEXT("the base database is the campaign's own both times"), Data->ArenaBaseDatabase() != nullptr && Data->ArenaBaseDatabase() != Merged.get());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaUnchangedRunKeptTest, "CursedLands.Arena.Data.UnchangedRunIsNotWrittenAgain",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaUnchangedRunKeptTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db) { Data = Open; break; }
	if (!TestNotNull(TEXT("an open game"), Data)) return false;
	const FString Path = EIArenaSave::Path(0);
	TArray<uint8> Kept;
	const bool bHad = FFileHelper::LoadFileToArray(Kept, *Path, FILEREAD_Silent);
	const FDateTime KeptTime = IFileManager::Get().GetTimeStamp(*Path);
	UObject* Owner = NewObject<UPackage>(GetTransientPackage());  // any object: the run's owner
	FString Error;
	const uint64 Token = Data->ActivateArena(Owner, FString(), Error);
	ON_SCOPE_EXIT
	{
		Data->ReleaseArena(Owner, Token);
		if (bHad) { FFileHelper::SaveArrayToFile(Kept, *Path); IFileManager::Get().SetTimeStamp(*Path, KeptTime); }
		else IFileManager::Get().Delete(*Path, false, true, true);
	};
	if (!TestTrue(FString::Printf(TEXT("the arena's data (%s)"), *Error), Token != 0 && Data->ArenaBaseDatabase())) return false;
	ei::arena::ContentView Content(*Data->ArenaBaseDatabase());
	auto Run = std::make_unique<ei::arena::Run>(Content.stateContent());
	Run->begin(4242, 0, 0);

	const auto Stamp = [&] { return IFileManager::Get().GetTimeStamp(*Path); };
	if (!TestTrue(TEXT("the run is written"), EIArenaSave::Write(0, *Run, Error))) return false;
	const FDateTime First = Stamp();
	FPlatformProcess::Sleep(0.05f);
	TestTrue(TEXT("the same run again"), EIArenaSave::Write(0, *Run, Error));
	TestTrue(TEXT("is not written again: the file keeps its time (before: rewritten and flushed)"), Stamp() == First);
	FPlatformProcess::Sleep(1.1f);  // file times may be whole seconds
	Run->wave = 2;  // a change
	TestTrue(TEXT("a changed run"), EIArenaSave::Write(0, *Run, Error));
	TestTrue(TEXT("is written"), Stamp() > First);
	return !HasAnyErrors();
}

#endif
