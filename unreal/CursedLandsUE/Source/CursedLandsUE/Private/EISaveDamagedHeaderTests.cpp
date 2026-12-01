#if WITH_DEV_AUTOMATION_TESTS
// A world file without the engine's save tag (a damaged start, or a foreign file under a save's name) was decoded by
// LoadGameFromSlot as a very old save: it read a class name from the garbage that followed and asserted in
// UnrealNames.cpp, closing the game where the load's check (EISaves::Readable) should have refused the slot. The world is
// now decoded only after its tag (EISaves::LoadWorld).
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveDamagedHeaderTest, "CursedLands.Development.Saves.DamagedHeaderRefused",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEISaveDamagedHeaderTest::RunTest(const FString& Parameters)
{
	const FString Slot = TEXT("test-header-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	ON_SCOPE_EXIT { EISaves::Delete(Slot); };
	// Bytes that are no save: before, this crashed the editor inside the decode.
	const TArray<uint8> Junk = {0x13, 0x37, 0x00, 0x42, 0x99, 0x01, 0x02, 0x03, 0xff, 0xfe, 0x7f, 0x10};
	if (!TestTrue(TEXT("a damaged world file"), FFileHelper::SaveArrayToFile(Junk, *EISaves::SlotPath(Slot)))) return false;
	TestNull(TEXT("it is not decoded"), EISaves::LoadWorld(Slot));
	FString Why;
	TestFalse(TEXT("the load's check refuses it"), EISaves::Readable(Slot, &Why));
	TestFalse(TEXT("and says why"), Why.IsEmpty());
	const TArray<uint8> Short = {0x47, 0x56};
	FFileHelper::SaveArrayToFile(Short, *EISaves::SlotPath(Slot));
	TestNull(TEXT("a two-byte file is refused"), EISaves::LoadWorld(Slot));

	// Control: a real save still decodes.
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->CampaignId = EISaves::CampaignId();
	Save->Map = TEXT("zone1");
	Save->Mob = TEXT("zone1");
	if (!TestTrue(TEXT("a real save"), EISaves::WriteSave(Slot, Save))) return false;
	const UEISaveGame* Back = EISaves::LoadWorld(Slot);
	TestTrue(TEXT("decodes"), Back && Back->Map == TEXT("zone1"));
	TestTrue(TEXT("and is readable"), EISaves::Readable(Slot));
	return !HasAnyErrors();
}
#endif
