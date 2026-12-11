#if WITH_DEV_AUTOMATION_TESTS
// GH-313: a unique enchanted weapon (Harad's spear "spear.mithrill[lightning {it;e2;e2}]", the prototype's raw
// form) showed its spec in the name and material, had no enchanted pulse and lost its spell. Kits now take the
// remake's enchanted form (ei::play::canonicalEquipment, Godot's Items.canonical_equipment), and an older save's
// bag and unit kits are repaired on load through UEIGameDataSubsystem::CanonicalItem.
#include "EIFormats.h"
#include "EIFormats_camp.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "Misc/ScopeExit.h"
#include "Engine/GameInstance.h"
#include "EISaveGame.h"
#include "EIUnit.h"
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
// PAR-f2a069f: an older save keeps a unique item's raw '[spell {..}]' id and its constant spell's countdown under
// "<raw id>#0". The load gives the item its canonical id (GH-313) but kept the countdown's raw key, which matched
// nothing (ei::shops::constantSpells keys by the item's id): the constant spell fired again at once. The countdown
// now follows its item.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIUniqueGearCountdownTest, "CursedLands.Campaign.Items.OldSaveCountdownFollowsItem",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIUniqueGearCountdownTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->Game().db) { GI = Context.World()->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("open game data"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	FString Old;
	for (const ei::DbRow& Proto : Data->Game().db->table("monster_prototypes"))
	{
		const std::string Raw = ei::Database::text(Proto, "weapon");
		if (Raw.find('[') != std::string::npos) { Old = UTF8_TO_TCHAR(ei::lower(Raw).c_str()); break; }
	}
	if (!TestFalse(TEXT("the data has a unique weapon in the raw form"), Old.IsEmpty())) return false;
	const FString Canonical = Data->CanonicalItem(Old);
	if (!TestNotEqual(TEXT("its canonical id differs"), Canonical, Old)) return false;

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIUnit* Hero = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
	if (!TestNotNull(TEXT("a hero"), Hero)) return false;
	Hero->Prototype = TEXT("Human Hero");
	Hero->ApplyStats(Data->UnitStats(TEXT("Human Hero")));
	Hero->bPlayerUnit = true;
	FEISavedUnit In;
	In.Prototype = Hero->Prototype;
	In.Location = FVector(0, 0, 100);
	In.Weapons = {Old};
	In.ConstantCountdowns.Add(Old + TEXT("#0"), 5);
	In.ConstantCountdowns.Add(TEXT("ring.gold|weak{it}#1"), 3);  // an ordinary key is kept as it was
	Hero->RestoreState(In);
	TestTrue(TEXT("the weapon has its canonical id"), Hero->Weapons.Num() == 1 && Hero->Weapons[0] == Canonical);
	const std::string Key = ei::shops::unworn(TCHAR_TO_UTF8(*Canonical)) + "#0";
	const auto Found = Hero->ConstantCountdowns.find(Key);
	TestTrue(FString::Printf(TEXT("its countdown follows it (before: kept under the raw key; %s)"), UTF8_TO_TCHAR(Key.c_str())),
		Found != Hero->ConstantCountdowns.end() && Found->second == 5);
	TestTrue(TEXT("no countdown is left under the raw key"), !Hero->ConstantCountdowns.count(std::string(TCHAR_TO_UTF8(*Old)) + "#0"));
	TestTrue(TEXT("an ordinary key is unchanged"), Hero->ConstantCountdowns.count("ring.gold|weak{it}#1") && Hero->ConstantCountdowns["ring.gold|weak{it}#1"] == 3);
	return !HasAnyErrors();
}

#endif
