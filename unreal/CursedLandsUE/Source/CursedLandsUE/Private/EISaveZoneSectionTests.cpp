#if WITH_DEV_AUTOMATION_TESTS
// Load audit 2026-11-23 (handoff/records/load-performance-audit-2026-11-23.md): a save's stored zone snapshots are
// written as one raw section after the tagged properties, since the tagged path serialised them one byte at a time.
// A save written before keeps its tagged Zones and still loads them; a decoded slot is handed to the load once.
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "GameFramework/SaveGame.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveZoneSectionTest, "CursedLands.Development.Saves.ZoneSection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

namespace
{
UEISaveGame* ZoneSectionFixture()
{
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->Map = TEXT("zone1");
	Save->CampaignId = EISaves::CampaignId();  // Readable takes only the open campaign's saves
	for (int32 Z = 0; Z < 3; ++Z)
	{
		FEISavedZone& Zone = Save->Zones.AddDefaulted_GetRef();
		Zone.Id = FString::Printf(TEXT("zone%d"), Z + 2);
		Zone.Bytes.SetNumUninitialized(70000 + Z * 13);
		for (int32 I = 0; I < Zone.Bytes.Num(); ++I) Zone.Bytes[I] = uint8((I * 31 + Z * 7) & 0xFF);
	}
	FEISavedUnit& Unit = Save->Units.AddDefaulted_GetRef();
	Unit.HP = 42.5f;
	return Save;
}

bool SameZones(const UEISaveGame& A, const UEISaveGame& B)
{
	if (A.Zones.Num() != B.Zones.Num()) return false;
	for (int32 I = 0; I < A.Zones.Num(); ++I)
	{
		if (A.Zones[I].Id != B.Zones[I].Id || A.Zones[I].Bytes != B.Zones[I].Bytes) return false;
	}
	return true;
}

int32 FindMagic(const TArray<uint8>& Bytes)
{
	const uint8 Magic[4] = {'E', 'I', 'Z', 'N'};
	for (int32 I = 0; I + 4 <= Bytes.Num(); ++I)
	{
		if (FMemory::Memcmp(&Bytes[I], Magic, 4) == 0) return I;
	}
	return INDEX_NONE;
}
}

bool FEISaveZoneSectionTest::RunTest(const FString& Parameters)
{
	UEISaveGame* Save = ZoneSectionFixture();
	TArray<uint8> Bytes;
	TestTrue(TEXT("the save serialises"), UGameplayStatics::SaveGameToMemory(Save, Bytes));
	TestEqual(TEXT("saving leaves the object's zones in place"), Save->Zones.Num(), 3);
	TestTrue(TEXT("the zones are one raw section"), FindMagic(Bytes) != INDEX_NONE);
	const UEISaveGame* Back = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
	TestTrue(TEXT("the save reads back"), Back != nullptr);
	if (Back)
	{
		TestTrue(TEXT("every zone's id and bytes come back"), SameZones(*Save, *Back));
		TestEqual(TEXT("the tagged fields come back"), Back->Map, FString(TEXT("zone1")));
		TestTrue(TEXT("the units come back"), Back->Units.Num() == 1 && Back->Units[0].HP == 42.5f);
	}

	// A save written before the section: the tagged Zones array, no section after it. A non-persistent archive
	// writes the old form (the section is only for persistent save archives).
	// The engine's save header (FSaveGameHeader is private to GameplayStatics.cpp) is what precedes the object in
	// SaveGameToMemory's bytes: their length less the object's own persistent bytes.
	TArray<uint8> Body, OldBody;
	{
		FMemoryWriter Writer(Body, /*bIsPersistent*/ true);
		FObjectAndNameAsStringProxyArchive Ar(Writer, false);
		Save->Serialize(Ar);
	}
	{
		FMemoryWriter Writer(OldBody, /*bIsPersistent*/ false);
		FObjectAndNameAsStringProxyArchive Ar(Writer, false);
		Save->Serialize(Ar);
	}
	const int32 HeaderSize = Bytes.Num() - Body.Num();
	TestTrue(TEXT("the save header is found"), HeaderSize > 0);
	TArray<uint8> Legacy;
	Legacy.Append(Bytes.GetData(), FMath::Max(0, HeaderSize));
	Legacy.Append(OldBody);
	TestTrue(TEXT("the old form has no section"), FindMagic(Legacy) == INDEX_NONE);
	const UEISaveGame* Old = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Legacy));
	TestTrue(TEXT("an old save still loads its zones"), Old && SameZones(*Save, *Old));

	// A damaged size past the end of the file fails the load instead of allocating it.
	TArray<uint8> Damaged = Bytes;
	const int32 At = FindMagic(Damaged);
	if (At != INDEX_NONE)
	{
		// magic, version, count, then the first zone's id (FString: int32 length + chars) and its int32 size.
		const int32 IdAt = At + 12;
		int32 IdLength = 0;
		FMemory::Memcpy(&IdLength, &Damaged[IdAt], 4);
		const int32 SizeAt = IdAt + 4 + IdLength;
		const int32 Huge = MAX_int32;
		if (SizeAt + 4 <= Damaged.Num()) FMemory::Memcpy(&Damaged[SizeAt], &Huge, 4);
		const UEISaveGame* Bad = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Damaged));
		TestTrue(TEXT("a damaged zone size keeps no oversized zone"), !Bad || Bad->Zones.Num() == 0 || Bad->Zones[0].Bytes.Num() < 1000000);
	}

	// One decode per load: Readable's decoded save is handed to the load once, and a rewritten file is decoded again.
	const FString Slot = TEXT("ldp_zone_section_test");
	ON_SCOPE_EXIT { EISaves::Delete(Slot); };
	TestTrue(TEXT("the slot is written"), EISaves::WriteSave(Slot, Save));
	TestTrue(TEXT("the slot is readable"), EISaves::Readable(Slot));
	UEISaveGame* First = EISaves::TakeDecoded(Slot);
	UEISaveGame* Second = EISaves::TakeDecoded(Slot);
	TestTrue(TEXT("the load takes the decoded save"), First != nullptr && Second != nullptr && First != Second);
	TestTrue(TEXT("the taken save holds the zones"), First && SameZones(*Save, *First));
	return true;
}
#endif
