#if WITH_DEV_AUTOMATION_TESTS
// AUD-1a712c4: the trader's row looked for an arriving piece with everything from its '@' cut off, but the shop keeps
// a sold piece repaired with its spent charge ("<id>@0~<spent>", ei::shops::soldTo), so a charged sale was not found
// (the row did not scroll) or an uncharged copy of the same item was scrolled to. The row now looks for the
// repaired id the stock holds (ei::shops::repaired, camp_view.gd's Items.with_wear(it, 0.0)).
#include "EICamp.h"
#include "EICampScreen.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIPlayGameState.h"
#include "EISaveGame.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIShopChargedScrollTest, "CursedLands.Campaign.Camp.ShopRowFindsChargedSale",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIShopChargedScrollTest::RunTest(const FString& Parameters)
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
	const int32 Switch = EIOptions::Get("switch_filters");
	EIOptions::Set("switch_filters", 0);
	ON_SCOPE_EXIT {EIOptions::Set("switch_filters", Switch);};

	// A trader with ten charged bows and then the one the sale left: repaired, its spent charge kept.
	Camp->ShopId = 1;
	const auto Stock = [&](bool bPlainFirst)
	{
		FEIShopRecord& R = GS->Shops.FindOrAdd(1);
		R.Goods.Reset();
		R.Counts.Reset();
		if (bPlainFirst) { R.Goods.Add(TEXT("long bow.iron")); R.Counts.Add(1); }
		for (int32 K = 11; K <= 20; ++K) { R.Goods.Add(FString::Printf(TEXT("long bow.iron@0~%d"), K)); R.Counts.Add(1); }
		R.Goods.Add(TEXT("long bow.iron@0~2"));
		R.Counts.Add(1);
		return R.Goods.Num() - 1;
	};
	const int32 Last = Stock(false);
	auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
	if (!TestTrue(TEXT("a bow is tradeable"), ei::shops::tradeable(*Data->Game().db, "long bow.iron@0~2"))) return false;
	if (!TestEqual(TEXT("the row shows every piece"), Camp->ShopGoods().Num(), Last + 1)) return false;
	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Camp);

	// The sale of a worn charged bow arrives: the row scrolls to its repaired copy (before: not found, stayed).
	Screen->GoodsScroll[0] = 0;
	Screen->ShopReceived(TEXT("long bow.iron@3.5~2"));
	TestEqual(TEXT("the sold piece comes into view"), Screen->GoodsScroll[0], Last - 6);

	// An uncharged copy first in the row: still the sold piece (before: the plain copy, the row stayed at 0).
	const int32 LastWithPlain = Stock(true);
	Screen->GoodsScroll[0] = 0;
	Screen->ShopReceived(TEXT("long bow.iron@3.5~2"));
	TestEqual(TEXT("not the uncharged copy"), Screen->GoodsScroll[0], LastWithPlain - 6);

	// A shop piece taken back from the buy pile keeps its charge (the stock's own id).
	Screen->GoodsScroll[0] = 0;
	Screen->ShopReceived(TEXT("long bow.iron@0~2"));
	TestEqual(TEXT("a takeback finds its row"), Screen->GoodsScroll[0], LastWithPlain - 6);

	// Control: a plain piece still finds the plain row.
	Screen->GoodsScroll[0] = 5;
	Screen->ShopReceived(TEXT("long bow.iron@1.25"));
	TestEqual(TEXT("an uncharged sale scrolls to the plain copy"), Screen->GoodsScroll[0], 0);
	return !HasAnyErrors();
}
// AUD-2ca64bf: the world recharges a worn bag item while the camp is open (its "~" part changes); the staged repair
// still finds the copy with the same item and wear and repairs it, keeping its current charge. Another wear is another copy.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRepairSurvivesRechargeTest, "CursedLands.Campaign.Camp.RepairSurvivesARecharge",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRepairSurvivesRechargeTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance();break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen() && Data->Game().db)) return false;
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
	// The first trader that mends items in the campaign's records.
	int32 Id = 0;
	for (int32 K = 1; K < 64 && !Id; ++K)
		if (ei::shops::record(K, Camp->ShopEdition()) && ei::shops::sellsItems(K, Camp->ShopEdition())) Id = K;
	if (!TestTrue(TEXT("a trader that sells items"), Id > 0)) return false;
	Camp->ShopId = Id;
	if (!TestTrue(TEXT("a bow is tradeable"), ei::shops::tradeable(*Data->Game().db, "long bow.iron@25~2"))) return false;

	// The bag holds the copy as the world recharged it (spent charge 1.5); the staged id still names 2.
	GS->Money = 1000000;
	GS->Bag.Reset();
	GS->Bag.Add(TEXT("long bow.iron@25~1.5"), 1);
	const int32 Repairs = Camp->Repairs, Refused = Camp->RepairsRefused;
	TestTrue(TEXT("the staged repair settles (before: refused)"), Camp->Repair({TEXT("long bow.iron@25~2")}));
	TestEqual(TEXT("one repair counted"), Camp->Repairs, Repairs + 1);
	TestEqual(TEXT("none refused"), Camp->RepairsRefused, Refused);
	TestEqual(TEXT("the copy is mended and keeps its current charge"), GS->Bag.FindRef(TEXT("long bow.iron@0~1.5")), 1);
	TestEqual(TEXT("no worn copy is left"), GS->Bag.FindRef(TEXT("long bow.iron@25~1.5")), 0);
	TestTrue(TEXT("the mending was paid"), GS->Money < 1000000);

	// Another wear is another copy: refused, the bag and the purse untouched.
	GS->Bag.Reset();
	GS->Bag.Add(TEXT("long bow.iron@10~1"), 1);
	const int32 Money = GS->Money;
	TestFalse(TEXT("a different wear is not the staged copy"), Camp->Repair({TEXT("long bow.iron@25~1")}));
	TestEqual(TEXT("the bag is unchanged"), GS->Bag.FindRef(TEXT("long bow.iron@10~1")), 1);
	TestEqual(TEXT("and no money moved"), GS->Money, Money);
	return !HasAnyErrors();
}

#endif
