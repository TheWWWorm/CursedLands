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
	bool Begin(FAutomationTestBase& Test)
	{
		UGameInstance* GI = nullptr;
		if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) { GI = Open->GetGameInstance(); break; }
		if (!Test.TestNotNull(TEXT("game instance"), GI)) return false;
		auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
		if (!Test.TestTrue(TEXT("campaign database"), Data && Data->IsOpen() && Data->Game().db)) return false;
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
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

#endif
