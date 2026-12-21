#if WITH_DEV_AUTOMATION_TESTS
// AUD-033e72d: each tick of the trader's screen read the stock once for the row and then again, through GoodsLeft,
// for every row it tested and every cell it counted: a 40-row shop rebuilt the filtered stock list about 50 times a
// tick. The tick now reads it once and looks each count up by item (camp_view.gd's shop_count), with the same rows
// and the same counts beside the buy pile.
#include "EIDaylightSubsystem.h"
#include "EICharacterView.h"
#include "EIUnit.h"
#include "EIFormats_coopguest.h"
#include "EICamp.h"
#include "EICampScreen.h"
#include "EICampaignSubsystem.h"
#include "EICoopGuest.h"
#include "EICoopSessionGameplayWire.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopTestSeat.h"
#include "EICoopViewWire.h"
#include "EIMapActor.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIPlayGameState.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampStockOnceTest, "CursedLands.Campaign.Camp.StockReadOncePerTick",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampStockOnceTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance();break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("no Slate here: the camp screen is not built"));
		return true;
	}
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
	AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>();
	if (!TestNotNull(TEXT("a play state"), GS)) return false;
	World->SetGameState(GS);
	UEICampSubsystem* Camp = UEICampSubsystem::Get(World);
	if (!TestNotNull(TEXT("the camp"), Camp)) return false;
	auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
	const int32 Switch = EIOptions::Get("switch_filters");
	EIOptions::Set("switch_filters", 0);
	ON_SCOPE_EXIT {EIOptions::Set("switch_filters", Switch);};

	// A trader with 40 charged bows, three of the first.
	Camp->ShopId = 1;
	FEIShopRecord& R = GS->Shops.FindOrAdd(1);
	R.Goods.Reset();
	R.Counts.Reset();
	for (int32 K = 1; K <= 40; ++K) { R.Goods.Add(FString::Printf(TEXT("long bow.iron@0~%d"), K)); R.Counts.Add(K == 1 ? 3 : 1); }
	if (!TestEqual(TEXT("the shop lists every row"), Camp->ShopGoods().Num(), 40)) return false;
	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Camp);
	Screen->Mode = TEXT("itemtrade");
	Screen->BuyPile = {TEXT("long bow.iron@0~1")};  // one of the three is in the buy pile

	Screen->StockReads = 0;
	Screen->TickScreen(FVector2D(1920.0, 1080.0), 0.016f);
	AddInfo(FString::Printf(TEXT("one tick: %d stock reads, %d goods"), Screen->StockReads, Screen->GoodsTotal));
	TestEqual(TEXT("every row shows"), Screen->GoodsTotal, 40);
	TestEqual(TEXT("one stock read a tick (before: one per row and cell)"), Screen->StockReads, 1);
	TestEqual(TEXT("the first cell is the first bow"), Screen->Goods[0], FString(TEXT("long bow.iron@0~1")));
	TestEqual(TEXT("its count leaves the buy pile's copy out"), Screen->GoodsCounts[0], 2);
	TestEqual(TEXT("and the second cell has its one"), Screen->GoodsCounts[1], 1);
	TestEqual(TEXT("the same count GoodsLeft gives"), Screen->GoodsCounts[0], Screen->GoodsLeft(Screen->Goods[0]));
	return !HasAnyErrors();
}
namespace
{
// An isolated world with a play state, the camp subsystem, and a player hero with skill ranks and 1000 experience.
struct FCampTrainingWorld
{
	UWorld* World = nullptr;
	UEICampSubsystem* Camp = nullptr;
	UEIDaylightSubsystem* Daylight = nullptr;
	AEIUnit* Hero = nullptr;
	~FCampTrainingWorld()
	{
		if (World) { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); }
	}
	bool Begin(FAutomationTestBase& Test, bool bLoadMap = false)
	{
		UGameInstance* GI = nullptr;
		if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) { GI = Open->GetGameInstance(); break; }
		if (!Test.TestNotNull(TEXT("game instance"), GI)) return false;
		auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
		if (!Test.TestTrue(TEXT("campaign database"), Data && Data->IsOpen() && Data->Game().db)) return false;
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(bLoadMap).CreateNavigation(false).CreateAISystem(false);
		World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!Test.TestNotNull(TEXT("world"), World)) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(GI);
		AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>();
		if (!Test.TestNotNull(TEXT("a play state"), GS)) return false;
		World->SetGameState(GS);
		Camp = UEICampSubsystem::Get(World);
		Daylight = UEIDaylightSubsystem::Get(World);
		Hero = World->SpawnActor<AEIUnit>();
		if (!Test.TestTrue(TEXT("the camp, the daylight and a hero"), Camp && Daylight && Hero)) return false;
		Hero->bPlayerUnit = true;
		Hero->Prototype = TEXT("Human Hero");
		Hero->HP = Hero->Stats.MaxHP = 100.0f;
		Hero->Skills = {5, 0, 0, 0, 0, 0};  // ei::play::SkillCount ranks: melee, archery, science, elemental, sense, astral
		Hero->Experience = 1000.0f;
		return true;
	}
};
}

