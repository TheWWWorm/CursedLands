#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-0682dd4: an arrival's pet took an entrance slot that only sampled the terrain height, and the party's
// settle pass (_deploy_parties' nearest_walkable for each unit) walked the party alone, so a pet could stand off the
// walkable ground. SettleParty now moves the deployed pets as it moves the party.
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPetSettleTest, "CursedLands.Campaign.Travel.PetSettle",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPetSettleTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db)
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
	if (!TestTrue(TEXT("mode, map and Grid"), Mode && Map && Grid)) return false;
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
	const auto Spec = [&](const TCHAR* Name, FVector At)
	{
		FEIUnitSpawn S;
		S.Name = Name;
		S.Prototype = TEXT("Human Hero");
		S.Template = Look.Figure;
		S.Complexion = Look.Complexion;
		S.Location = At;
		S.Side = 0;
		return S;
	};
	// Both stand just past the map's west edge, off the walkable ground: the hero as a party member, the other as
	// a deployed pet (not in Party).
	AEIUnit* Hero = Mode->SpawnUnit(Spec(TEXT("Zak"), FVector(-150, -2500, 0)), true);
	AEIUnit* Pet = Mode->SpawnUnit(Spec(TEXT("pet"), FVector(-150, -2800, 0)), false);
	if (!TestTrue(TEXT("hero and pet"), Hero && Pet)) return false;
	Mode->Party.Add(Hero);
	Mode->Units.AddUnique(Pet);
	Pet->bPet = true;
	Pet->SpawnIndex = -1;
	const FVector HeroFrom = Hero->GetActorLocation(), PetFrom = Pet->GetActorLocation();
	Mode->SettleParty(nullptr);
	AddInfo(FString::Printf(TEXT("hero %s -> %s; pet %s -> %s; settled %d"), *HeroFrom.ToString(), *Hero->GetActorLocation().ToString(),
		*PetFrom.ToString(), *Pet->GetActorLocation().ToString(), Mode->PartySettled));
	if (!TestTrue(TEXT("the party member is moved onto walkable ground (control)"), Hero->GetActorLocation().X > 0.0)) return false;
	TestTrue(TEXT("the deployed pet is moved onto walkable ground too"), Pet->GetActorLocation().X > 0.0);
	TestEqual(TEXT("both settled"), Mode->PartySettled, 2);
	return true;
}
#endif
