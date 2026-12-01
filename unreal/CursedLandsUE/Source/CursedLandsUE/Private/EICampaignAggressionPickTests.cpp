#if WITH_DEV_AUTOMATION_TESTS
// CL-153: an aggressive hero attacks an NPC by itself only while that NPC's own Aggression has picked one of the
// hero's allies (game.exe 0x5d4170 over 0x5cb480: the NPC's alert byte, and its Aggression's chosen target, 0x5d5f20,
// of a side the hero counts as an ally). The pick is always a unit the NPC hates (0x5cb260 -> 0x530150). At gz1h the
// script orders Attack(Horror, Kir) while side 6 is neutral to the players and the Horror fights the Portal guards:
// the original's Horror picks a guard, so idle aggressive heroes leave it alone. The port read the script's target
// and sent the heroes at it.
#include "EIFormats_arena_terrain.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignAggressionPickTest, "CursedLands.Campaign.AI.AggressionPick",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignAggressionPickTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	// The map's side relations (its .mob diplomacy), on a flat fixture.
	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map"), Map)) return false;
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
	Map->InitializeQueryFixture(std::move(Terrain), {}, {});
	// gz1h after VCheck#1#1: the players hate side 6 (SetDiplomacy(0, 6, -1)), side 6 does not hate them
	// (SetDiplomacy(6, 0, 0)), and the Portal guards (side 1) and side 6 are enemies; the players and side 1 too.
	Map->SetRelation(0, 6, 2);
	Map->SetRelation(6, 0, 1);
	Map->SetRelation(6, 1, 2);
	Map->SetRelation(1, 6, 2);
	Map->SetRelation(0, 1, 2);
	Map->SetRelation(1, 0, 2);
	AEIUnit* Horror = World->SpawnActor<AEIUnit>();
	AEIUnit* Guard = World->SpawnActor<AEIUnit>();
	AEIUnit* Hero = World->SpawnActor<AEIUnit>();
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	AEIUnitAI* GuardAI = World->SpawnActor<AEIUnitAI>();
	AEIUnitAI* HeroAI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("horror, guard and hero"), Horror && Guard && Hero && AI && GuardAI && HeroAI)) return false;
	AI->Possess(Horror);
	GuardAI->Possess(Guard);
	HeroAI->Possess(Hero);
	Horror->SetSide(6);
	Guard->SetSide(1);
	Hero->SetSide(0);
	Hero->bPlayerUnit = true;
	Hero->bAggressive = true;
	Horror->HP = Guard->HP = Hero->HP = 50.0f;
	Horror->Stats.MaxHP = Guard->Stats.MaxHP = Hero->Stats.MaxHP = 50.0f;
	Horror->SetActorLocation(FVector(2600, -2500, 100));
	Guard->SetActorLocation(FVector(2750, -2500, 100));
	Hero->SetActorLocation(FVector(1800, -2500, 100));
	// The Horror as zone1evil.mob places it: an Aggression motivation (logic model 3, aggression 0).
	AI->Mots.fight = true;
	AI->Mots.revenge = false;
	if (!TestTrue(TEXT("all alive"), Horror->IsAlive() && Guard->IsAlive() && Hero->IsAlive())) return false;
	if (!TestTrue(TEXT("it hates the guard, not the hero; the hero hates it"),
		AI->IsHostile(Guard) && !AI->IsHostile(Hero) && HeroAI->IsHostile(Horror))) return false;

	// It notices both, and fights the hero on the script's order (Attack(666666, GetUnitOfPlayer(0, 0))).
	AI->Noticed.Reset();
	AI->Noticed.Add(Guard);
	AI->Noticed.Add(Hero);
	AI->State = AEIUnitAI::EState::Fighting;
	AI->Target = Hero;
	TestTrue(TEXT("it is alert: it notices a unit it hates"), AI->HasNoticedHostile());
	TestTrue(TEXT("its Aggression's pick is the guard"), AI->NearestNoticedHostile() == Guard);
	TestFalse(TEXT("a script's target it does not hate does not make it the hero's candidate"), HeroAI->InAggression(Horror));
	// Its Aggression takes the guard: still no candidate (the guard is no ally of the hero).
	AI->Target = Guard;
	TestFalse(TEXT("fighting the guard it is no candidate"), HeroAI->InAggression(Horror));
	// Once it hates the players (VCheck#1#8aa's SetDiplomacy(6, 0, -1), or a party blow), its attack on the hero counts.
	Map->SetRelation(6, 0, 2);
	AI->Target = Hero;
	TestTrue(TEXT("now it hates the hero"), AI->IsHostile(Hero));
	TestTrue(TEXT("its own attack on the hero makes it the hero's candidate"), HeroAI->InAggression(Horror));
	// No alert, no candidate (the original's conditions are joined).
	AI->Noticed.Reset();
	AI->State = AEIUnitAI::EState::Idle;
	AI->Target.Reset();
	TestFalse(TEXT("an NPC that notices nobody it hates is no candidate"), HeroAI->InAggression(Horror));
	return true;
}
#endif
