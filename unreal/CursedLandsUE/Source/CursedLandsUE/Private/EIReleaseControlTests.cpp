#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-59d327e: the original's RemoveUnitFromControl (game.exe 0x4b6760 case 0x84) clears the owner of a
// unit a script took under control. The port ignored the call, so the NPC stayed in the player's units and was saved
// with the zone as controlled.
#include "EISaveGame.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIReleaseControlTest, "CursedLands.Campaign.Quest.RemoveUnitFromControl",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIReleaseControlTest::RunTest(const FString& Parameters)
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
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Map->InitializeQueryFixture(std::move(Terrain), Mob, {});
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
	AEIUnit* Hero = Mode->SpawnUnit(Spec(TEXT("Zak"), FVector(2000, -2500, 0), 0), true);
	AEIUnit* Npc = Mode->SpawnUnit(Spec(TEXT("guide"), FVector(2300, -2500, 0), 3), false);
	if (!TestTrue(TEXT("hero and an NPC"), Hero && Npc)) return false;
	Mode->Party.Add(Hero);
	Mode->Units.AddUnique(Npc);
	Npc->MobName = TEXT("guide");
	Hero->MobName = TEXT("Zak");
	Npc->ScriptId = 7001;  // the ids a .mob gives its units
	Hero->ScriptId = 7002;
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
	if (!TestTrue(TEXT("script started"), Script && Script->Start(Map, {Npc, Hero}, {Hero}))) return false;
	const auto Run = [&](const TCHAR* Statements)
	{
		FString Errors;
		const bool bRan = Script->RunSnippet(Statements, &Errors);
		TestTrue(FString::Printf(TEXT("%s runs (%s)"), Statements, *Errors), bRan);
		for (int32 I = 0; I < 3; ++I) Script->Tick(0.055f);
	};
	// AUD-68f4906: a player the campaign does not have takes nothing (before: the host's controller took it).
	Run(TEXT("AddUnitUnderControl(5, GetObject(7001))"));
	if (!TestFalse(TEXT("a missing player takes no unit"), Npc->bScriptControlled || Npc->bPlayerUnit)) return false;
	TestEqual(TEXT("and nothing is under control"), Script->NumControlled(), 0);
	Run(TEXT("AddUnitUnderControl(0, GetObject(7001))"));
	if (!TestTrue(TEXT("the script takes the NPC under control"), Npc->bScriptControlled && Npc->bPlayerUnit)) return false;
	const int32 Taken = Script->NumControlled();
	TestEqual(TEXT("one unit under control"), Taken, 1);

	Run(TEXT("RemoveUnitFromControl(GetObject(7001))"));
	TestFalse(TEXT("the control ends (before: the call was ignored)"), Npc->bScriptControlled);
	TestFalse(TEXT("the NPC is no longer one of the player's units"), Npc->bPlayerUnit);
	TestEqual(TEXT("the script's controlled list lets it go"), Script->NumControlled(), Taken - 1);
	FEISavedUnit Saved;
	Npc->SaveState(Saved);
	TestFalse(TEXT("the zone saves it as not controlled"), Saved.bControlled);

	// The release names a unit nobody controls: nothing changes (0x5300d0 with the owner it has).
	Run(TEXT("RemoveUnitFromControl(GetObject(7002))"));
	TestTrue(TEXT("a party hero is not released"), Hero->bPlayerUnit && Mode->Party.Contains(Hero));
	// And it can be taken again afterwards.
	Run(TEXT("AddUnitUnderControl(0, GetObject(7001))"));
	TestTrue(TEXT("taken under control again"), Npc->bScriptControlled && Script->NumControlled() == Taken);
	return true;
}
#endif
