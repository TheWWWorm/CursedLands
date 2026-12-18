#if WITH_DEV_AUTOMATION_TESTS
// PAR-130178b: the camp's dressing screen took a right press only on the skills pages, so a right click on a weapon
// cell did nothing. camp_view.gd (the original's HeroEquipPanel::RightDown) makes that weapon the active one, with
// change.wav. The camp now does it through the weapon bar's own order (EIEquipmentView::SelectIn), on every seat.
#include "EICamp.h"
#include "EICampScreen.h"
#include "EIFormats.h"
#include "EIFormats_camp.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampWeaponSelectTest, "CursedLands.Campaign.Camp.RightClickSelectsWeapon",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampWeaponSelectTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("no Slate here: the camp screen is not built"));
		return true;
	}
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const auto& Context : GEngine->GetWorldContexts())
			if (auto* Candidate = UEIGameDataSubsystem::Get(Context.World());
				Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				Data = Candidate;
				break;
			}
	if (!TestTrue(TEXT("stock campaign database and game instance"), Game && Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	World->SetGameMode(FURL(nullptr, TEXT("/Temp/EICampWeaponSelect?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute));
	AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>();
	if (!TestNotNull(TEXT("a play state"), GS)) return false;
	World->SetGameState(GS);
	UEICampSubsystem* Camp = UEICampSubsystem::Get(World);
	if (!TestNotNull(TEXT("the camp"), Camp)) return false;

	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	const auto Stats = Data->UnitStats(Row.Prototype);
	Row.Template = Stats.Figure;
	Row.Complexion = Stats.Complexion;
	Row.Texture = TEXT("default0");
	auto* Hero = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
	if (!TestNotNull(TEXT("a hero"), Hero)) return false;
	Hero->bPlayerUnit = true;
	Hero->Weapons = {TEXT("sword.iron"), TEXT("short sword.iron")};
	Hero->WeaponWear = {0.0f, 0.0f};
	Hero->EnsureWeaponCellInstances();
	Hero->RefreshEquipment();
	Camp->StandInHero = Hero;

	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Camp);
	Screen->Mode = TEXT("weapons");
	const int32 Selections = Hero->WeaponSelections;
	const ei::hud::Rect Second = ei::camp::topRect(1);
	TestTrue(TEXT("a right press on the second weapon cell selects it (before: nothing)"),
		Screen->SelectCellAt(Second.x + Second.w * 0.5f, Second.y + Second.h * 0.5f));
	TestEqual(TEXT("the short sword is in hand"), Hero->Weapons.IsEmpty() ? FString() : Hero->Weapons[0], FString(TEXT("short sword.iron")));
	TestEqual(TEXT("one selection"), Hero->WeaponSelections - Selections, 1);
	TestTrue(TEXT("with change.wav"), Camp->PressSounds.Contains(TEXT("change.wav")));
	// A cell past the hero's weapons, or the third and fourth cells with two weapons, select nothing.
	const ei::hud::Rect Third = ei::camp::topRect(2);
	TestFalse(TEXT("an empty cell selects nothing"), Screen->SelectCellAt(Third.x + Third.w * 0.5f, Third.y + Third.h * 0.5f));
	TestEqual(TEXT("still one selection"), Hero->WeaponSelections - Selections, 1);

	// AUD-7c914c6: two copies of one weapon, the one in hand worn more. A press on the other takes that other off.
	const ei::Database& Db = *Data->Game().db;
	FString Blade;
	for (const ei::DbRow& Weapon : Db.table("weapons"))
	{
		const std::string Name = ei::Database::text(Weapon, "name") + ".steel";
		if (ei::play::itemMaxDurability(Db, Name) <= 4.0f) continue;
		Blade = UTF8_TO_TCHAR(Name.c_str());
		break;
	}
	if (!TestFalse(TEXT("a weapon that wears"), Blade.IsEmpty())) return false;
	const std::string BladeId = TCHAR_TO_UTF8(*Blade);
	const float Full = ei::play::itemMaxDurability(Db, BladeId);
	Hero->Weapons = {Blade, TEXT("sword.iron"), Blade};
	Hero->WeaponWear = {Full * 0.5f, 0.0f, Full * 0.25f};
	Hero->EnsureWeaponCellInstances();
	Hero->RefreshEquipment();
	const FString Other = UTF8_TO_TCHAR(ei::camp::withWear(BladeId, Full * 0.25f).c_str());
	const int32 Unequips = Camp->Unequips;
	Camp->Press(Other, TEXT("worn"));
	TestEqual(TEXT("one piece came off: ") + Camp->LastPress, Camp->Unequips - Unequips, 1);
	if (!TestTrue(TEXT("two weapons stay"), Hero->Weapons.Num() == 2 && Hero->WeaponWear.Num() == 2)) return false;
	TestEqual(TEXT("the copy in hand stays (before: it was taken)"), Hero->Weapons[0], Blade);
	TestEqual(TEXT("with its own wear"), Hero->WeaponWear[0], Full * 0.5f, 0.01f);
	TestEqual(TEXT("the pressed copy is in the bag"), GS->Bag.FindRef(Other), 1);

	// GPA-spells-5: a piece with spent charge comes off like any other, and the charge stays on it both ways.
	// Before, the cell's entry was looked up plain, so a discharged piece stayed on; and the bag's copy came back full.
	const std::string ChargedId = "unique sword.steel|weak{it}";
	const float FullCharge = ei::shops::charge(Db, ChargedId);
	if (!TestTrue(TEXT("an enchanted blade with a charge"), FullCharge > 0.0f)) return false;
	const std::string SpentId = ei::shops::withCharge(Db, ChargedId, FullCharge * 0.25f);
	const auto ChargeOf = [&Db](const FString& Item) { return ei::shops::charge(Db, TCHAR_TO_UTF8(*Item)); };
	GS->Bag.Reset();
	Hero->Weapons = {TEXT("sword.iron"), UTF8_TO_TCHAR(SpentId.c_str())};
	Hero->WeaponWear = {0.0f, 2.0f};
	Hero->EnsureWeaponCellInstances();
	Hero->RefreshEquipment();
	const FString SpentCell = UTF8_TO_TCHAR(ei::camp::withWear(SpentId, 2.0f).c_str());
	Camp->Press(SpentCell, TEXT("worn"));
	if (!TestTrue(FString::Printf(TEXT("the discharged blade comes off (before: it stuck): %s"), *Camp->LastPress),
		Hero->Weapons.Num() == 1 && GS->Bag.Num() == 1)) return false;
	const FString InBag = GS->Bag.CreateConstIterator().Key();
	TestEqual(TEXT("the bag's copy keeps the spent charge"), ChargeOf(InBag), FullCharge * 0.25f, 0.01f);
	TestEqual(TEXT("and its wear"), ei::camp::wearOf(TCHAR_TO_UTF8(*InBag)), 2.0f, 0.01f);
	Camp->Press(InBag, TEXT("bag"));
	if (!TestTrue(TEXT("it goes on again: ") + Camp->LastPress, Hero->Weapons.Num() == 2 && GS->Bag.IsEmpty())) return false;
	TestEqual(TEXT("still with a quarter of its charge (before: full again)"), ChargeOf(Hero->Weapons.Last()), FullCharge * 0.25f, 0.01f);
	return !HasAnyErrors();
}
#endif
