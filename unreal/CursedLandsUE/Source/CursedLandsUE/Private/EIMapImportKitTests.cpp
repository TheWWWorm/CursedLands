#if WITH_DEV_AUTOMATION_TESTS
// PAR-9b0c6af: a .mob UNIT record whose stats block imports starts from an empty kit (477b00 -> 5315b0 releases the
// prototype's armour, weapons, spells) and equips only the record's lists; a record that does not import keeps the
// prototype's kit. Run through the map's real spawn conversion.
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMapImportKitTest, "CursedLands.Campaign.Load.ImportedRecordWearsItsOwnKit",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMapImportKitTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->CampaignId() == TEXT("cursed_lands") && D->Game().db)
			{
				Data = D;
				GI = Context.World()->GetGameInstance();
				break;
			}
	if (!TestTrue(TEXT("the base campaign's data"), Data && GI)) return false;
	const ei::Database& Db = *Data->Game().db;

	// A prototype with a kit of its own, and a weapon id that is not in it.
	std::string Proto;
	ei::play::MapUnitKit Own;
	for (const ei::DbRow& Row : Db.table("monster_prototypes"))
	{
		const std::string Name = ei::Database::text(Row, "name");
		const ei::play::MapUnitKit Kit = ei::play::mapUnitKit(Db, Name, {}, {}, false, {});
		if (Kit.found && !Kit.weapons.empty() && !Kit.armors.empty()) { Proto = Name; Own = Kit; break; }
	}
	if (!TestFalse(TEXT("a prototype that wears armour and holds a weapon"), Proto.empty())) return false;
	std::string RecordWeapon;
	for (const ei::DbRow& W : Db.table("weapons"))
	{
		const std::string Id = ei::lower(ei::Database::text(W, "name"));
		if (!Id.empty() && std::find(Own.weapons.begin(), Own.weapons.end(), Id) == Own.weapons.end()) { RecordWeapon = Id; break; }
	}
	if (!TestFalse(TEXT("a weapon the prototype does not hold"), RecordWeapon.empty())) return false;

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	Map->SceneryFactory = [] { return ei::Mob(); };
	FString Failure;
	if (!Map->LoadMap(Data->CampaignRoot(), TEXT("zone8"), TEXT("zone8"), false, false, Failure)) { AddError(Failure); return false; }

	ei::MobObject O;
	O.kind = "UNIT";
	O.prototype = Proto;
	O.name = Proto;
	O.hasWeapons = O.hasArmors = true;
	O.weapons = {RecordWeapon};
	O.stats.assign(43, 0);
	O.stats[1] = 100;      // a non-empty block, as FEIMobImportDamageBytesTest uses (mobImports)
	O.needImport = 1;
	const FEIUnitSpawn Imported = Map->MapUnitSpawn(O);
	TestEqual(TEXT("an importing record holds its own weapon alone (before: the prototype's beside it)"), Imported.Weapons.Num(), 1);
	TestEqual(TEXT("and wears nothing of the prototype's (before: all of it)"), Imported.Armors.Num(), 0);
	if (Imported.Weapons.Num() == 1)
		for (const std::string& Held : Own.weapons)
			TestFalse(TEXT("the prototype's weapon is not carried"), Imported.Weapons[0].Equals(UTF8_TO_TCHAR(Held.c_str()), ESearchCase::IgnoreCase));

	O.needImport = 0;
	const FEIUnitSpawn Plain = Map->MapUnitSpawn(O);
	TestEqual(TEXT("control: a record that does not import keeps the prototype's weapons"), Plain.Weapons.Num(), int32(Own.weapons.size()));
	TestEqual(TEXT("and its armour"), Plain.Armors.Num(), int32(Own.armors.size()));
	return !HasAnyErrors();
}
#endif
