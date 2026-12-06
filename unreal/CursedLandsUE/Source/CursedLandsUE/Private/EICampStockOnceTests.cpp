#if WITH_DEV_AUTOMATION_TESTS
// AUD-033e72d: each tick of the trader's screen read the stock once for the row and then again, through GoodsLeft,
// for every row it tested and every cell it counted: a 40-row shop rebuilt the filtered stock list about 50 times a
// tick. The tick now reads it once and looks each count up by item (camp_view.gd's shop_count), with the same rows
// and the same counts beside the buy pile.
#include "EICamp.h"
#include "EICampScreen.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIPlayGameState.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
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
#endif
