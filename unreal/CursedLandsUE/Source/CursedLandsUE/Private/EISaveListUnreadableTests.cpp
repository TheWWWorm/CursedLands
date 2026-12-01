#if WITH_DEV_AUTOMATION_TESTS
// AUD-b485fd3: the Load list built its rows from the info sidecars, so a damaged or foreign world with valid info showed
// its preview and an active Load that the load's own check (EISaves::Readable) then refused. As save_info.gd lists only
// worlds that decode for the campaign, the Load screen now shows such a row as an error save without Load.
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveListUnreadableTest, "CursedLands.Development.Saves.UnreadableRowNotLoadable",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEISaveListUnreadableTest::RunTest(const FString& Parameters)
{
	const FString Tag = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Damaged = TEXT("test-damaged-") + Tag, Foreign = TEXT("test-foreign-") + Tag, Good = TEXT("test-good-") + Tag;
	ON_SCOPE_EXIT { EISaves::Delete(Damaged); EISaves::Delete(Foreign); EISaves::Delete(Good); };
	const auto World = [](const FString& Campaign)
	{
		UEISaveGame* Save = NewObject<UEISaveGame>();
		Save->CampaignId = Campaign;
		Save->Map = TEXT("zone1");
		Save->Mob = TEXT("zone1");
		return Save;
	};
	// A damaged world, a world of another campaign and a good one, each with valid info.
	const TArray<uint8> Junk = {0x13, 0x37, 0x00, 0x42, 0x99, 0x01, 0x02, 0x03};
	if (!TestTrue(TEXT("a damaged world"), FFileHelper::SaveArrayToFile(Junk, *EISaves::SlotPath(Damaged)))) return false;
	if (!TestTrue(TEXT("a foreign world"), EISaves::WriteSave(Foreign, World(TEXT("another-campaign"))))) return false;
	if (!TestTrue(TEXT("a good world"), EISaves::WriteSave(Good, World(EISaves::CampaignId())))) return false;
	for (const FString& Slot : {Damaged, Foreign, Good})
		if (!TestTrue(TEXT("its info"), EISaves::WriteInfo(Slot, 2.0f, TEXT("gipat"), TEXT("gz1g"), Slot))) return false;

	const TSharedRef<SEISaveLoad> Panel = SNew(SEISaveLoad);
	Panel->Open(false, nullptr, false);
	ON_SCOPE_EXIT { Panel->Close(false); };
	int32 Loads = 0;
	Panel->OnLoad = [&Loads](const FString&) { ++Loads; return false; };
	const auto Pick = [&](const FString& Slot)
	{
		const int32 Index = Panel->Saves.IndexOfByPredicate([&Slot](const FEISaveEntry& E) { return E.Slot == Slot; });
		if (Index != INDEX_NONE) Panel->Select(Index);
		return Index;
	};

	// The damaged and foreign rows: listed, an error save, Load does nothing (before: offered and dispatched).
	for (const FString& Slot : {Damaged, Foreign})
	{
		const int32 Index = Pick(Slot);
		if (!TestTrue(FString::Printf(TEXT("%s listed"), *Slot), Index != INDEX_NONE)) continue;
		TestTrue(FString::Printf(TEXT("%s is an error save"), *Slot), Panel->Saves[Index].bError);
		const int32 Before = Loads;
		Panel->Accept();
		TestEqual(FString::Printf(TEXT("%s: no load is asked for"), *Slot), Loads, Before);
	}
	TestEqual(TEXT("both counted"), Panel->UnreadableRows, 2);

	// Control: the good one loads.
	const int32 Index = Pick(Good);
	if (TestTrue(TEXT("good listed"), Index != INDEX_NONE))
	{
		TestFalse(TEXT("the good save is no error"), Panel->Saves[Index].bError);
		const int32 Before = Loads;
		Panel->Accept();
		TestEqual(TEXT("its load is asked for"), Loads, Before + 1);
	}
	return !HasAnyErrors();
}
#endif
