#if WITH_DEV_AUTOMATION_TESTS
// AUD-17e9a12: a blow that broke several armour pieces refreshed the equipment, and rebuilt the figure, once per broken
// piece (WearItem -> RefreshEquipment for each). The blow now refreshes once after its last piece; every piece still
// breaks, goes to the bag and is counted in order.
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArmorBreakRefreshTest, "CursedLands.Campaign.Combat.BrokenArmourRebuildsOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArmorBreakRefreshTest::RunTest(const FString& Parameters)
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
	World->SetGameMode(FURL(nullptr, TEXT("/Temp/EIArmourBreak?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute));

	const ei::Database& Db = *Data->Game().db;
	const TArray<FString> Pieces = {TEXT("uniquegipathadagan plate.steel|healing{it}"), TEXT("uniquegipathadagan helm.iron|prot_fire{it}")};
	TArray<float> Max;
	for (const FString& Piece : Pieces) Max.Add(ei::play::itemMaxDurability(Db, TCHAR_TO_UTF8(*Piece)));
	if (!TestTrue(TEXT("two stock armour pieces that can break"), Max[0] > 0.0f && Max[1] > 0.0f)) return false;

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
	Hero->ArmorWear = {Max[0] - 0.5f, Max[1] - 0.5f};  // both a step from breaking
	if (!TestFalse(TEXT("an ordinary, vulnerable hero"), Hero->Invulnerable())) return false;

	const int32 Rebuilds = Hero->FigureRebuilds, Broken = Hero->ItemsBroken;
	ei::play::Wear Blow;
	Blow.armors = {{0, 5.0f}, {1, 5.0f}};
	Hero->WearArmor(Blow);
	TestEqual(TEXT("both pieces broke"), Hero->ItemsBroken - Broken, 2);
	TestEqual(TEXT("and left the body"), Hero->Armors.Num(), 0);
	TestEqual(TEXT("their wear rows went with them"), Hero->ArmorWear.Num(), 0);
	// Before: 2, one rebuild for each broken piece.
	TestEqual(TEXT("the figure is rebuilt once for the blow"), Hero->FigureRebuilds - Rebuilds, 1);

	// A blow that breaks nothing rebuilds nothing.
	Hero->Armors = Pieces;
	Hero->ArmorWear = {0.0f, 0.0f};
	const int32 Before = Hero->FigureRebuilds;
	Blow.armors = {{0, 0.1f}, {1, 0.1f}};
	Hero->WearArmor(Blow);
	TestEqual(TEXT("worn but whole: no rebuild"), Hero->FigureRebuilds - Before, 0);
	return !HasAnyErrors();
}
#endif