// AUD-a98a5f9: a refused item build keeps the staged blueprint and material; only a settled deal clears the pile.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampRefusedBuildKeepsPileTest, "CursedLands.Campaign.Camp.RefusedBuildKeepsThePile",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICampRefusedBuildKeepsPileTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized()) { AddWarning(TEXT("no Slate here: the camp screen is not built")); return true; }
	FCampTrainingWorld Fix;
	if (!Fix.Begin(*this)) return false;
	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Fix.Camp);
	Screen->Mode = TEXT("itemconstr");  // IsConstr()
	Screen->Constr.bp = "bp sword";
	Screen->Constr.mat = "bronze";
	// The host's refusal: no trader is open, so Camp->Construct cannot settle (the same call Accept makes).
	const bool bDone = Fix.Camp->Construct(TEXT("bp sword"), TEXT("bronze"), FString(), false);
	if (!TestFalse(TEXT("the trader refuses the build"), bDone) || !TestEqual(TEXT("it is counted refused"), Fix.Camp->ConstrRefused, 1)) return false;
	Screen->GuestSettled(uint8(ei::coopguest::Order::Construct), bDone, FString(), TArray<FString>());
	TestTrue(TEXT("the blueprint and the material stay staged (before: cleared with no result)"),
		Screen->Constr.bp == "bp sword" && Screen->Constr.mat == "bronze");
	TestEqual(TEXT("the refusal is counted once"), Screen->DealsRefused, 1);
	TestEqual(TEXT("and nothing settled"), Screen->DealsSettled, 0);
	// Control: a settled deal replaces the pile (nothing made here: the pile is left empty).
	Screen->GuestSettled(uint8(ei::coopguest::Order::Construct), true, FString(), TArray<FString>());
	TestTrue(TEXT("a settled build clears the pile"), Screen->Constr.empty());
	TestEqual(TEXT("and counts as settled"), Screen->DealsSettled, 1);
	return !HasAnyErrors();
}

FEICoopSessionSpawn EICoopTestSeat::HeroRow(const AEIUnit& Hero, const FEICoopSessionBaseline& Header)
{
	FEICoopSessionSpawn Row;
	Row.View.CommandOwner = Header.LocalOwner;
	auto& Shape = Row.View.Shape;
	Shape = EICoopViewWire::Capture(Hero, Header.Owned, -1);
	const auto Stats = UEIGameDataSubsystem::Get(&Hero)->UnitStats(Hero.Prototype);
	Shape.Look.Prototype = Hero.Prototype;
	Shape.Look.Template = Stats.Figure;
	Shape.Look.Complexion = Stats.Complexion;
	Row.Motion = EICoopViewWire::CaptureMotion(Hero, Header.Owned, Shape.Version);
	return Row;
}

// Feed the guest the same hero, inventory and shop that its camp deals are tested against.
struct FCampGuestSeat
{
	explicit FCampGuestSeat(UWorld* In) : World(In), bMenuWas(EICoopSessionIdentity::MenuSession()) {}
	bool Begin(FAutomationTestBase& Test, const AEIUnit& Hero)
	{
		auto* Map = EICoopTestSeat::LoadGuestMap(World, Test);
		if (!Map) return false;
		Guest = World->SpawnActor<AEICoopSessionPlayerController>();
		if (!Test.TestNotNull(TEXT("the guest's seat"), Guest)) return false;
		Guest->ReplicaMap = Map;
		auto& Header = Guest->PendingGameplay;
		Header.Epoch = 3; Header.Roster = 1; Header.Baseline = 1; Header.Serial = 1;
		Header.LocalOwner = 1; Header.Owned = 41; Header.Count = 1;
		Header.Zone = TEXT("gz7g"); Header.Map = Header.Mob = TEXT("zone7");
		const auto Row = EICoopTestSeat::HeroRow(Hero, Header);
		FEICoopGuestView View;
		View.bHero = true;
		View.TutorialEpoch = Header.Epoch;
		View.TutorialHero = Header.Owned;
		View.EnemyBarBaseline = Header.Baseline;
		EICharacterView::CaptureRecord(Hero, View.Hero);
		const auto* GS = World->GetGameState<AEIPlayGameState>();
		View.Money = GS->Money;
		View.Bag = GS->Bag;
		const auto* Camp = UEICampSubsystem::Get(World);
		if (const auto* Shop = GS->Shops.Find(Camp->ShopId))
		{
			View.Shop = Camp->ShopId;
			View.ShopRecord = *Shop;
		}
		if (const auto* Campaign = UEICampaignSubsystem::Get(World)) // preserve the borrowed game instance
		{
			View.SideQuests = Campaign->SideQuests;
			View.Zones = Campaign->GuestZones.Array();
		}
		EICoopSessionIdentity::SetMenuSession(true);
		EICoopTestSeat::Set(World, NM_Client);
		Guest->Player = NewObject<ULocalPlayer>(GEngine);
		if (World->GetFirstPlayerController() != Guest) { World->AddController(Guest); bListed = true; }
		if (!Test.TestTrue(TEXT("staged guest baseline"), Guest->IncomingGameplay.begin(EICoopSessionWire::Header(Header)))) return false;
		Guest->ClientSessionGameplayChunk_Implementation(Header.Epoch, Header.Baseline, TArray<FEICoopSessionSpawn>{Row});
		if (!Test.TestTrue(TEXT("installed guest hero"), !Guest->SessionFailed() && Guest->InstallGameplayActors())) return false;
		Guest->GameplayActive = true; // no viewport or camera in this world
		Guest->ClientGuestView_Implementation(Header.Epoch, 1, EICoopGuest::Pack(View));
		return Test.TestTrue(TEXT("camp can order for the loaded guest party"),
			EICoopGuest::Guest(Camp) == Guest && Guest->SeatWorldLoaded() && Guest->GuestParty());
	}
	~FCampGuestSeat()
	{
		if (Guest) { if (bListed) World->RemoveController(Guest); Guest->Player = nullptr; }
		EICoopTestSeat::Set(World, NM_Standalone);
		EICoopSessionIdentity::SetMenuSession(bMenuWas);
	}
	UWorld* World;
	AEICoopSessionPlayerController* Guest = nullptr;
	bool bMenuWas, bListed = false;
};

