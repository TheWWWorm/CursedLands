#if WITH_DEV_AUTOMATION_TESTS
// AUD-6cf7b87: a successful Repair All wrote the wear and the purse, then refreshed the equipment the way a change of
// gear does, which built the hero's whole figure again (a new rig, the old parts destroyed) although the same pieces
// were worn. The figure has no wear in it: the repair now refreshes the stats and keeps the figure. A change of gear
// still rebuilds it.
#include "EICamp.h"
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampRepairKeepsFigureTest, "CursedLands.Campaign.Camp.RepairAllKeepsTheFigure",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampRepairKeepsFigureTest::RunTest(const FString& Parameters)
{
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
	World->SetGameMode(FURL(nullptr, TEXT("/Temp/EIRepairFigure?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute));
	AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>();
	if (!TestNotNull(TEXT("a play state"), GS)) return false;
	World->SetGameState(GS);
	UEICampSubsystem* Camp = UEICampSubsystem::Get(World);
	if (!TestNotNull(TEXT("the camp"), Camp)) return false;

	const ei::Database& Db = *Data->Game().db;
	const TArray<FString> Pieces = {TEXT("uniquegipathadagan plate.steel|healing{it}"), TEXT("uniquegipathadagan helm.iron|prot_fire{it}")};
	TArray<float> Max;
	for (const FString& Piece : Pieces) Max.Add(ei::play::itemMaxDurability(Db, TCHAR_TO_UTF8(*Piece)));
	if (!TestTrue(TEXT("two stock armour pieces with durability"), Max[0] > 0.0f && Max[1] > 0.0f)) return false;

	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	const auto Stats = Data->UnitStats(Row.Prototype);
	Row.Template = Stats.Figure;
	Row.Complexion = Stats.Complexion;
	Row.Texture = TEXT("default0");
	Row.bHasArmors = true;
	Row.Armors = Pieces;
	auto* Hero = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
	if (!TestTrue(TEXT("a figured hero"), Hero && Hero->Figure)) return false;
	Hero->Armors = Pieces;
	Hero->ArmorWear = {Max[0] * 0.5f, Max[1] * 0.5f};  // half worn, whole
	Hero->RefreshEquipment();  // the figure shows the hero's own pieces, as in play
	Camp->StandInHero = Hero;
	Camp->ShopId = 3;  // a trader's record (CampQuote, shop_tests)
	GS->Shops.FindOrAdd(3);
	GS->Money = 100000000;

	const TArray<FString> Worn = Camp->WornItems();
	AddInfo(FString::Printf(TEXT("worn: %s"), *FString::Join(Worn, TEXT(", "))));
	if (!TestEqual(TEXT("both pieces are offered for repair"), Worn.Num(), 2)) return false;
	const int32 Rebuilds = Hero->FigureRebuilds;
	const int64 Money = GS->Money;
	if (!TestTrue(TEXT("the repair is settled"), Camp->RepairAll(&Worn))) return false;
	TestTrue(TEXT("it was paid for"), GS->Money < Money);
	TestTrue(TEXT("and the wear is gone"), Hero->ArmorWear.Num() == 2 && Hero->ArmorWear[0] == 0.0f && Hero->ArmorWear[1] == 0.0f);
	TestTrue(TEXT("the same pieces are worn"), Hero->Armors == Pieces);
	// Before: 1, a whole new figure for the same pieces.
	TestEqual(TEXT("the figure is kept"), Hero->FigureRebuilds - Rebuilds, 0);

	// A change of gear still dresses the figure again.
	Hero->Armors = {Pieces[0]};
	Hero->ArmorWear = {0.0f};
	const int32 Before = Hero->FigureRebuilds;
	Hero->RefreshEquipment();
	TestEqual(TEXT("a removed piece rebuilds the figure"), Hero->FigureRebuilds - Before, 1);

	// AUD-661b457: wear that rounds to none is not offered, so it does not make the settlement refuse the rest.
	Hero->Armors = Pieces;
	Hero->ArmorWear = {Max[0] * 0.5f, 0.0004f};
	Hero->RefreshEquipment();
	const TArray<FString> Offered = Camp->WornItems();
	TestEqual(TEXT("only the really worn piece is offered (before: both)"), Offered.Num(), 1);
	const int64 Purse = GS->Money;
	TestTrue(TEXT("and Repair All settles (before: refused)"), Camp->RepairAll(&Offered));
	TestTrue(TEXT("for money"), GS->Money < Purse);
	TestTrue(TEXT("and mends it"), Hero->ArmorWear.Num() == 2 && Hero->ArmorWear[0] == 0.0f);
	// AUD-db6056b: a guest's Repair All names the worn list its quote priced; the host settles only that list and
	// refuses when its own differs (before: it repaired and charged whatever the hero wore at that moment).
	Hero->Armors = Pieces;
	Hero->ArmorWear = {Max[0] * 0.5f, Max[1] * 0.5f};
	Hero->RefreshEquipment();
	const TArray<FString> Quote = Camp->WornItems();  // the previous RepairAll left the camp's character cache stale, so this reads the hero anew
	if (!TestEqual(TEXT("the quote prices both pieces"), Quote.Num(), 2)) return false;
	Hero->ArmorWear = {Max[0] * 0.5f, Max[1] * 0.25f};  // the helm is mended in part between the quote and the deal
	const int32 RefusedBefore = Camp->RepairsRefused, RepairsBefore = Camp->Repairs;
	const int64 QuotePurse = GS->Money;
	TestFalse(TEXT("a changed worn list is refused (before: the live list was repaired and charged)"), Camp->RepairAll(&Quote));
	TestEqual(TEXT("one refusal is counted"), Camp->RepairsRefused, RefusedBefore + 1);
	TestEqual(TEXT("nothing was charged"), int64(GS->Money), QuotePurse);
	TestTrue(TEXT("no wear was changed"), Hero->ArmorWear.Num() == 2 && Hero->ArmorWear[0] == Max[0] * 0.5f && Hero->ArmorWear[1] == Max[1] * 0.25f);
	const TArray<FString> Live = Camp->WornItems();
	TestTrue(TEXT("the list as it now stands is settled"), Camp->RepairAll(&Live));
	TestEqual(TEXT("and counted"), Camp->Repairs, RepairsBefore + 1);
	TestTrue(TEXT("for money"), GS->Money < QuotePurse);
	return !HasAnyErrors();
}
#endif
