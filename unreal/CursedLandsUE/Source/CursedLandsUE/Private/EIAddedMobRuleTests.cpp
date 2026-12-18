#if WITH_DEV_AUTOMATION_TESTS
// Map files that join a running zone (the original's AddMob): what is taken from them, and what a load does with it;
// also what a co-op village lists of the running campaign. The files are made here and mounted
// as a mod's loose map files are.
#include "EICoopSessionIdentity.h"
#include "EIFormats.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EISideQuests.h"
#include "EITraps.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <memory>
#include <string>

namespace EIAddedMobFixture
{
void Put32(ei::Bytes& Out, uint32 Value) { for (int32 K = 0; K < 4; ++K) Out.push_back(uint8(Value >> (8 * K))); }
// A .mob record: its id, its length with this header, its body.
ei::Bytes Record(uint32 Id, const ei::Bytes& Body)
{
	ei::Bytes Out;
	Put32(Out, Id);
	Put32(Out, uint32(Body.size() + 8));
	Out.insert(Out.end(), Body.begin(), Body.end());
	return Out;
}
void Append(ei::Bytes& Out, const ei::Bytes& More) { Out.insert(Out.end(), More.begin(), More.end()); }

// A magic trap without a model, at 20 m, 20 m.
ei::Bytes Trap(uint32 Nid)
{
	ei::Bytes Id, At, Body;
	Put32(Id, Nid);
	for (const float Value : {20.0f, 20.0f, 0.0f})
	{
		uint32 Bits;
		std::memcpy(&Bits, &Value, 4);
		Put32(At, Bits);
	}
	Append(Body, Record(0xB002, Id));
	Append(Body, Record(0xB009, At));
	return Record(0xBBAB0000, Body);
}

// A map file of these objects and this script.
ei::Bytes Mob(const std::vector<ei::Bytes>& Objects, const std::string& Script)
{
	ei::Bytes Section, Out;
	for (const ei::Bytes& Object : Objects) Append(Section, Object);
	Append(Out, Record(0xB000, Section));
	if (!Script.empty()) Append(Out, Record(0xACCEECCA, ei::Bytes(Script.begin(), Script.end())));
	return Out;
}

using FLoose = std::map<std::string, std::string>;
// Writes a map file and mounts it under its name in maps/.
bool Mount(FLoose& Files, const char* Name, const ei::Bytes& Bytes, TArray<FString>& Written)
{
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / FString::Printf(TEXT("EIAddedMob%d.mob"), Written.Num()));
	Written.Add(File);
	Files[std::string("maps/") + Name] = TCHAR_TO_UTF8(*File);
	return FFileHelper::SaveArrayToFile(TArray<uint8>(Bytes.data(), int32(Bytes.size())), *File);
}

UEIGameDataSubsystem* OpenData(UGameInstance*& Game)
{
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->CampaignId() == TEXT("cursed_lands"))
			{
				Game = Context.World()->GetGameInstance();
				return Open;
			}
	return nullptr;
}

// A zone on flat ground with a level script and one unit, number 500, and the map files to add to it.
struct FZone
{
	UWorld* World = nullptr;
	AEIPlayGameMode* Mode = nullptr;
	AEIMapActor* Map = nullptr;
	AEIUnit* Unit = nullptr;
	UEIScriptSubsystem* Script = nullptr;
	UEITrapSubsystem* Traps = nullptr;
	TArray<FString> Written;

	~FZone()
	{
		if (World)
		{
			World->EndPlay(EEndPlayReason::Quit);
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		}
		for (const FString& File : Written) IFileManager::Get().Delete(*File, false, true, true);
	}