// AUD-45083fd: a guest's spell constructor sends its deal and waits for the host. Before, the guest went on into the
// local settlement on its mirror of the bag and the shop and changed the pile at once; a refusal could show a spell the
// host never made, and a repeated Accept sent the deal again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampGuestSpellAwaitsHostTest, "CursedLands.Coop.Guest.SpellConstructorAwaitsTheHost",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICampGuestSpellAwaitsHostTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized()) { AddWarning(TEXT("no Slate here: the camp screen is not built")); return true; }
	FCampTrainingWorld Fix;
	if (!Fix.Begin(*this, true)) return false;
	UEICampSubsystem* Camp = Fix.Camp;
	FCampGuestSeat Seat(Fix.World);
	ON_SCOPE_EXIT { Camp->Screen.Reset(); };
	if (!Seat.Begin(*this, *Fix.Hero)) return false;

	ei::camp::SpellPile Pile;
	Pile.spell = "fireball";
	Pile.from = "bag";
	Pile.runes = {"rune:e1"};
	Pile.runeFrom = {"bag"};
	FString Op;
	TArray<FString> Made;
	TestFalse(TEXT("the guest's deal is not made on the spot"), Camp->SpellConstr(Pile, Op, Made));
	TestTrue(TEXT("it waits for the host"), Camp->GuestDealPending());
	TestEqual(TEXT("one deal is sent"), Camp->GuestDealsSent, 1);
	TestTrue(TEXT("nothing is settled on the guest's own records (before: built or refused there)"),
		Camp->SpellConstructs == 0 && Camp->SpellConstrRefused == 0 && Made.IsEmpty());
	TestFalse(TEXT("Accept again while it waits"), Camp->SpellConstr(Pile, Op, Made));
	TestEqual(TEXT("sends no second deal"), Camp->GuestDealsSent, 1);

	// The guest's screen, open with the pile staged.
	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Camp);
	Screen->SetVisibility(EVisibility::Visible);
	Screen->Mode = TEXT("spellconstr");
	Screen->Spell = Pile;
	Camp->Screen = Screen;
	if (!TestTrue(TEXT("the guest's screen is open"), Camp->IsOpen())) return false;
	const int64 First = Camp->GuestDeal;
	Camp->SettleGuestDeal(First - 1, 0, true, TEXT("build"), {TEXT("spell:fireball{e1}")});
	TestTrue(TEXT("an answer to an earlier order leaves the deal waiting"), Camp->GuestDealPending() && Screen->DealsSettled == 0);
	Camp->SettleGuestDeal(First, First, false, TEXT("build"), {TEXT("spell:fireball{e1}")});
	TestTrue(TEXT("refused: the keystone and the rune stay staged"),
		!Screen->Spell.ready && Screen->Spell.spell == "fireball" && Screen->Spell.runes == std::vector<std::string>{"rune:e1"});
	TestTrue(TEXT("refused: counted once, nothing settled"), Screen->DealsRefused == 1 && Screen->DealsSettled == 0 && !Camp->GuestDealPending());

	Camp->Screen.Reset();  // the order itself is sent as in the first deal
	Camp->SpellConstr(Pile, Op, Made);
	Camp->Screen = Screen;
	const int64 Second = Camp->GuestDeal;
	TestTrue(TEXT("a corrected deal is sent once the first was answered"), Camp->GuestDealsSent == 2 && Second > First);
	Camp->SettleGuestDeal(Second, Second, true, TEXT("build"), {TEXT("spell:fireball{e1}")});
	TestTrue(TEXT("built: the host's spell takes the pile's place"),
		Screen->Spell.ready && Screen->Spell.spell == "fireball{e1}" && Screen->Spell.from == "bag" && Screen->Spell.runes.empty());
	TestTrue(TEXT("built: settled once"), Screen->DealsSettled == 1 && Screen->DealsRefused == 1);
	return !HasAnyErrors();
}

