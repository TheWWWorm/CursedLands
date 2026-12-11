#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include <cmath>

// Rules the parity audits fixed, asked of the installed game's own data as the running game reads it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFixedRulesDataTest, "CursedLands.Campaign.Items.FixedRulesOnInstalledData",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFixedRulesDataTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World());
				Open && Open->IsOpen() && Open->CampaignId() == TEXT("cursed_lands") && Open->Game().db)
			{
				Data = Open;
				break;
			}
	if (!TestNotNull(TEXT("open base campaign database"), Data)) return false;
	const ei::GameData& Game = Data->Game();
	const ei::Database& Db = *Game.db;

	// PAR-14dbdfa: a corpse's gold is below the record's maximum (before: up to it). Real rolls of a stock prototype.
	{
		FString Prototype;
		int32 Max = 0;
		for (const ei::DbRow& Row : Db.table("monster_prototypes"))
		{
			const std::string Name = ei::Database::text(Row, "name");
			const ei::play::UnitStats Stats = ei::play::unitStats(Db, Name);
			if (Stats.loot[0] >= 20.0f && Stats.loot[2] >= 1.0f && Stats.loot[3] >= Stats.loot[2] + 2.0f && Stats.loot[3] < 60.0f && Stats.rareLoot[2] <= 0.0f && Stats.rareLoot[3] <= 0.0f)
			{
				Prototype = UTF8_TO_TCHAR(Name.c_str());
				Max = int32(Stats.loot[3]);
				break;
			}
		}
		if (TestFalse(TEXT("a prototype that drops gold"), Prototype.IsEmpty()))
		{
			int32 Most = 0;
			for (int32 I = 0; I < 20000; ++I)
				for (const FString& Item : Data->RollLoot(Prototype, {}, {}))
					if (Item.StartsWith(TEXT("money ["))) Most = FMath::Max(Most, FCString::Atoi(*Item.Mid(7)));
			TestEqual(FString::Printf(TEXT("%s never drops its record's %d (before: it could)"), *Prototype, Max), Most, Max - 1);
		}
	}

	// AUD-e8c6166: loot written "rune.CODE" is the rune it names.
	if (!Db.table("spell_modifiers").empty())
	{
		const FString Code = UTF8_TO_TCHAR(ei::Database::text(Db.table("spell_modifiers").front(), "code").c_str());
		const FString Rune = Data->CanonicalItem(TEXT("rune.") + Code);
		TestEqual(TEXT("a dotted rune is a rune (before: unknown)"), FString(UTF8_TO_TCHAR(ei::play::itemKind(Db, TCHAR_TO_UTF8(*Rune)).c_str())), FString(TEXT("rune")));
	}
	else AddError(TEXT("no spell modifiers in the data"));

	// PAR-8026d70: a hired hero's starting experience takes its Intelligence's factor.
	int32 Heroes = 0;
	for (const ei::DbRow& Row : Db.table("npcs"))
	{
		const float Int = ei::Database::number(Row, "int", 20.0f), Experience = ei::Database::number(Row, "experience", 0.0f);
		const FString Name = UTF8_TO_TCHAR(ei::Database::text(Row, "name").c_str());
		if (Experience <= 0.0f || FMath::IsNearlyEqual(Int, 25.0f)) continue;
		const FEIUnitStats Stats = Data->UnitStats(Name, true);
		if (!Stats.bFound) continue;
		const float Wanted = float(double(Experience) * std::pow(1.04, double(Int) - 25.0));
		TestTrue(FString::Printf(TEXT("%s holds %.1f (before: the row's %.1f): %.1f"), *Name, Wanted, Experience, Stats.TotalExperience),
			FMath::IsNearlyEqual(Stats.TotalExperience, Wanted, FMath::Max(1.0f, Wanted * 1e-4f)));
		++Heroes;
	}
	TestTrue(TEXT("heroes with another Intelligence than 25"), Heroes > 0);

	// AUD-d572e38: exactly half a point left is broken and protects nothing (before: rounded up to one).
	{
		const std::string Helm = "uniquegipathadagan helm.iron";
		const float Max = ei::play::itemMaxDurability(Db, Helm);
		if (TestTrue(TEXT("a helm with durability"), Max >= 2.0f))
		{
			const std::vector<float> Fresh = {0.0f}, Half = {Max - 0.5f};
			TestEqual(TEXT("a fresh helm protects"), int32(ei::play::wornLayerItems(Db, {Helm}, 0, &Fresh).size()), 1);
			TestEqual(TEXT("a helm with half a point left does not"), int32(ei::play::wornLayerItems(Db, {Helm}, 0, &Half).size()), 0);
			TestFalse(TEXT("one with 0.6 is whole"), ei::play::itemBroken(Db, Helm, Max - 0.6f));
		}
	}

	// PAR-75c4e7f: a sell-only item's description says so.
	{
		const FString Full = UTF8_TO_TCHAR(Game.text("string loot_item").c_str());
		FString Note;
		if (!Full.Split(TEXT("\n"), &Note, nullptr)) Note = Full;
		Note.TrimStartAndEndInline();
		std::string Loot;
		for (const ei::DbRow& Row : Db.table("loot_items"))
			if (const std::string Name = ei::Database::text(Row, "name"); ei::play::itemKind(Db, Name) == "loot")
			{
				Loot = Name;
				break;
			}
		if (TestTrue(TEXT("a loot item and the note's text"), !Note.IsEmpty() && !Loot.empty()))
		{
			TestTrue(TEXT("a loot item is for sale only (before: not said)"), FString(UTF8_TO_TCHAR(ei::play::itemText(Game, Loot).desc.c_str())).Contains(Note));
			TestFalse(TEXT("a potion is not"), FString(UTF8_TO_TCHAR(ei::play::itemText(Game, "tiny potion 1").desc.c_str())).Contains(Note));
		}
	}

	// PAR-13d9e84: an enchanted wand is "wand: spell" (before: "wand [spell]").
	{
		const FString Plain = UTF8_TO_TCHAR(ei::play::itemTitle(Game, "wand 1.malachite").c_str());
		const FString Full = UTF8_TO_TCHAR(ei::play::itemTitle(Game, "wand 1.malachite|healing").c_str());
		AddInfo(Full);
		TestTrue(TEXT("a wand's spell follows a colon"), !Plain.IsEmpty() && Full.StartsWith(Plain + TEXT(": ")) && !Full.Contains(TEXT("[")));
	}
	return !HasAnyErrors();
}
#endif
