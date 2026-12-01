#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-2fc85fc: a successful taming stops the animal's action, but the stop kept a swing already committed
// in a detached timer, and its impact checked only life and reach: a fresh pet struck its tamer. The original tame
// handler (0x551ae0) clears the active command and target, and the impact dispatch reads that command.
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITameBlowTest, "CursedLands.Campaign.Combat.TameDropsBlow",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITameBlowTest::RunTest(const FString& Parameters)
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
	const auto Spec = [&](const TCHAR* Name, FVector At, int32 Side)
	{
		FEIUnitSpawn S;
		S.Name = Name;
		S.Prototype = TEXT("Human Hero");
		S.Template = Look.Figure;
		S.Complexion = Look.Complexion;
		S.Location = At;
		S.Side = Side;
		return S;
	};
	UEISpellSubsystem* Spells = World->GetSubsystem<UEISpellSubsystem>();
	AEIUnit* Hero = Mode->SpawnUnit(Spec(TEXT("Zak"), FVector(2000, -2500, 0), 0), true);
	if (!TestTrue(TEXT("hero and spells"), Hero && Spells)) return false;
	Mode->Party.Add(Hero);
	Hero->Stats.MaxHP = Hero->HP = 500.0f;
	// An animal whose swing at the hero is committed, its impact 0.1 s away; the outcome already rolled to land.
	const auto Swinging = [&](float Y) -> AEIUnitAI*
	{
		AEIUnit* Animal = Mode->SpawnUnit(Spec(TEXT("animal"), FVector(2100, Y, 0), 6), false);
		AEIUnitAI* AI = Animal ? Cast<AEIUnitAI>(Animal->GetController()) : nullptr;
		if (!AI) return nullptr;
		Mode->Units.AddUnique(Animal);
		Animal->Stats.TameSkills = 0.0f;
		Animal->TameStage = 2;
		AI->bBlowCommitted = true;
		AI->ImpactIn = 0.1f;
		AI->BlowTarget = Hero;
		AI->BlowReach2 = -1.0f;
		AI->bBlowLands = true;
		AI->BlowAim = -1;
		AI->BlowDamage = {};
		AI->BlowDamage.Raw = 30.0f;
		AI->BlowDamage.Types[0] = 1.0f;
		return AI;
	};
	const auto Run = [&](AEIUnitAI* AI)
	{
		for (int32 I = 0; I < 6; ++I) static_cast<AActor*>(AI)->Tick(ei::play::LogicTick);
	};

	// Control: a plain stop keeps the swing (the blow belongs to the swing, not the order) and it lands.
	AEIUnitAI* Stopped = Swinging(-2500);
	if (!TestNotNull(TEXT("control animal"), Stopped)) return false;
	const float Before = Hero->HP;
	const int32 HitsBefore = Stopped->Hits;
	Stopped->ScriptStop();
	Run(Stopped);
	TestTrue(TEXT("control: a stopped swing still lands"), Stopped->Hits == HitsBefore + 1 && Hero->HP < Before);
	Mode->RemoveUnit(Stopped->Unit());

	// Tamed before its impact: the swing lands on nobody.
	AEIUnitAI* Tamed = Swinging(-2500);
	if (!TestNotNull(TEXT("tamed animal"), Tamed)) return false;
	const float HeroHP = Hero->HP;
	const int32 TamedHits = Tamed->Hits;
	if (!TestTrue(TEXT("the hero tames it"), Spells->Tame(Hero, Tamed->Unit(), 25.5f) && Tamed->Unit()->bPet)) return false;
	Run(Tamed);
	TestEqual(TEXT("the fresh pet does not strike its tamer"), Tamed->Hits, TamedHits);
	TestEqual(TEXT("the tamer keeps its health"), Hero->HP, HeroHP);
	TestEqual(TEXT("the swing was dropped"), Tamed->BlowsDropped, 1);
	return true;
}
#endif