// AUD-1f8a004: skills are bought at a camp only (a village or an open travel map), not in the field.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampTrainingNeedsACampTest, "CursedLands.Campaign.Camp.TrainingNeedsACamp",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICampTrainingNeedsACampTest::RunTest(const FString& Parameters)
{
	FCampTrainingWorld Fix;
	if (!Fix.Begin(*this)) return false;
	UEICampSubsystem& Camp = *Fix.Camp;
	UEICampSubsystem::FActing Acting(Camp, Fix.Hero, 0);
	const FEICharacterView* View = Camp.Character();
	if (!TestTrue(TEXT("the camp reads the hero with its training"), View && View->HasTraining() && View->IsAlive())) return false;
	const FEICharacterView Drawn = *View;

	// In the field: not a village, no travel map.
	if (!TestFalse(TEXT("the field is no camp"), Camp.CampAvailable())) return false;
	TestFalse(TEXT("a skill rank is not bought in the field (before: it was)"), Camp.TrainCharacter(Drawn, false, false, TEXT("melee")));
	TestEqual(TEXT("the rank is unchanged"), Fix.Hero->Skills[0], 5);
	TestEqual(TEXT("and so is the experience"), Fix.Hero->Experience, 1000.0f);
	TestFalse(TEXT("nor is a rank given back in the field"), Camp.TrainCharacter(Drawn, false, true, TEXT("melee")));
	TestEqual(TEXT("the rank is still 5"), Fix.Hero->Skills[0], 5);

	// Control: the same call in a village buys the rank and spends the experience.
	TGuardValue<std::string> Village(Fix.Daylight->Zone.type, "brief");
	if (!TestTrue(TEXT("a village is a camp"), Camp.CampAvailable())) return false;
	TestTrue(TEXT("in a village the rank is bought"), Camp.TrainCharacter(Drawn, false, false, TEXT("melee")));
	TestEqual(TEXT("rank 6"), Fix.Hero->Skills[0], 6);
	TestTrue(TEXT("and it cost experience"), Fix.Hero->Experience < 1000.0f);
	return !HasAnyErrors();
}

// GH-355. Two members may compare their own proposed ranks during one shop visit.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampTrainingTabsTest, "CursedLands.Campaign.Camp.TrainingTabsAndCharacters",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICampTrainingTabsTest::RunTest(const FString& Parameters)
{
	FCampTrainingWorld Fix;
	if (!Fix.Begin(*this)) return false;
	TGuardValue<std::string> Village(Fix.Daylight->Zone.type, "brief");
	AEIUnit* Other = Fix.World->SpawnActor<AEIUnit>();
	if (!TestNotNull(TEXT("second character"), Other)) return false;
	Other->bPlayerUnit = true;
	Other->Prototype = Fix.Hero->Prototype;
	Other->HP = Other->Stats.MaxHP = 100.0f;
	Other->Experience = Fix.Hero->Experience;
	Other->Skills = Fix.Hero->Skills;
	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Fix.Camp);
	Screen->Mode = TEXT("spells");
	int32 FirstCost = 0;
	{
		UEICampSubsystem::FActing Acting(*Fix.Camp, Fix.Hero, 0);
		Screen->TickScreen(FVector2D(1920, 1080), 0.016f);
		if (!TestTrue(TEXT("first preview"), Screen->StageTraining(*Fix.Camp->Character(), false, false, TEXT("melee")))) return false;
		FirstCost = Screen->Deal().total;
		TestTrue(TEXT("the preview costs XP"), FirstCost > 0);
		Screen->SetMode(TEXT("weapons"));
		Screen->SetMode(TEXT("spells"));
		TestEqual(TEXT("returning preserves the cost"), Screen->Deal().total, FirstCost);
	}
	{
		UEICampSubsystem::FActing Acting(*Fix.Camp, Other, 0);
		TestFalse(TEXT("the second cannot accept the first preview"), Screen->Deal().can);
		if (!TestTrue(TEXT("second preview"), Screen->StageTraining(*Fix.Camp->Character(), false, false, TEXT("melee")))) return false;
		Screen->CancelDeal();
		TestFalse(TEXT("the second cancelled"), Screen->Deal().can);
		TestEqual(TEXT("second retained XP"), Other->Experience, 1000.0f);
	}
	{
		UEICampSubsystem::FActing Acting(*Fix.Camp, Fix.Hero, 0);
		TestEqual(TEXT("the first kept the preview"), Screen->Deal().total, FirstCost);
		TestEqual(TEXT("the first retained XP until accepting"), Fix.Hero->Experience, 1000.0f);
		Screen->Accept();
		TestEqual(TEXT("first gained a rank"), Fix.Hero->Skills[0], 6);
		TestEqual(TEXT("first paid once"), Fix.Hero->Experience, 1000.0f - float(FirstCost));
		TestEqual(TEXT("second kept the original rank"), Other->Skills[0], 5);
	}
	return !HasAnyErrors();
}

