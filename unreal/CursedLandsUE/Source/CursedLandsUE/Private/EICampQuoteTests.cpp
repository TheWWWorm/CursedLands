#if WITH_DEV_AUTOMATION_TESTS
// AUD-4d8604f: the trade quote (Deal, called by every paint) priced each copy in the buy and sell piles separately, so a
// 300-copy pile looked the same item's price up 300 times. Each copy is still quoted at its own rounded unit price,
// but an item's price is now looked up once per pile.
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampQuoteOnceTest, "CursedLands.Campaign.Camp.QuotePricesEachItemOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampQuoteOnceTest::RunTest(const FString& Parameters)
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

	Camp->ShopId = 3;  // a record that sells items (shop_tests uses it)
	GS->Shops.FindOrAdd(3);
	GS->Money = 100000000;
	TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
	Screen->SetOwner(Camp);
	Screen->Mode = TEXT("itemtrade");
	const FString Bow = TEXT("long bow.iron"), Axe = TEXT("long bow.iron@0~3");
	const int32 BowPrice = Screen->Price(Bow, true), AxeSell = Screen->Price(Axe, false);
	AddInfo(FString::Printf(TEXT("bow %d, sold bow %d"), BowPrice, AxeSell));
	if (!TestTrue(TEXT("both bows have prices"), BowPrice > 0 && AxeSell > 0)) return false;
	Screen->BuyPile.Reset();
	for (int32 I = 0; I < 300; ++I) Screen->BuyPile.Add(Bow);
	Screen->SellPile = {Axe, Axe};

	Screen->PriceLookups = 0;
	const ei::camp::TradeDeal D = Screen->Deal();
	AddInfo(FString::Printf(TEXT("quote: %d lookups, total %d"), Screen->PriceLookups, D.total));
	TestEqual(TEXT("one lookup per item and pile (before: one per copy, 302)"), Screen->PriceLookups, 2);
	TestEqual(TEXT("the quote is every copy's price"), D.total, 300 * BowPrice - 2 * AxeSell);
	TestTrue(TEXT("and can be accepted"), D.can);
	return !HasAnyErrors();
}
#endif
