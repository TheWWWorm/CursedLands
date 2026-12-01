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
#endif