// AUD-90e8fa0: training is staged in a preview; Cancel discards it and the hero keeps the ranks it had; Accept orders it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampTrainingCancelTest, "CursedLands.Campaign.Camp.CancelKeepsTheKnownRanks",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICampTrainingCancelTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized()) { AddWarning(TEXT("no Slate here: the camp screen is not built")); return true; }
	FCampTrainingWorld Fix;
	if (!Fix.Begin(*this)) return false;
	TGuardValue<std::string> Village(Fix.Daylight->Zone.type, "brief");
	UEICampSubsystem::FActing Acting(*Fix.Camp, Fix.Hero, 0);
	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Fix.Camp);
	Screen->Mode = TEXT("spells");
	Screen->TickScreen(FVector2D(1920.0, 1080.0), 0.016f);
	const FEICharacterView* View = Fix.Camp->Character();
	if (!TestTrue(TEXT("a hero the screen can train, at a camp"), View && View->HasTraining() && Fix.Camp->CampAvailable())) return false;
	const FEICharacterView Drawn = *View;

	// The entry's sequence: stage a raise, unlearn it by right-click, cancel.
	if (!TestTrue(TEXT("a raise is staged"), Screen->StageTraining(Drawn, false, false, TEXT("melee")))) return false;
	TestEqual(TEXT("staged only: the hero keeps rank 5 (before: bought at once)"), Fix.Hero->Skills[0], 5);
	TestEqual(TEXT("and its 1000 experience"), Fix.Hero->Experience, 1000.0f);
	if (!TestTrue(TEXT("the unlearn is staged on the preview"), Screen->StageTraining(Drawn, false, true, TEXT("melee")))) return false;
	Screen->CancelDeal();
	TestEqual(TEXT("Cancel leaves rank 5 (before: 4)"), Fix.Hero->Skills[0], 5);
	TestEqual(TEXT("and 1000 experience (before: 1007)"), Fix.Hero->Experience, 1000.0f);
	TestTrue(TEXT("nothing stays staged"), Screen->PendingTraining.IsEmpty());

	// Control: a staged raise that is accepted is ordered on the hero.
	if (!TestTrue(TEXT("a raise is staged again"), Screen->StageTraining(Drawn, false, false, TEXT("melee")))) return false;
	Screen->Accept();
	TestEqual(TEXT("Accept buys the rank"), Fix.Hero->Skills[0], 6);
	TestTrue(TEXT("for experience"), Fix.Hero->Experience < 1000.0f);
	return !HasAnyErrors();
}

// AUD-6ff3496: a guest's trade and repair wait for the host's outcome. Before, the guest settled its own copy of the
// purse, the bag and the shop, played the success and cleared the pile, whatever the host then decided.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampGuestTradeAwaitsHostTest, "CursedLands.Coop.Guest.TradeAndRepairAwaitTheHost",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICampGuestTradeAwaitsHostTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized()) { AddWarning(TEXT("no Slate here: the camp screen is not built")); return true; }
	FCampTrainingWorld Fix;
	if (!Fix.Begin(*this, true)) return false;
	UEICampSubsystem* Camp = Fix.Camp;
	auto* GS = Fix.World->GetGameState<AEIPlayGameState>();
	const FString Bow = TEXT("long bow.iron"), Worn = TEXT("long bow.iron@5.0");
	// A deal the guest's own records would settle: the shop has its last bow, the purse is full.
	Camp->ShopId = 1;
	FEIShopRecord& Shop = GS->Shops.FindOrAdd(1);
	Shop.Goods = {Bow};
	Shop.Counts = {1};
	GS->Money = 1000000;
	GS->Bag.Reset();
	GS->Bag.Add(Worn, 1);
	FCampGuestSeat Seat(Fix.World);
	ON_SCOPE_EXIT { Camp->Screen.Reset(); };
	if (!Seat.Begin(*this, *Fix.Hero)) return false;
	const auto Untouched = [&](const TCHAR* When)
	{
		const FEIShopRecord* Now = GS->Shops.Find(1);
		TestEqual(FString::Printf(TEXT("%s: the purse is as it was"), When), int64(GS->Money), int64(1000000));
		TestTrue(FString::Printf(TEXT("%s: so is the bag"), When), GS->Bag.Num() == 1 && GS->Bag.FindRef(Worn) == 1);
		TestTrue(FString::Printf(TEXT("%s: and the shop keeps its last bow"), When), Now && Now->Goods.Num() == 1 && Now->Counts.Num() == 1 && Now->Counts[0] == 1);
	};

	// The order as the screen's Accept sends it, with the pile on the screen.
	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Camp);
	Screen->SetVisibility(EVisibility::Visible);
	Screen->Mode = TEXT("itemtrade");
	Screen->BuyPile = {Bow};
	TestFalse(TEXT("the trade is not made on the spot"), Camp->Trade(Screen->BuyPile, Screen->SellPile));
	TestTrue(TEXT("it is sent once and waits for the host"), Camp->GuestDealPending() && Camp->GuestDealsSent == 1);
	Untouched(TEXT("after the trade is sent (before: bought on the guest)"));
	Camp->Screen = Screen;
	if (!TestTrue(TEXT("the guest's screen is open"), Camp->IsOpen())) return false;
	Camp->SettleGuestDeal(Camp->GuestDeal, Camp->GuestDeal, false, FString(), {});
	TestTrue(TEXT("the host refused: the pile stays to correct (before: cleared as bought)"),
		Screen->BuyPile.Num() == 1 && Screen->DealsRefused == 1 && Screen->DealsSettled == 0);

	Camp->Screen.Reset();
	Camp->Trade(Screen->BuyPile, Screen->SellPile);
	Camp->Screen = Screen;
	if (!TestTrue(TEXT("the trade goes out again"), Camp->GuestDealPending() && Camp->GuestDealsSent == 2)) return false;
	Camp->SettleGuestDeal(Camp->GuestDeal, Camp->GuestDeal, true, FString(), {Bow});
	TestTrue(TEXT("the host settled it: the pile clears"), Screen->BuyPile.IsEmpty() && Screen->DealsSettled == 1 && Screen->DealsRefused == 1);
	Untouched(TEXT("after the answer (the host's state carries the goods)"));

	// The repair pile alike.
	Screen->Mode = TEXT("repair");
	Screen->RepairPile = {Worn};
	Camp->Screen.Reset();
	TestFalse(TEXT("the repair is not made on the spot"), Camp->Repair(Screen->RepairPile));
	TestTrue(TEXT("it waits too"), Camp->GuestDealPending() && Camp->GuestDealsSent == 3);
	Untouched(TEXT("after the repair is sent (before: repaired on the guest)"));
	Camp->Screen = Screen;
	Camp->SettleGuestDeal(Camp->GuestDeal, Camp->GuestDeal, false, FString(), {});
	TestTrue(TEXT("a refused repair keeps its pile"), Screen->RepairPile.Num() == 1 && Screen->DealsRefused == 2 && Screen->DealsSettled == 1);
	Camp->Screen.Reset();
	Camp->Repair(Screen->RepairPile);
	Camp->Screen = Screen;
	Camp->SettleGuestDeal(Camp->GuestDeal, Camp->GuestDeal, true, FString(), {});
	TestTrue(TEXT("a settled one clears it"), Screen->RepairPile.IsEmpty() && Screen->DealsSettled == 2);
	return !HasAnyErrors();
}