	bool Open(const char* Name, const ei::Bytes& Added)
	{
		UGameInstance* Game = nullptr;
		if (!OpenData(Game)) return false;
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
		World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!World) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(Game);
		const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
		if (!World->SetGameMode(URL)) return false;
		World->InitializeActorsForPlay(URL);
		Mode = World->GetAuthGameMode<AEIPlayGameMode>();
		Map = World->SpawnActor<AEIMapActor>();
		Script = UEIScriptSubsystem::Get(World);
		Traps = UEITrapSubsystem::Get(World);
		if (!Mode || !Map || !Script || !Traps) return false;
		Mode->CurrentZone = TEXT("gz1g");
		ei::Bytes Header(38, 0);
		const auto Put = [&Header](int32 Offset, uint32 Value) { for (int32 K = 0; K < 4; ++K) Header[size_t(Offset + K)] = uint8(Value >> (8 * K)); };
		Put(0, ei::Terrain::MP_MAGIC);
		Put(8, 2);
		Put(12, 2);
		Put(16, 2);
		Put(20, 256);
		Put(28, 64);
		auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
		if (!Terrain) return false;
		std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
		std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
		ei::Mob Zone;
		Zone.scriptText = R"q(DeclareScript Watch ( u : object )
Script Watch
(
	if ( IsEqual( 1, 2 ) )
	then ( Sleep( 6 ) )
)
WorldScript
(
	Watch( GetObject( 500 ) )
)
)q";
		Map->InitializeQueryFixture(std::move(Terrain), Zone, {});
		Mode->Map = Map;
		FLoose Files;
		if (!Mount(Files, Name, Added, Written)) return false;
		const_cast<ei::GameData*>(Map->OwnedGameDataForTest())->looseOverrides = std::make_shared<const FLoose>(std::move(Files));
		const FTransform At(FVector(1000, -1000, 90));
		Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, Map, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Unit) return false;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(At);
		Unit->SetActorTickEnabled(false);
		Unit->ScriptId = 500;
		FEIUnitSpawn Record;
		Record.Nid = 500;
		Map->UnitSpawns.Add(Record);
		return Script->Start(Map, {Unit}, {});
	}
};
}

// AUD-6bb464f: a magic trap that AddMob brings in without a model is set up, as the zone's own is (0x5927c0's type-7
// branch). Before, every object without a model was dropped, so the trap was not there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAddedMobTrapTest, "CursedLands.Campaign.Script.AddedMobTrapNeedsNoModel",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIAddedMobTrapTest::RunTest(const FString& Parameters)
{
	namespace Fixture = EIAddedMobFixture;
	Fixture::FZone Zone;
	if (!TestTrue(TEXT("a zone and a map file with a trap"), Zone.Open("eicovertrap.mob", Fixture::Mob({Fixture::Trap(777)}, "")))) return false;
	TestEqual(TEXT("no trap yet"), Zone.Traps->Count(), 0);
	if (!TestTrue(TEXT("the file joins the zone"), Zone.Script->AddMob(TEXT("eicovertrap.mob")))) return false;
	TestEqual(TEXT("its trap is set up (before: dropped)"), Zone.Traps->Count(), 1);
	TestTrue(TEXT("and answers the script by its number"), Zone.Traps->SetActive(777, true));
	return !HasAnyErrors();
}

// AUD-a192bc9: an object AddMob brings in under the number of a unit of the zone is left out. Before, it joined, and the
// next load refused the zone, whose units and objects share their numbers.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAddedMobIdTest, "CursedLands.Campaign.Script.AddedMobKeepsTheUnitsNumbers",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIAddedMobIdTest::RunTest(const FString& Parameters)
{
	namespace Fixture = EIAddedMobFixture;
	Fixture::FZone Zone;
	if (!TestTrue(TEXT("a zone with unit 500 and a map file with objects 500 and 501"),
		Zone.Open("eicoverids.mob", Fixture::Mob({Fixture::Trap(500), Fixture::Trap(501)}, "")))) return false;
	if (!TestTrue(TEXT("the file joins the zone"), Zone.Script->AddMob(TEXT("eicoverids.mob")))) return false;
	const auto Holds = [&Zone](uint32 Nid)
	{
		const ei::Mob* Mob = Zone.Map->MobData();
		return Mob && std::any_of(Mob->objects.begin(), Mob->objects.end(), [Nid](const ei::MobObject& O) { return O.nid == Nid; });
	};
	TestTrue(TEXT("the object with its own number joins"), Holds(501) && Zone.Traps->SetActive(501, true));
	TestFalse(TEXT("the one with the unit's does not (before: it did)"), Holds(500));
	TestEqual(TEXT("one trap"), Zone.Traps->Count(), 1);
	// A load starts the script over the zone with the files it was saved with.
	TestTrue(TEXT("the zone loads again (before: refused)"), Zone.Script->Start(Zone.Map, {Zone.Unit}, {}));
	return !HasAnyErrors();
}

