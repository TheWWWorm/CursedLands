#if WITH_DEV_AUTOMATION_TESTS
// GitHub #261: an enemy that has noticed the hero keeps him at any distance in its zone (5caa00), but the party's
// leaving removes its units from that world and every object forgets them (552670, 5d58d0, 5cc020): entered again,
// the zone's enemies have no noticed party unit and no attack on one. Before: the stored zone's noticed list and attack
// target, kept by party index, were given to the arriving party, so the enemies chased the hero from any entrance.
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignZoneReturnForgetsPartyTest, "CursedLands.Campaign.Travel.ReturnForgetsParty",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignZoneReturnForgetsPartyTest::RunTest(const FString& Parameters)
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
	auto EnemySpec = Spec(TEXT("enemy"), FVector(2600, -2500, 0), 2);
	EnemySpec.Nid = 7041;
	EnemySpec.LogicModel = 1;
	EnemySpec.Aggression = 1;
	Map->UnitSpawns = {EnemySpec};
	AEIUnit* Enemy = Mode->SpawnUnit(EnemySpec, false);
	AEIUnit* Hero = Mode->SpawnUnit(Spec(TEXT("Zak"), FVector(2000, -2500, 0), 0), true);
	if (!TestTrue(TEXT("enemy and hero"), Enemy && Hero)) return false;
	Enemy->SpawnIndex = 0;
	Mode->Units = {Enemy};
	Mode->Party = {Hero};
	auto* Hostility = UEIHostilitySubsystem::Get(World);
	const auto MakeHostile = [&](AEIUnit* Unit)
	{
		Hostility->Register(Unit);
		Hostility->RestoreMask(Unit, {Hero->Side});
	};
	MakeHostile(Enemy);
	AEIUnitAI* AI = Cast<AEIUnitAI>(Enemy->GetController());
	if (!TestTrue(TEXT("an enemy hostile to the hero"), AI && AI->IsHostile(Hero))) return false;
	AI->RestoreNoticed(Hero);
	AI->OrderAttack(Hero, -1, false);
	if (!TestTrue(TEXT("the enemy has noticed and attacks the hero"), AI->HasNoticed(Hero) && AI->CurrentTarget() == Hero)) return false;

	// The zone as it is stored when the party leaves (and as a save of it is written).
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->Zone = Mode->CurrentZone;
	Enemy->SaveState(Save->Units.AddDefaulted_GetRef());
	TestTrue(TEXT("the record keeps the hero by party index"),
		Save->Units[0].NoticedParty.Contains(0) && Save->Units[0].AttackParty == 0);
	Mode->Units.Reset();
	Enemy->Destroy();

	for (const bool bArrival : {true, false})
	{
		const FString Label = bArrival ? TEXT("entered again") : TEXT("reloaded in the zone");
		AEIUnit* Restored = Mode->SpawnUnit(EnemySpec, false);
		AEIUnitAI* RestoredAI = Restored ? Cast<AEIUnitAI>(Restored->GetController()) : nullptr;
		if (!TestTrue(Label + TEXT(": restored enemy"), Restored && RestoredAI)) return false;
		ON_SCOPE_EXIT { Mode->Units.Reset(); Restored->Destroy(); };
		MakeHostile(Restored);
		Restored->SpawnIndex = 0;
		Mode->Units = {Restored};
		Mode->bArrival = bArrival;
		// The hero is the party's row 0, as the load's SortPartyLike maps it (PAR-8ed5a32: references go by saved row).
		Mode->RestoreSavedActions(*Save, {0}, {}, false);
		// Before: entered again, the enemy knew the arriving hero and attacked him.
		TestEqual(Label + TEXT(": the hero is noticed"), RestoredAI->HasNoticed(Hero), !bArrival);
		TestEqual(Label + TEXT(": the hero is attacked"), RestoredAI->CurrentTarget() == Hero, !bArrival);
	}
	Mode->bArrival = false;
	return true;
}
#endif
