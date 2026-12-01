#if WITH_DEV_AUTOMATION_TESTS
// AUD-cb1a230: the wiki's saved creations handed ConvertRelativePathToFull(profile) to the native file code. On
// Android only Unreal's own file layer maps the engine-relative profile path to the app's folder, so the library
// could miss the profile there (the disc import had the same gap). It now goes through EINativePath like the mods
// and rules profiles. On desktop the test stands in for the Android mapping and checks the library follows it.
#include "EINativePath.h"
#include "EIOptions.h"
#include "EIWikiLibraryJson.h"
#include "EIFormats_wikiplan.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiLibraryNativePathTest, "CursedLands.Wiki.Library.SavesThroughNativePath",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIWikiLibraryNativePathTest::RunTest(const FString& Parameters)
{
	const FString Profile = FPaths::GetPath(FPaths::ConvertRelativePathToFull(EIOptions::Path()));
	const FString Mapped = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/WikiNativePath/app-files"));
	const FString Unmapped = Profile / TEXT("wiki-creations.json");
	// Keep the real profile's library as it was, whatever happens.
	TArray<uint8> Before;
	const bool bHadLibrary = FPaths::FileExists(Unmapped) && FFileHelper::LoadFileToArray(Before, *Unmapped);
	// The stand-in mapping: the profile folder lives elsewhere for native code, as the app's files folder on Android.
	EINativePathTestMapping() = [Profile, Mapped](const FString& Path)
	{
		const FString Full = FPaths::ConvertRelativePathToFull(Path);
		return Full.StartsWith(Profile) ? Mapped + Full.RightChop(Profile.Len()) : Full;
	};
	ON_SCOPE_EXIT
	{
		EINativePathTestMapping() = nullptr;
		IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Mapped), false, true);
		TArray<uint8> After;
		const bool bHasLibrary = FPaths::FileExists(Unmapped) && FFileHelper::LoadFileToArray(After, *Unmapped);
		if (bHadLibrary && (!bHasLibrary || After != Before)) FFileHelper::SaveArrayToFile(Before, *Unmapped);
		if (!bHadLibrary && bHasLibrary) IFileManager::Get().Delete(*Unmapped, false, true, true);
	};

	TestEqual(TEXT("the library's path is the mapped one"), EIWikiLibrary::Path(), Mapped / TEXT("wiki-creations.json"));
	const auto Saved = EIWikiLibrary::Save(TEXT("Mapped build"), TEXT("character"), ei::wiki::plan::blank("cursed_lands"));
	if (!TestTrue(TEXT("saved"), Saved.error == ei::wiki::library::Error::None && Saved.record.has_value())) return false;
	// Before: the file went to the unmapped profile path, which on Android is not the app's folder.
	TestTrue(TEXT("written in the mapped profile folder"), FPaths::FileExists(Mapped / TEXT("wiki-creations.json")));
	TArray<uint8> Now;
	TestTrue(TEXT("the unmapped path is untouched"), bHadLibrary ? FFileHelper::LoadFileToArray(Now, *Unmapped) && Now == Before : !FPaths::FileExists(Unmapped));
	const auto Reopened = EIWikiLibrary::Read();
	TestTrue(TEXT("reopened from there"), Reopened.error == ei::wiki::library::Error::None && Reopened.records.size() == 1);
	TestTrue(TEXT("removed from there"), EIWikiLibrary::Remove(UTF8_TO_TCHAR(Saved.record->id.c_str())) == ei::wiki::library::Error::None);
	TestTrue(TEXT("nothing left"), EIWikiLibrary::Read().records.empty());
	return !HasAnyErrors();
}
#endif