// AUD-9bfc337: a script of a map file from a subfolder, renamed because the zone has one of that name, goes on after a
// load. Before, the load gave it another name than the live AddMob had, so the waiting script was dropped.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAddedMobScriptTest, "CursedLands.Campaign.Script.AddedMobScriptResumesAfterLoad",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIAddedMobScriptTest::RunTest(const FString& Parameters)
{
	namespace Fixture = EIAddedMobFixture;
	const std::string Added = R"q(DeclareScript Watch ( u : object )
Script Watch
(
	if ( IsEqual( 1, 1 ) )
	then ( GSSetVar( 0, "t.cover.began", 1 ) Sleep( 20 ) GSSetVar( 0, "t.cover.ended", 1 ) KillScript( ) )
)
WorldScript
(
	Watch( GetObject( 500 ) )
)
)q";
	Fixture::FZone Zone;
	if (!TestTrue(TEXT("a zone and a nested map file whose script has the zone's name"),
		Zone.Open("nested/eicoverscript.mob", Fixture::Mob({Fixture::Trap(501)}, Added)))) return false;
	const auto Var = [&Zone](const TCHAR* Name) { return Zone.Script->Vars().FindRef(Name); };
	Zone.Script->TickAuthority(ei::play::LogicTick);
	if (!TestTrue(TEXT("the file joins the running zone"), Zone.Script->AddMob(TEXT("Nested/EICoverScript.mob")))) return false;
	for (int32 I = 0; I < 100 && Var(TEXT("t.cover.began")) == 0.0f; ++I) Zone.Script->TickAuthority(ei::play::LogicTick);
	Zone.Script->TickAuthority(ei::play::LogicTick);
	if (!TestTrue(TEXT("its script waits"), Var(TEXT("t.cover.began")) == 1.0f && Var(TEXT("t.cover.ended")) == 0.0f)) return false;
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Zone.Script->SaveThreads(*Save);
	const FEIScriptThread* Waiting = Save->ScriptThreads.FindByPredicate([](const FEIScriptThread& T) { return T.bSleeping; });
	if (!TestTrue(TEXT("saved under its new name"), Waiting && Waiting->Name == TEXT("Watch_eicoverscript"))) return false;

	if (!TestTrue(TEXT("the zone loads again"), Zone.Script->Start(Zone.Map, {Zone.Unit}, {}))) return false;
	TestTrue(TEXT("its scripts are put back"), Zone.Script->RestoreThreads(*Save));
	TestEqual(TEXT("none is dropped (before: the waiting one)"), Zone.Script->ThreadsDropped, 0);
	for (int32 I = 0; I < 1000 && Var(TEXT("t.cover.ended")) == 0.0f; ++I) Zone.Script->TickAuthority(ei::play::LogicTick);
	TestEqual(TEXT("and the waiting one goes on"), Var(TEXT("t.cover.ended")), 1.0f);
	return !HasAnyErrors();
}

// AUD-889f7a5: in a co-op campaign a village's quest list shows the active quests of every allod, for the host and the
// guests alike. Before, it kept to the village's own allod as a one-player game does.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopVillageQuestsTest, "CursedLands.Coop.Campaign.VillageListsEveryAllodsQuests",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopVillageQuestsTest::RunTest(const FString& Parameters)
{
	namespace Fixture = EIAddedMobFixture;
	Fixture::FZone Zone;
	if (!TestTrue(TEXT("a zone with a running script"), Zone.Open("eicoverquests.mob", Fixture::Mob({}, "")))) return false;
	const bool bMenuWas = EICoopSessionIdentity::MenuSession();
	ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(bMenuWas); };
	EICoopSessionIdentity::SetMenuSession(false);
	Zone.Script->SetVar("q.gz1g.qcover", 1.0f);   // Gipath
	Zone.Script->SetVar("q.gz11k.qcover", 1.0f);  // Ingos
	const TArray<FString> Gipath = {TEXT("gz1g")}, Ingos = {TEXT("gz11k")};
	const auto Listed = [&Zone](const TCHAR* Village) { return EISideQuests::VillageQuestZones(Zone.World, Village); };
	if (!TestTrue(TEXT("alone, each allod lists its own quest"), Listed(TEXT("gz1g")) == Gipath && Listed(TEXT("gz11k")) == Ingos)) return false;
	EICoopSessionIdentity::SetMenuSession(true);
	for (const TCHAR* Village : {TEXT("gz1g"), TEXT("gz11k")})
	{
		const TArray<FString> Both = Listed(Village);
		TestTrue(*FString::Printf(TEXT("in co-op %s lists both (before: its own)"), Village),
			Both.Num() == 2 && Both.Contains(Gipath[0]) && Both.Contains(Ingos[0]));
	}
	return !HasAnyErrors();
}
#endif