// AUD-a9c6f24: a pile travels as counted entries, so a full stack fits in one order; more kinds than an order carries
// are refused on the guest at once. Before, the host dropped any list over 64 entries without an answer.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampGuestStackDealTest, "CursedLands.Coop.Guest.FullStackFitsOneDeal",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICampGuestStackDealTest::RunTest(const FString& Parameters)
{
	FCampTrainingWorld Fix;
	if (!Fix.Begin(*this, true)) return false;
	UEICampSubsystem* Camp = Fix.Camp;
	Camp->ShopId = 1;
	FCampGuestSeat Seat(Fix.World);
	if (!Seat.Begin(*this, *Fix.Hero)) return false;

	// One kind more than an order carries.
	TArray<FString> Kinds;
	for (int32 K = 1; K <= int32(ei::coopguest::MaxPileEntries) + 1; ++K) Kinds.Add(FString::Printf(TEXT("long bow.iron@0~%d"), K));
	const int64 OrdersBefore = Seat.Guest->LastGuestOrder();
	TestFalse(TEXT("65 kinds make no deal"), Camp->Trade({}, Kinds));
	TestTrue(TEXT("refused on the spot, nothing waits (before: sent, dropped and never answered)"),
		Camp->GuestDealsRefused == 1 && Camp->GuestDealsSent == 0 && !Camp->GuestDealPending());
	TestEqual(TEXT("and no order went out"), Seat.Guest->LastGuestOrder(), OrdersBefore);

	// The reported 65 copies of one thing.
	TArray<FString> Stack;
	Stack.Init(TEXT("long bow.iron"), int32(ei::coopguest::MaxPileEntries) + 1);
	Camp->Trade({}, Stack);
	TestTrue(TEXT("65 copies of one thing are one deal (before: dropped)"),
		Camp->GuestDealsSent == 1 && Camp->GuestDealPending() && Camp->GuestDealsRefused == 1);
	TestTrue(TEXT("as one order"), Seat.Guest->LastGuestOrder() > OrdersBefore);
	// What the host reads out of that order (its Order::Trade unpacks by the same rule).
	std::vector<std::string> Copies;
	TestTrue(TEXT("the host reads all 65 back"), ei::coopguest::unpackPile(ei::coopguest::packPile(std::vector<std::string>(65, "long bow.iron")),
		size_t(ei::shops::MaxTradeItems), Copies) && Copies.size() == 65 && Copies.back() == "long bow.iron");
	return !HasAnyErrors();
}

