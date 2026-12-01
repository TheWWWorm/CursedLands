#if WITH_DEV_AUTOMATION_TESTS
// AUD-d158492: the Load list shows a save whose info sidecar is missing or damaged (its time from the world file) and
// offers F2, but Rename required a readable, valid sidecar and failed with a storage error. As save_info.gd does, a
// loadable save gets new info from the row the list shows, with the new name.
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveRenameFallbackTest, "CursedLands.Development.Saves.RenameWithoutInfo",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEISaveRenameFallbackTest::RunTest(const FString& Parameters)
{
	const FString Slot = TEXT("test-rename-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	ON_SCOPE_EXIT { EISaves::Delete(Slot); };
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->Map = TEXT("zone1");
	Save->Mob = TEXT("zone1");
	if (!TestTrue(TEXT("a world file"), EISaves::WriteSave(Slot, Save))) return false;
	const FString Info = EISaves::SlotPath(Slot, TEXT("info.sav"));
	IFileManager::Get().Delete(*Info, false, true, true);

	// No info: listed with the world file's time; F2 names it (before: refused).
	const FEISaveEntry Listed = EISaves::Read(Slot);
	TestFalse(TEXT("listed as a save"), Listed.bError);
	TestTrue(TEXT("a save without info is renamed"), EISaves::Rename(Slot, TEXT("Kept name")));
	FEISaveEntry After = EISaves::Read(Slot);
	TestEqual(TEXT("with the new name"), After.Name, FString(TEXT("Kept name")));
	TestEqual(TEXT("and the time the list showed"), After.Time, Listed.Time);
	TestTrue(TEXT("its world is untouched"), IFileManager::Get().FileExists(*EISaves::SlotPath(Slot)));

	// Damaged info (three bytes): the same.
	const TArray<uint8> Broken = {1, 2, 3};
	FFileHelper::SaveArrayToFile(Broken, *Info);
	TestTrue(TEXT("a save with damaged info is renamed"), EISaves::Rename(Slot, TEXT("Second name")));
	TestEqual(TEXT("with that name"), EISaves::Read(Slot).Name, FString(TEXT("Second name")));

	// Control: valid info keeps its zone and time.
	TestTrue(TEXT("valid info"), EISaves::WriteInfo(Slot, 3.0f, TEXT("gipat"), TEXT("gz1g"), TEXT("Third")));
	const FEISaveEntry Valid = EISaves::Read(Slot);
	TestTrue(TEXT("renamed"), EISaves::Rename(Slot, TEXT("Fourth")));
	After = EISaves::Read(Slot);
	TestTrue(TEXT("the zone and time stay"), After.Name == TEXT("Fourth") && After.Zone == Valid.Zone && After.Time == Valid.Time);

	// Controls: a quick save keeps its name, and a slot with no world is not named.
	TestFalse(TEXT("a protected slot"), EISaves::Rename(TEXT("quick"), TEXT("Mine")));
	TestFalse(TEXT("no world file"), EISaves::Rename(Slot + TEXT("-none"), TEXT("Mine")));
	TestFalse(TEXT("no info written for it"), IFileManager::Get().FileExists(*EISaves::SlotPath(Slot + TEXT("-none"), TEXT("info.sav"))));
	return !HasAnyErrors();
}
#endif
