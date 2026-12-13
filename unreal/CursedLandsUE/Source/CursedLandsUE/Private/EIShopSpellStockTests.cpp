#if WITH_DEV_AUTOMATION_TESTS
// GH-323 (owner, Q-127): a trader's ready spells come from the party's best effective school knowledge and stay until
// a quest completion flags the restock; buying one does not depend on whether the selected hero can cast it. This
// runs the trader's real generation (UEICampSubsystem::PrepareShop) and sale (Trade) for a party of a fire mage and
// a hero without magic: the same stock whichever hero is selected, the spell the mage alone can cast sold while the
// other hero is selected, and the stock kept through a save and a reopening.
#include "EICamp.h"
#include "EICampScreen.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIPlayerController.h"
#include "EIPlayGameState.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIShopSpellStockTest, "CursedLands.Campaign.Camp.ShopSpellsFollowThePartyNotTheSelection",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIShopSpellStockTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance();break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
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
	AEIPlayerController* PC = World->SpawnActor<AEIPlayerController>();
	if (PC && World->GetFirstPlayerController() != PC) World->AddController(PC);  // the camp's roster reads the first seat
	if (!TestTrue(TEXT("the party's seat"), PC && World->GetFirstPlayerController() == PC)) return false;

	// A fire mage (elemental 30, intelligence 40: knowledge 45) and a hero without magic (knowledge -15).
	const auto Hero = [&](int32 Elemental, float Intel)
	{
		AEIUnit* U = World->SpawnActor<AEIUnit>();
		U->bPlayerUnit = true;
		U->Skills.Init(0, ei::play::SkillCount);
		for (int32 K = 0; K < ei::play::SkillCount; ++K)
			if (FString(ei::play::SkillList[K]) == TEXT("elemental")) U->Skills[K] = Elemental;
		U->Stats.Intel = Intel;
		return U;
	};
	AEIUnit* Mage = Hero(30, 40.0f);
	AEIUnit* Fighter = Hero(0, 10.0f);
	if (!TestTrue(TEXT("two heroes"), Mage && Fighter)) return false;

	// The first trader that sells spells in the campaign's records.
	int32 Id = 0;
	for (int32 K = 1; K < 64 && !Id; ++K)
		if (ei::shops::record(K, Camp->ShopEdition()) && ei::shops::sellsSpells(K, Camp->ShopEdition())) Id = K;
	if (!TestTrue(TEXT("a spell trader"), Id > 0)) return false;

	// One seed for every generation here (-EIShopSeed: n + the trader's id).
	const FString CommandLine = FCommandLine::Get();
	FCommandLine::Set(*(CommandLine + TEXT(" -EIShopSeed=323")));
	ON_SCOPE_EXIT {FCommandLine::Set(*CommandLine);};
	bool SelectedOk = true;
	const auto Stock = [&](const TArray<AEIUnit*>& Party, AEIUnit* Selected)
	{
		PC->SetParty(Party);
		PC->SelectOnly(Selected);
		SelectedOk &= PC->Selection().Num() == 1 && PC->Selection()[0].Get() == Selected;
		GS->Shops.FindOrAdd(Id).bRestock = true;
		Camp->ShopId = Id;
		TArray<FString> Spells;
		if (!Camp->PrepareShop(Id)) return Spells;
		for (const FString& Good : GS->Shops[Id].Goods)
			if (Good.StartsWith(TEXT("spell:"))) Spells.Add(Good);
		return Spells;
	};
	const TArray<FString> MageSelected = Stock({Mage, Fighter}, Mage);
	const TArray<FString> FighterSelected = Stock({Mage, Fighter}, Fighter);
	const TArray<FString> FighterAlone = Stock({Fighter}, Fighter);
	TestTrue(TEXT("each hero was the selection"), SelectedOk);
	AddInfo(FString::Printf(TEXT("trader %d: %d ready spells for the party, %d for the fighter alone"), Id, MageSelected.Num(), FighterAlone.Num()));
	TestTrue(TEXT("the party's mage brings ready spells"), MageSelected.Num() > 0);
	TestEqual(TEXT("the same stock whichever hero is selected"), FighterSelected, MageSelected);

	// A ready spell the fighter cannot cast but the mage can (its school's knowledge above the fighter's).
	const ei::Database& Db = *Data->Game().db;
	FString Beyond;
	for (const FString& Good : FighterSelected)
	{
		const ei::spells::Spell S = ei::spells::parse(Db, EIUnreal::Utf8(Good.RightChop(6)));
		if (!FighterAlone.Contains(Good) && S.subtype == "fire") {Beyond = Good;break;}
	}
	if (!TestFalse(TEXT("a fire spell only the party's mage allows"), Beyond.IsEmpty())) return false;

	// Saved stock: the record goes through a real save and back unchanged, and reopening does not regenerate it.
	PC->SetParty({Mage, Fighter});
	PC->SelectOnly(Fighter);
	GS->Shops.FindOrAdd(Id).bRestock = true;
	if (!TestTrue(TEXT("the trader opens"), Camp->PrepareShop(Id))) return false;
	const FEIShopRecord Before = GS->Shops[Id];
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->Shops = GS->Shops;
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("saved"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
	const UEISaveGame* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
	if (!TestTrue(TEXT("loaded"), Loaded && Loaded->Shops.Contains(Id))) return false;
	GS->Shops = Loaded->Shops;
	TestFalse(TEXT("no restock pending after the save"), GS->Shops[Id].bRestock);
	const int32 Restocks = Camp->Restocks;
	PC->SetParty({Fighter});
	if (!TestTrue(TEXT("the trader opens again"), Camp->PrepareShop(Id))) return false;
	TestEqual(TEXT("no new generation without a completed quest"), Camp->Restocks, Restocks);
	TestEqual(TEXT("the saved goods stay"), GS->Shops[Id].Goods, Before.Goods);
	TestEqual(TEXT("and their counts"), GS->Shops[Id].Counts, Before.Counts);

	// Buying the mage's fire spell while the fighter is selected (and the mage is not even in the party now).
	GS->Money = 1000000;
	GS->Bag.Reset();
	TestTrue(TEXT("the spell is for sale"), Camp->ShopGoods().ContainsByPredicate([&](const TPair<FString, int32>& G) {return G.Key == Beyond;}));
	TestTrue(TEXT("buying does not ask whether the selected hero can cast it"), Camp->Trade({Beyond}, {}));
	TestTrue(TEXT("the spell is in the bag"), GS->Bag.Contains(Beyond.ToLower()) || GS->Bag.Contains(Beyond));
	TestTrue(TEXT("money was taken"), GS->Money < 1000000);

	// AUD-a9b1e0c: the spell table's Accept goes off once the staged spell has left the shelf (another player's purchase).
	if (FSlateApplication::IsInitialized())
	{
		FEIShopRecord& Shelf = GS->Shops[Id];
		int32 Row = INDEX_NONE;
		for (int32 K = 0; K < Shelf.Goods.Num() && Row == INDEX_NONE; ++K)
			if (Shelf.Goods[K].StartsWith(TEXT("spell:")) && Shelf.Counts.IsValidIndex(K) && Shelf.Counts[K] > 0) Row = K;
		if (!TestTrue(TEXT("a spell left on the shelf"), Row != INDEX_NONE)) return false;
		GS->Money = 1000000;
		PC->SetParty({Mage, Fighter});
		PC->SelectOnly(Mage);
		TSharedRef<SEICampScreen> Screen = SNew(SEICampScreen);
		Screen->SetOwner(Camp);
		Screen->Mode = TEXT("spellconstr");
		Screen->Spell.spell = EIUnreal::Utf8(Shelf.Goods[Row].RightChop(6));
		Screen->Spell.from = "shop";
		Screen->Spell.ready = true;
		TestTrue(TEXT("a staged spell on the shelf can be accepted"), Screen->Deal().can);
		Shelf.Counts[Row] = 0;
		TestFalse(TEXT("and cannot once it is sold (before: it could)"), Screen->Deal().can);
	}
	return !HasAnyErrors();
}