// AUD-0d67cf3: the info card reads the wear of the entry it shows. Before, an entry without "@" borrowed the wear of
// the hero's own copy of the same name, and a worn piece with spent charge ("id@0~n") read as undamaged.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampCardWearTest, "CursedLands.Campaign.Camp.InfoCardReadsItsOwnCopy",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICampCardWearTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized()) { AddWarning(TEXT("no Slate here: the camp screen is not built")); return true; }
	FCampTrainingWorld Fix;
	if (!Fix.Begin(*this)) return false;
	auto* Data = UEIGameDataSubsystem::Get(Fix.World);
	const ei::GameData& Game = Data->Game();
	const std::string Plain = "long bow.iron", Charged = "unique sword.steel|weak{it}";
	const float BowWear = ei::play::itemMaxDurability(*Game.db, Plain) * 0.5f, BladeWear = ei::play::itemMaxDurability(*Game.db, Charged) * 0.5f;
	const float Full = ei::shops::charge(*Game.db, Charged);
	if (!TestTrue(TEXT("a bow that wears and a blade with a charge"), BowWear > 1.0f && BladeWear > 1.0f && Full > 0.0f)) return false;
	const std::string Spent = ei::shops::withCharge(*Game.db, Charged, Full * 0.25f);
	// The hero carries a half-worn bow and a half-worn blade with most of its charge spent.
	Fix.Hero->Weapons = {UTF8_TO_TCHAR(Plain.c_str()), UTF8_TO_TCHAR(Spent.c_str())};
	Fix.Hero->WeaponWear = {BowWear, BladeWear};
	UEICampSubsystem::FActing Acting(*Fix.Camp, Fix.Hero, 0);
	const FEICharacterView* View = Fix.Camp->Character();
	if (!TestTrue(TEXT("the camp reads the hero's weapons"), View && View->Weapons.Num() == 2)) return false;
	const TArray<FString> Cells = View->WornWeaponCells();
	if (!TestEqual(TEXT("two weapon cells"), Cells.Num(), 2)) return false;

	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Fix.Camp);
	Screen->Mode = TEXT("itemtrade");
	const auto Card = [&](const FString& Entry) -> std::vector<std::string>
	{
		Screen->HoverItem = Entry;
		Screen->TickScreen(FVector2D(1920.0, 1080.0), 0.016f);
		TestEqual(TEXT("the card describes the entry"), Screen->InfoId, Entry);
		return Screen->Info.rows;
	};
	const auto Pristine = ei::play::itemText(Game, Plain, 0.0f).rows, Half = ei::play::itemText(Game, Plain, BowWear).rows;
	if (!TestTrue(TEXT("the card's rows tell the two bows apart"), Pristine != Half)) return false;
	TestTrue(TEXT("a pristine bow in the bag shows full durability (before: the equipped bow's)"), Card(UTF8_TO_TCHAR(Plain.c_str())) == Pristine);
	TestTrue(TEXT("the equipped bow's cell shows its own wear"), Card(Cells[0]) == Half);
	TestEqual(TEXT("the blade's cell carries its wear beside the spent charge"), ei::camp::wearOf(TCHAR_TO_UTF8(*Cells[1])), BladeWear, 0.06f);
	const auto Blade = Card(Cells[1]);
	TestTrue(TEXT("so its card is not a new blade's (before: undamaged)"),
		Blade == ei::play::itemText(Game, TCHAR_TO_UTF8(*Cells[1]), ei::camp::wearOf(TCHAR_TO_UTF8(*Cells[1]))).rows
		&& Blade != ei::play::itemText(Game, Spent, 0.0f).rows);
	return !HasAnyErrors();
}

// GH-337: empty cells change the two filters. An occupied cell still takes the piece back first.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampSlotFilterTest, "CursedLands.Campaign.Camp.ConstructorSlotFilters",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICampSlotFilterTest::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("Slate camp screen"), FSlateApplication::IsInitialized())) return false;
	FCampTrainingWorld Fix;
	if (!Fix.Begin(*this)) return false;
	const int32 Old = EIOptions::Get("switch_filters");
	ON_SCOPE_EXIT { EIOptions::Set("switch_filters", Old); };
	auto* GS = Fix.World->GetGameState<AEIPlayGameState>();
	Fix.Camp->ShopId = 3;
	FEIShopRecord& Shop = GS->Shops.FindOrAdd(3);
	Shop.Goods = {TEXT("bp:hammer"), TEXT("hammer.bronze"), TEXT("material.iron"), TEXT("material.leather"),
		TEXT("spell:fireball"), TEXT("keystone:fireball"), TEXT("rune:e1")};
	Shop.Counts.Init(2, Shop.Goods.Num());
	for (const FString& Item : Shop.Goods) GS->Bag.Add(Item, 1);
	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Fix.Camp);
	Screen->Mode = TEXT("itemconstr");
	auto Tick = [&] { Screen->TickScreen(FVector2D(3360, 2100), 0.016f); };
	auto Click = [&](int32 X, int32 Y, int32 Bag, int32 Goods)
	{
		Screen->ClickAt(X, Y);
		Tick();
		TestEqual(FString::Printf(TEXT("bag after %d,%d"), X, Y), Screen->Filter, Bag);
		TestEqual(FString::Printf(TEXT("stock after %d,%d"), X, Y), Screen->GoodsFilter[Screen->SpellGoods() ? 1 : 0], Goods);
	};
	EIOptions::Set("switch_filters", 0);
	Tick();
	Click(350, 250, 5, 5);
	EIOptions::Set("switch_filters", 1);
	Click(250, 300, 2, 5);
	TestTrue(TEXT("finished gear in both rows"), Screen->ShownGoods.Contains(TEXT("hammer.bronze"))
		&& Screen->ShownBag.Contains(TEXT("hammer.bronze")) && !Screen->ShownBag.Contains(TEXT("bp:hammer")));
	for (int32 F : {0, 1, 2, 3, 0}) Click(350, 250, 0, F);
	TestTrue(TEXT("weapon blueprints"), Screen->ShownGoods.Contains(TEXT("bp:hammer"))
		&& !Screen->ShownGoods.Contains(TEXT("material.iron")));
	const int32 Bp = Screen->ShownBag.IndexOfByKey(TEXT("bp:hammer"));
	if (!TestTrue(TEXT("visible blueprint in the bag"), Bp >= 0 && Bp < ei::camp::BagCells)) return false;
	const auto Cell = ei::camp::bagRect(Bp);
	Screen->ClickAt(Cell.x + 50, Cell.y + 50);
	Tick();
	TestTrue(TEXT("blueprint is staged"), Screen->Constr.bp == "bp:hammer");
	Click(450, 150, 0, 4);
	TestTrue(TEXT("materials include incompatible choices, still marked by the normal red overlay"),
		Screen->ShownGoods.Contains(TEXT("material.iron")) && Screen->ShownGoods.Contains(TEXT("material.leather"))
		&& !Screen->ShownGoods.Contains(TEXT("bp:hammer")));
	Click(350, 350, 2, 4);
	Click(350, 250, 2, 4);
	TestTrue(TEXT("taking back a filled slot takes precedence over cycling"), Screen->Constr.bp.empty());
	Screen->SetMode(TEXT("spellconstr"));
	Tick();
	Click(250, 300, 2, 5);
	TestTrue(TEXT("ready spells in both rows"), Screen->ShownGoods.Contains(TEXT("spell:fireball"))
		&& Screen->ShownBag.Contains(TEXT("spell:fireball")) && !Screen->ShownBag.Contains(TEXT("hammer.bronze")));
	for (int32 F : {0, 1, 2, 0}) Click(350, 300, 1, F);
	TestTrue(TEXT("elemental keystone"), Screen->ShownGoods.Contains(TEXT("keystone:fireball")));
	for (int32 F : {3, 4, 3}) Click(450, 150, 1, F);
	TestTrue(TEXT("runes in stock and both kinds of pieces in the bag"), Screen->ShownGoods.Contains(TEXT("rune:e1"))
		&& Screen->ShownBag.Contains(TEXT("rune:e1")) && Screen->ShownBag.Contains(TEXT("keystone:fireball"))
		&& !Screen->ShownBag.Contains(TEXT("spell:fireball")));
	EIOptions::Set("switch_filters", 0);
	Click(250, 300, 1, 3);
	return !HasAnyErrors();
}

