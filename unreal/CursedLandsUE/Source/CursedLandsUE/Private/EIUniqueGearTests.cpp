#if WITH_DEV_AUTOMATION_TESTS
// GH-313: a unique enchanted weapon (Harad's spear "spear.mithrill[lightning {it;e2;e2}]", the prototype's raw
// form) showed its spec in the name and material, had no enchanted pulse and lost its spell. Kits now take the
// remake's enchanted form (ei::play::canonicalEquipment, Godot's Items.canonical_equipment), and an older save's
// bag and unit kits are repaired on load through UEIGameDataSubsystem::CanonicalItem.
#include "EIFormats.h"
#include "EIFormats_camp.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIUniqueGearTest, "CursedLands.Campaign.Items.UniqueGearIsEnchanted",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIUniqueGearTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	UWorld* World = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->Game().db)
			{
				Data = D;
				World = Context.World();
				break;
			}
	if (!TestNotNull(TEXT("open game data"), Data)) return false;
	const ei::Database& Db = *Data->Game().db;
	// The data's unique weapons: every prototype weapon in the raw '[spell {..}]' form.
	int32 Checked = 0;
	for (const ei::DbRow& Proto : Db.table("monster_prototypes"))
	{
		const std::string Raw = ei::Database::text(Proto, "weapon");
		if (Raw.find('[') == std::string::npos) continue;
		const FString Old = UTF8_TO_TCHAR(ei::lower(Raw).c_str());
		const FString Id = Data->CanonicalItem(Old);
		const std::string Fixed = TCHAR_TO_UTF8(*Id);
		TestTrue(FString::Printf(TEXT("%s: the enchanted form (%s)"), *Old, *Id), !Id.Contains(TEXT("[")) && Id.Contains(TEXT("|")));
		TestFalse(TEXT("its spell is read"), ei::shops::spellOf(Fixed).empty());
		TestTrue(TEXT("its view pulses as an enchanted item's"), ei::camp::itemPulse(Db, Fixed) >= 0);
		const FString Title = UTF8_TO_TCHAR(ei::play::itemTitle(Data->Game(), Fixed).c_str());
		TestFalse(FString::Printf(TEXT("the title shows no spec (%s)"), *Title), Title.Contains(TEXT("{")) || Title.Contains(TEXT("mithrill[")));
		TestEqual(TEXT("the prototype's unit kit takes the same id"), FString(UTF8_TO_TCHAR(ei::play::unitStats(Db, ei::Database::text(Proto, "name")).weapon.c_str())), Id);
		// An older save's bag: the raw piece merges into the enchanted one.
		TMap<FString, int32> Bag{{Old, 1}, {Id, 1}};
		UEIGameDataSubsystem::CanonicalBag(World, Bag);
		TestTrue(TEXT("the bag holds one enchanted stack of two"), Bag.Num() == 1 && Bag.FindRef(Id) == 2);
		++Checked;
	}
	TestTrue(TEXT("the data has a unique weapon"), Checked > 0);
	TestEqual(TEXT("an ordinary id is unchanged"), Data->CanonicalItem(TEXT("sword.steel")), FString(TEXT("sword.steel")));
	TestEqual(TEXT("an enchanted id is unchanged"), Data->CanonicalItem(TEXT("sword.steel|weak{it}")), FString(TEXT("sword.steel|weak{it}")));
	return !HasAnyErrors();
}
#endif