// PAR-ca6c316: the constructor's stamina limit is the best hero's maximum x Int / 25 (0x60ffe0), not the raw maximum.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIConstructorPartyLimitsTest, "CursedLands.Campaign.Camp.ConstructorLimitScalesWithIntelligence",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIConstructorPartyLimitsTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance(); break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
	AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>();
	if (!TestNotNull(TEXT("a play state"), GS)) return false;
	World->SetGameState(GS);
	UEICampSubsystem* Camp = UEICampSubsystem::Get(World);
	AEIPlayerController* PC = World->SpawnActor<AEIPlayerController>();
	if (PC && World->GetFirstPlayerController() != PC) World->AddController(PC);
	if (!TestTrue(TEXT("camp and seat"), Camp && PC && World->GetFirstPlayerController() == PC)) return false;
	const auto Hero = [&](float Intel, float MaxStamina)
	{
		AEIUnit* U = World->SpawnActor<AEIUnit>();
		U->bPlayerUnit = true;
		U->Skills.Init(0, ei::play::SkillCount);
		U->Stats.Intel = Intel;
		U->Stats.MaxMana = MaxStamina;
		return U;
	};
	AEIUnit* Wise = Hero(40.0f, 50.0f);     // 50 x 40 / 25 = 80 mana units
	AEIUnit* Dull = Hero(10.0f, 50.0f);     // 50 x 10 / 25 = 20
	if (!TestTrue(TEXT("two heroes"), Wise && Dull)) return false;
	const auto Stamina = [&](const TArray<AEIUnit*>& Party)
	{
		PC->SetParty(Party);
		PC->SelectOnly(Party[0]);
		return Camp->PartyLimits(TEXT("fireball")).stamina;
	};
	TestEqual(TEXT("Int 40 with a maximum of 50 builds up to 80 (before: 50)"), Stamina({Wise}), 80);
	TestEqual(TEXT("Int 10 with a maximum of 50 builds only 20 (before: 50)"), Stamina({Dull}), 20);
	TestEqual(TEXT("the best hero of the party counts"), Stamina({Dull, Wise}), 80);
	// GPA-spells-14: a fallen hero's knowledge counts (the original's roster includes the dead).
	Wise->Kill();
	if (!TestFalse(TEXT("the wise hero has fallen"), Wise->IsAlive())) return false;
	TestEqual(TEXT("the fallen best hero still sets the limit (before: only the living counted, 20)"), Stamina({Dull, Wise}), 80);
	TestEqual(TEXT("alone and fallen, the party still has its limit"), Stamina({Wise}), 80);
	return !HasAnyErrors();
}
#endif