// PAR-0bd7aaa: with a perk rank staged, its description priced the family's ranks from the live hero, so the staged rank
// still had a price and the next one's was not the row's. The description reads the training the rows show.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampPerkDescPreviewTest, "CursedLands.Campaign.Camp.PerkDescriptionPricesThePreview",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICampPerkDescPreviewTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized()) { AddWarning(TEXT("no Slate here: the camp screen is not built")); return true; }
	FCampTrainingWorld Fix;
	if (!Fix.Begin(*this)) return false;
	Fix.Hero->Experience = 1000000.0f;  // any first rank is affordable
	TGuardValue<std::string> Village(Fix.Daylight->Zone.type, "brief");
	UEICampSubsystem::FActing Acting(*Fix.Camp, Fix.Hero, 0);
	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Fix.Camp);
	Screen->Mode = TEXT("spells");
	Screen->TickScreen(FVector2D(1920.0, 1080.0), 0.016f);
	const FEICharacterView* View = Fix.Camp->Character();
	if (!TestTrue(TEXT("a hero the screen can train, at a camp"), View && View->HasTraining() && Fix.Camp->CampAvailable())) return false;
	const FEICharacterView Drawn = *View;

	// The first family on offer whose next rank has a price once its first is staged.
	std::vector<std::string> Offered;
	for (const ei::camp::SkillLine& L : Screen->Skills.lines)
		if (L.kind == ei::camp::SkillLine::Available && L.command == "perk") Offered.push_back(L.target);
	int32 Row = INDEX_NONE;
	for (const std::string& Code : Offered)
	{
		Screen->DropTraining();
		if (!Screen->StageTraining(Drawn, true, false, UTF8_TO_TCHAR(Code.c_str()))) continue;
		Screen->TickScreen(FVector2D(1920.0, 1080.0), 0.016f);
		for (int32 I = 0; I < int32(Screen->Skills.lines.size()) && Row == INDEX_NONE; ++I)
		{
			const ei::camp::SkillLine& L = Screen->Skills.lines[size_t(I)];
			if (L.kind == ei::camp::SkillLine::Known && L.code == Code && L.plate && L.cost > 0) Row = I;
		}
		if (Row != INDEX_NONE) break;
	}
	if (!TestTrue(FString::Printf(TEXT("a staged first rank with a priced second (%d families on offer)"), int32(Offered.size())), Row != INDEX_NONE)) return false;
	TestEqual(TEXT("staged only"), Screen->PendingTraining.Num(), 1);
	Screen->HoverSkill = Row;
	Screen->TickScreen(FVector2D(1920.0, 1080.0), 0.016f);
	const ei::camp::SkillLine& Line = Screen->Skills.lines[size_t(Row)];
	if (!TestTrue(TEXT("the family's ranks are described"), Screen->bPerkDesc && Screen->DescRanks.Num() >= 2)) return false;
	TestTrue(TEXT("the staged rank reads as known"), Screen->DescRanks[0].bKnown);
	TestTrue(FString::Printf(TEXT("and has no price left (%s; before: its full price)"), *Screen->DescRanks[0].Cost),
		Screen->DescRanks[0].Cost.EndsWith(TEXT(" 0")));
	TestTrue(FString::Printf(TEXT("the next rank costs what the row shows (%s, the row %lld)"), *Screen->DescRanks[1].Cost, (long long)Line.cost),
		Screen->DescRanks[1].Cost.EndsWith(FString::Printf(TEXT(" %lld"), (long long)Line.cost)));
	Screen->CancelDeal();
	return !HasAnyErrors();
}

#endif
