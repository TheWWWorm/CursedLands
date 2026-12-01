#if WITH_DEV_AUTOMATION_TESTS
// AUD-a7a7d6c: the bulk delete removed every file of each selected slot without looking at the results: a save whose
// world file could not be deleted (open elsewhere, protected) lost its info and picture and the panel counted it as
// deleted. The world file now goes first; a slot whose world file is left keeps its sidecars and is named to the
// player (EISaves::DeleteSlots, SEISaveLoad::DeleteSelected).
#include "EISaveScreens.h"
#include "EIText.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveBulkDeleteLockedTest, "CursedLands.Development.Saves.BulkDeleteKeepsLockedSlot",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEISaveBulkDeleteLockedTest::RunTest(const FString& Parameters)
{
	const FString Tag = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Free = TEXT("test-delete-free-") + Tag, Locked = TEXT("test-delete-locked-") + Tag;
	const TCHAR* Exts[] = {TEXT("sav"), TEXT("info.sav"), TEXT("shot.png")};
	IFileManager& Files = IFileManager::Get();
	for (const FString& Slot : {Free, Locked})
		for (const TCHAR* Ext : Exts)
			if (!TestTrue(FString::Printf(TEXT("%s.%s written"), *Slot, Ext), FFileHelper::SaveStringToFile(TEXT("x"), *EISaves::SlotPath(Slot, Ext))))
				return false;
	TUniquePtr<IFileHandle> Hold(FPlatformFileManager::Get().GetPlatformFile().OpenWrite(*EISaves::SlotPath(Locked), true, false));
	ON_SCOPE_EXIT
	{
		Hold.Reset();
		for (const FString& Slot : {Free, Locked}) EISaves::Delete(Slot);
	};
	if (!TestTrue(TEXT("the second save's world file is held open"), Hold.IsValid())) return false;
	Files.Delete(*EISaves::SlotPath(Locked), false, true, true);
	if (!Files.FileExists(*EISaves::SlotPath(Locked)))
	{
		AddInfo(TEXT("this file system deletes open files: the locked case cannot be made here"));
		return true;
	}

	TArray<FString> Failed;
	const int32 Deleted = EISaves::DeleteSlots({Free, Locked}, Failed);
	TestEqual(TEXT("one save deleted (before: both counted)"), Deleted, 1);
	TestEqual(TEXT("the locked one is reported"), Failed, TArray<FString>{Locked});
	for (const TCHAR* Ext : Exts)
	{
		TestFalse(FString::Printf(TEXT("the free save's %s is gone"), Ext), Files.FileExists(*EISaves::SlotPath(Free, Ext)));
		TestTrue(FString::Printf(TEXT("the locked save keeps its %s (before: info and shot removed)"), Ext),
			Files.FileExists(*EISaves::SlotPath(Locked, Ext)));
	}
	// Released, it deletes whole.
	Hold.Reset();
	TestTrue(TEXT("a released save deletes"), EISaves::Delete(Locked));
	for (const TCHAR* Ext : Exts)
		TestFalse(FString::Printf(TEXT("and its %s"), Ext), Files.FileExists(*EISaves::SlotPath(Locked, Ext)));
	// The notice is in all three languages.
	const TCHAR* Notice = TEXT("Could not delete: %s. Check that the files are not open or protected.");
	for (const TCHAR* Language : {TEXT("ru"), TEXT("de")})
	{
		const FString Was = EIText::Language();
		EIText::SetLanguage(Language);
		const FString Shown = EIText::T(Notice);
		EIText::SetLanguage(Was);
		TestTrue(FString::Printf(TEXT("the notice is translated (%s)"), Language), Shown != Notice && Shown.Contains(TEXT("%s")));
	}
	return !HasAnyErrors();
}
#endif
