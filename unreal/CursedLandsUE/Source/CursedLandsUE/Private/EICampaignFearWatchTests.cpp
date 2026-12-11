#if WITH_DEV_AUTOMATION_TESTS
// GitHub #253: a fearful watcher (aggression 3, Fear(1), the zone1 pigs' WatchFearful) keeps fleeing from a party unit
// it has noticed once, also when the unit is behind it. Original 5d2960 takes the nearest party unit of the noticed
// list (5ca5a0 admits party units that are not hostile; 5caa00 keeps them by distance alone) with no new sight test.
// Before: the port asked Sees() every tick, so a hero who walked round behind the pig was never fled from.
// Port audit AUD-ef3b3ab: the noticed list itself admits party units (NPC watchers) and every living unit (party
// watchers); hostility gates only the help call.
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignFearWatchTest, "CursedLands.Campaign.AI.FearWatchBehind",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignFearWatchTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("game instance with open campaign data"), Game && Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated campaign world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Grid = UEIGridNav::Get(World);
	if (!TestTrue(TEXT("mode, map and Grid"), Mode && Map && Grid && Grid->Applies() && UEIHostilitySubsystem::Get(World))) return false;
	Mode->Map = Map;
	Mode->CurrentZone = TEXT("gz1g");
	Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");

	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("flat terrain"), Terrain != nullptr)) return false;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	Map->InitializeQueryFixture(std::move(Terrain), {}, {});
	if (!TestTrue(TEXT("campaign Grid built"), Grid->EnsureReady())) return false;

	const FEIUnitStats Look = Data->UnitStats(TEXT("Human Hero"), true);
	if (!TestTrue(TEXT("stock unit appearance"), Look.bFound && !Look.Figure.IsEmpty())) return false;
	const auto Spec = [&](const TCHAR* Name, FVector Position, int32 Side)
	{
		FEIUnitSpawn S;
		S.Name = Name;
		S.Prototype = TEXT("Human Hero");
		S.Template = Look.Figure;
		S.Complexion = Look.Complexion;
		S.Location = Position;
		S.Side = Side;
		return S;
	};
	// The watcher faces -X (yaw 180), the hero 3.5 m in front of it; side 5 is neutral to the party's side 0.
	auto WatchSpec = Spec(TEXT("fearful watcher"), FVector(2600, -2500, 0), 5);
	WatchSpec.Nid = 7031;
	WatchSpec.LogicModel = 1;
	WatchSpec.Aggression = 3;
	WatchSpec.Yaw = 180.0f;
	Map->UnitSpawns = {WatchSpec};
	AEIUnit* Watcher = Mode->SpawnUnit(WatchSpec, false);
	AEIUnit* Hero = Mode->SpawnUnit(Spec(TEXT("Zak"), FVector(2250, -2500, 0), 0), true);
	if (!TestTrue(TEXT("watcher and hero"), Watcher && Hero)) return false;
	Mode->Units.AddUnique(Watcher);
	Mode->Party.Add(Hero);
	Hero->bAggressive = false;
	Watcher->HoldActionAtMost(0.0f);
	AEIUnitAI* AI = Cast<AEIUnitAI>(Watcher->GetController());
	if (!TestTrue(TEXT("a Fear(1) watcher that is not hostile to the hero"), AI && AI->FearFlag() == 1 && !AI->IsHostile(Hero))) return false;
	AI->Fear.r = 13.0f;

	UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(World);
	const int32 HelpBefore = Net->HelpCalls;

	// It sees the hero in front of it: he joins its noticed list (5ca5a0 admits party units that are not hostile),
	// with no call for help, since he is no enemy (Port audit AUD-ef3b3ab; before, only hostiles were discovered).
	TestTrue(TEXT("sees the hero in front"), AI->Sees(Hero));
	AI->NoticeCandidatesDue = -1.0;
	AI->NoticedTick();
	TestTrue(TEXT("the neutral watcher notices the hero in front"), AI->HasNoticed(Hero));
	TestEqual(TEXT("noticing a hero who is no enemy calls nobody for help"), Net->HelpCalls, HelpBefore);
	TestFalse(TEXT("and he is no noticed enemy"), AI->HasNoticedHostile());

	// player_perceive: a party unit discovers every living unit it senses, the neutral watcher too.
	AEIUnitAI* HeroAI = Cast<AEIUnitAI>(Hero->GetController());
	if (TestTrue(TEXT("the hero's own AI"), HeroAI != nullptr))
	{
		TestTrue(TEXT("the hero senses the watcher"), HeroAI->Sees(Watcher));
		HeroAI->NoticeCandidatesDue = -1.0;
		HeroAI->NoticedTick();
		TestTrue(TEXT("the hero notices the neutral watcher"), HeroAI->HasNoticed(Watcher));
	}

	// The hero walks round behind it: no longer seen, still noticed (distance alone), and it flees.
	Hero->SetActorLocation(FVector(2950, -2500, Hero->GetActorLocation().Z));
	TestFalse(TEXT("the hero behind is not seen"), AI->Sees(Hero));
	AI->NoticedTick();
	TestTrue(TEXT("the hero behind is still noticed"), AI->HasNoticed(Hero));
	TestTrue(TEXT("the watcher flees from the hero behind it"), AI->FearLogic() && AI->IsFleeing());

	// At 12.4 m a 12 m life sense cannot discover the hero. Its 5% retention margin can keep it.
	{
		TGuardValue<float> ShortSight(AI->SightCm, 100.0f);
		TGuardValue<float> ObserverSight(Watcher->Stats.Sight, 100.0f);
		TGuardValue<float> BaseSense(Watcher->Stats.LifeSense, 10.0f);
		TGuardValue<float> Detect(Hero->Stats.LifeDetect, 1.0f);
		std::string Name;
		ei::spells::Buff Buff;
		if (!TestTrue(TEXT("detect life spell"), ei::spells::buffOf("detect_life", 2.0f, 10, false, Name, Buff))) return false;
		Watcher->AddBuff(Name, Buff);
		Hero->SetActorLocation(Watcher->GetActorLocation() + FVector(1240, 0, 0));
		TestEqual(TEXT("the watcher's active life sense"), Watcher->LifeSense(), 12.0f);
		// PAR-d4b9c4d: the party's engage check measures the watcher by the same buffed senses (before: its base 10 m).
		TestEqual(TEXT("the watcher's senses reach its buffed life sense"), AEIUnitAI::SensesCm(*Watcher), 1200.0f);
		TestFalse(TEXT("life sense cannot rediscover the hero at this distance"), AI->SensesNow(Hero));
		AI->NoticedTick();
		TestTrue(TEXT("a buffed watcher retains the previously noticed hero"), AI->HasNoticed(Hero));
		Hero->Stats.LifeDetect = 0.5f;
		AI->NoticedTick();
		TestFalse(TEXT("a less detectable hero falls outside the same watcher's reach"), AI->HasNoticed(Hero));
	}

	// Far away (beyond the notice reach and the life sense) the hero is dropped.
	Hero->SetActorLocation(FVector(2600 + 9000, -2500, Hero->GetActorLocation().Z));
	AI->NoticedTick();
	TestFalse(TEXT("a hero far away is no longer noticed"), AI->HasNoticed(Hero));

	// Control: a hostile NPC that discovers the hero still calls for help, once.
	Hero->SetActorLocation(FVector(2250, -2500, Hero->GetActorLocation().Z));
	Map->SetRelation(6, 0, 2);
	Map->SetRelation(0, 6, 2);
	auto EnemySpec = Spec(TEXT("hostile watcher"), FVector(1900, -2500, 0), 6);
	EnemySpec.Nid = 7032;
	EnemySpec.Yaw = 0.0f;
	Map->UnitSpawns.Add(EnemySpec);
	AEIUnit* Enemy = Mode->SpawnUnit(EnemySpec, false);
	if (!TestTrue(TEXT("hostile watcher"), Enemy != nullptr)) return false;
	Mode->Units.AddUnique(Enemy);
	AEIUnitAI* EnemyAI = Cast<AEIUnitAI>(Enemy->GetController());
	if (!TestTrue(TEXT("a hostile watcher"), EnemyAI && EnemyAI->IsHostile(Hero))) return false;
	Enemy->HoldActionAtMost(0.0f);
	TestTrue(TEXT("the hostile watcher sees the hero"), EnemyAI->Sees(Hero));
	const int32 HelpBeforeEnemy = Net->HelpCalls;
	EnemyAI->NoticeCandidatesDue = -1.0;
	EnemyAI->NoticedTick();
	TestTrue(TEXT("the hostile watcher notices the hero"), EnemyAI->HasNoticed(Hero) && EnemyAI->HasNoticedHostile());
	TestEqual(TEXT("and calls for help once"), Net->HelpCalls, HelpBeforeEnemy + 1);
	EnemyAI->NoticedTick();
	TestEqual(TEXT("not again for a unit it already knows"), Net->HelpCalls, HelpBeforeEnemy + 1);
	return true;
}
#endif
