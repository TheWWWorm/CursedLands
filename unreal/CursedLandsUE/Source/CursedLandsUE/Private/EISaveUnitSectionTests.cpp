#if WITH_DEV_AUTOMATION_TESTS
// LDP-4ab7259 (load audit 2026-11-23): a save's unit rows (Units, Party, DetachedUnits, LmpBodies) are written in the
// EIUR section after the tagged properties, each row tagged against a reference row the section carries, so a row
// stores only the fields it changed. Tagged in their arrays, every field of every row carried its name and type: on
// zone19 4.7 of the save's 4.8 MB and 42 of the 43 ms SaveGameToMemory spent on the game thread at each zone's autosave.
// Saves of version 1 keep their tagged rows and still load; an older build refuses a version 2 save (Readable).
#include "EISaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveUnitSectionTest, "CursedLands.Development.Saves.UnitRowsSection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

namespace
{
constexpr int32 FixtureUnits = 300;

FEISavedUnit FixtureRow(int32 I, float Hp)
{
	FEISavedUnit Row;
	Row.HP = Hp;
	Row.Mana = float(I % 7);
	Row.Location = FVector(100.0 * I, -37.5 * I, 12.0);
	Row.Yaw = float(I % 360);
	Row.bPresent = I % 3 != 0;
	Row.bHasScriptIdentity = true;
	Row.ScriptIdentity = 1000 + I;
	Row.ScriptIdentitySpawnIndex = I;
	Row.Side = 1 + I % 4;
	Row.bHasPetState = true;  // as a game writes it; a load resolves it only on rows written before the field
	return Row;
}

UEISaveGame* UnitSectionFixture()
{
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->Map = TEXT("zone19");
	for (int32 I = 0; I < FixtureUnits; ++I) Save->Units.Add(FixtureRow(I, 10.0f + I));
	Save->Party = {FixtureRow(1, 55.0f), FixtureRow(2, 66.0f)};
	Save->DetachedUnits = {FixtureRow(3, 77.0f)};
	Save->LmpBodies = {FixtureRow(4, 88.0f)};
	return Save;
}

FString GFirstDifference;

bool SameRows(const TArray<FEISavedUnit>& A, const TArray<FEISavedUnit>& B)
{
	if (A.Num() != B.Num())
	{
		GFirstDifference = FString::Printf(TEXT("%d rows against %d"), A.Num(), B.Num());
		return false;
	}
	for (int32 I = 0; I < A.Num(); ++I)
		for (TFieldIterator<FProperty> It(FEISavedUnit::StaticStruct()); It; ++It)
			if (!It->Identical_InContainer(&A[I], &B[I]))
			{
				GFirstDifference = FString::Printf(TEXT("row %d field %s"), I, *It->GetName());
				return false;
			}
	return true;
}

bool SameUnits(const UEISaveGame& A, const UEISaveGame& B)
{
	return SameRows(A.Units, B.Units) && SameRows(A.Party, B.Party) && SameRows(A.DetachedUnits, B.DetachedUnits)
		&& SameRows(A.LmpBodies, B.LmpBodies);
}

bool HasUnitSection(const TArray<uint8>& Bytes)
{
	const uint8 Magic[4] = {'E', 'I', 'U', 'R'};
	for (int32 I = 0; I + 4 <= Bytes.Num(); ++I)
		if (FMemory::Memcmp(&Bytes[I], Magic, 4) == 0) return true;
	return false;
}
}

bool FEISaveUnitSectionTest::RunTest(const FString& Parameters)
{
	UEISaveGame* Save = UnitSectionFixture();
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("the save serialises"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
	TestEqual(TEXT("a new save is version 2"), Save->Version, 2);
	TestEqual(TEXT("saving leaves the object's rows in place"), Save->Units.Num(), FixtureUnits);
	TestTrue(TEXT("the rows are the unit section"), HasUnitSection(Bytes));
	// Tagged whole, a row took about 13.7 KB (every field's name and type); against the reference row, a few hundred
	// bytes. Before: about 4.1 MB for this fixture.
	AddInfo(FString::Printf(TEXT("%d rows in %d bytes"), FixtureUnits + 4, Bytes.Num()));
	TestTrue(TEXT("a row stores only the fields it changed"), Bytes.Num() < FixtureUnits * 1500);
	const UEISaveGame* Back = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
	TestTrue(TEXT("the save reads back"), Back != nullptr);
	if (Back)
	{
		TestTrue(TEXT("every row of the four lists comes back"), SameUnits(*Save, *Back));
		if (!GFirstDifference.IsEmpty()) AddInfo(TEXT("first difference: ") + GFirstDifference);
		TestEqual(TEXT("the tagged fields come back"), Back->Map, FString(TEXT("zone19")));
		TestTrue(TEXT("a row's default fields stay defaults"), Back->Units.Num() > 1 && Back->Units[1].PartFractions.Num() == 0);
	}

	// A version 1 save: its rows in the tagged arrays, no section. A non-persistent archive writes the old form; the
	// engine's save header is what precedes the object in SaveGameToMemory's bytes.
	TArray<uint8> Body, OldBody;
	{
		FMemoryWriter Writer(Body, /*bIsPersistent*/ true);
		FObjectAndNameAsStringProxyArchive Ar(Writer, false);
		Save->Serialize(Ar);
	}
	Save->Version = 1;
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
	TestFalse(TEXT("the old form has no unit section"), HasUnitSection(Legacy));
	UEISaveGame* Old = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Legacy));
	TestTrue(TEXT("a version 1 save still loads its rows"), Old && Old->Version == 1 && SameUnits(*Save, *Old));
	TestTrue(TEXT("a version 1 save is readable"), Old && UEISaveGame::Readable(Old->Version));

	// Written again, a save read as version 1 takes this build's form, so an older build refuses it instead of loading
	// it without its units.
	if (Old)
	{
		TArray<uint8> Again;
		TestTrue(TEXT("the old save is written again"), UGameplayStatics::SaveGameToMemory(Old, Again));
		TestTrue(TEXT("rewritten, it is version 2 with the section"), Old->Version == 2 && HasUnitSection(Again));
		const UEISaveGame* Round = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Again));
		TestTrue(TEXT("and its rows come back"), Round && SameUnits(*Save, *Round));
	}
	TestFalse(TEXT("a newer save is refused"), UEISaveGame::Readable(UEISaveGame::CurrentVersion + 1));
	TestFalse(TEXT("an unset version is refused"), UEISaveGame::Readable(0));
	return true;
}
#endif
