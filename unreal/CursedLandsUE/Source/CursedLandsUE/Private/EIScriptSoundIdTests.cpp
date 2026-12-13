#if WITH_DEV_AUTOMATION_TESTS
// AUD-f973ade: automatic script sound ids counted from -1 on the counter the particle sources share, so after two
// automatic CreateFXSource calls DeleteFXSource(-2) stopped the second loop. The original (0x4be6e0, 0x4bd310) keeps
// a counter for the sounds, reset to -2: the first loop is -2. A save carries the sounds' counter.
// AUD-78ae33b: a load brings the saved loops back under their ids (game.exe 0x4c0f90 saves the loop's object id,
// 0x4b1b40 takes it back); before, the port left them silent, and a replayed automatic loop took a new id.
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptSoundIdTest, "CursedLands.Campaign.Script.AutomaticSoundIds",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptSoundIdTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Script = World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestTrue(TEXT("map and script"), Map && Script)) return false;
	ei::Bytes Header(38, 0);
	auto Put = [&](int At, uint32_t Value) { for (int I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
	if (!TestTrue(TEXT("a level script runs"), Script->Start(Map, {}, {}))) return false;

	const auto Sounds = [&]
	{
		TArray<FEISavedScriptFxCommand> Records;
		Script->WorldFxRecords(Records);
		TMap<int32, FString> Out;
		for (const FEISavedScriptFxCommand& R : Records)
			if (R.Name == TEXT("CreateFXSource") && R.Args.Num() >= 7) Out.Add(R.Id, R.Args[6].Str);
		return Out;
	};
	Script->RunSnippet(TEXT("CreateFXSource(-1,1,1,0,10,20,\"first.wav\") CreateFXSource(-1,2,2,0,10,20,\"second.wav\")"), nullptr, true);
	TMap<int32, FString> Live = Sounds();
	TestTrue(FString::Printf(TEXT("the first automatic loop is -2, the second -3 (%d loops)"), Live.Num()),
		Live.Num() == 2 && Live.FindRef(-2) == TEXT("first.wav") && Live.FindRef(-3) == TEXT("second.wav"));
	Script->RunSnippet(TEXT("DeleteFXSource(-2)"), nullptr, true);
	Live = Sounds();
	TestTrue(TEXT("deleting -2 stops the first loop (before: the second)"), Live.Num() == 1 && Live.Contains(-3) && !Live.Contains(-2));
	// A particle source's automatic id does not move the sounds' counter (the original's two counters).
	Script->RunSnippet(TEXT("CreateParticleSource(-1,3,3,0,1,\"teleport\")"), nullptr, true);
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Script->SaveThreads(*Save);
	TestEqual(TEXT("the save carries the sounds' next id"), Save->ScriptFxSoundAuto, -4);
	TestTrue(TEXT("the playing loops before the load"), Script->FxSounds.Num() == 1 && Script->FxSounds.FindRef(-3) == TEXT("second.wav"));
	if (!TestTrue(TEXT("the load restores the script's sources"), Script->RestoreWorldFx(*Save))) return false;
	TestTrue(FString::Printf(TEXT("the saved loop plays again under its id after the load (%d loops; before: none)"), Script->FxSounds.Num()),
		Script->FxSounds.Num() == 1 && Script->FxSounds.FindRef(-3) == TEXT("second.wav"));
	UEISaveGame* Again = NewObject<UEISaveGame>();
	Script->SaveThreads(*Again);
	TestEqual(TEXT("replaying it takes no new automatic id"), Again->ScriptFxSoundAuto, -4);
	Script->RunSnippet(TEXT("DeleteFXSource(-3)"), nullptr, true);
	TestTrue(TEXT("the script still stops it by its id"), Script->FxSounds.IsEmpty() && !Sounds().Contains(-3));
	TestTrue(TEXT("the saved journal is unchanged"), Script->RestoreWorldFx(*Save) && Sounds().FindRef(-3) == TEXT("second.wav"));
	Script->RunSnippet(TEXT("CreateFXSource(-1,4,4,0,10,20,\"third.wav\")"), nullptr, true);
	TestEqual(TEXT("the next automatic loop is -4"), Sounds().FindRef(-4), FString(TEXT("third.wav")));
	return !HasAnyErrors();
}

// PAR-60f6737: CastSpellUnit at a map object (LiA zone1 and bz1h cast "campfire" on six village fire pits) did nothing,
// as the port's target was a living unit only; script_exec.cpp CastSpell takes any map object, at its position.
#include "EIGameData.h"
#include "EISpells.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptCastAtObjectTest, "CursedLands.Campaign.Script.CastSpellAtObject",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptCastAtObjectTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db) {Game = Context.World()->GetGameInstance(); break;}
	if (!TestNotNull(TEXT("open game data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Script = World->GetSubsystem<UEIScriptSubsystem>();
	auto* Spells = UEISpellSubsystem::Get(World);
	if (!TestTrue(TEXT("map, script and spells"), Map && Script && Spells)) return false;
	ei::Bytes Header(38, 0);
	auto Put = [&](int At, uint32_t Value) { for (int I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	ei::MobObject Pit;
	Pit.kind = "OBJECT";
	Pit.nid = 1002001;
	Pit.position = {20.0f, 30.0f, 0.0f};
	Mob.objects.push_back(Pit);
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
	if (!TestTrue(TEXT("a level script runs"), Script->Start(Map, {}, {}))) return false;
	const int32 Casts = Script->ScriptCastsFrom, Spelled = Spells->CastsFrom, Applied = Spells->CastsFromApplied;
	Script->RunSnippet(TEXT("CastSpellUnit(\"campfire {ee3;ee3;ee3;ee3;ee3;a2;a2;a2}\", 21.0, 31.0, GetObject(1002001))"), nullptr, true);
	TestEqual(TEXT("the script casts at the fire pit (before: dropped)"), Script->ScriptCastsFrom - Casts, 1);
	TestEqual(TEXT("the spell is cast"), Spells->CastsFrom - Spelled, 1);
	TestTrue(TEXT("and applied at the pit"), Spells->CastsFromApplied > Applied);
	Script->RunSnippet(TEXT("CastSpellUnit(\"campfire {ee3}\", 21.0, 31.0, GetObject(1009999))"), nullptr, true);
	TestEqual(TEXT("a missing object gets nothing"), Script->ScriptCastsFrom - Casts, 1);
	return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptKillGodModeTest, "CursedLands.Campaign.Script.KillUnitSparesGodMode",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// PAR-17c7a96: the original's KillUnit is a damage record that TakeHit drops for a player with god mode
// (4b6760 case 0x35; ei-rebuild combat.cpp:463-466). Before, the script's kill went past GodMode.
bool FEIScriptKillGodModeTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db) {Game = Context.World()->GetGameInstance(); break;}
	if (!TestNotNull(TEXT("open game data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT {World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
	World->SetGameMode(FURL(nullptr, TEXT("/Temp/EIKillGodMode?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute));
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Script = World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestTrue(TEXT("play mode, map and script"), Mode && Map && Script)) return false;
	ei::Bytes Header(38, 0);
	auto Put = [&](int At, uint32_t Value) { for (int I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
	if (!TestTrue(TEXT("a level script runs"), Script->Start(Map, {}, {}))) return false;
	const auto Spawn = [&](int64 Id, bool bPlayer)
	{
		AEIUnit* U = World->SpawnActor<AEIUnit>();
		if (!U) return U;
		U->ScriptId = Id;
		U->bPlayerUnit = bPlayer;
		U->Side = bPlayer ? 1 : 2;
		Script->AddUnit(U);
		return U;
	};
	AEIUnit* Hero = Spawn(501, true);
	AEIUnit* Enemy = Spawn(502, false);
	if (!TestTrue(TEXT("units"), Hero && Enemy)) return false;
	Mode->GodMode = 1;
	TestTrue(TEXT("god mode guards the hero"), Hero->Invulnerable());
	const int32 Kills = Script->Kills;
	Script->RunSnippet(TEXT("KillUnit(GetObject(501)) KillUnit(GetObject(502))"), nullptr, true);
	TestTrue(TEXT("the god-mode hero lives (before: killed)"), Hero->IsAlive());
	TestFalse(TEXT("the enemy dies"), Enemy->IsAlive());
	TestEqual(TEXT("one kill"), Script->Kills - Kills, 1);
	Mode->GodMode = 0;
	Script->RunSnippet(TEXT("KillUnit(GetObject(501))"), nullptr, true);
	TestFalse(TEXT("without god mode the hero dies"), Hero->IsAlive());
	return !HasAnyErrors();
}

// PAR-276702e: the script fx sources share one id space, and the original's create rounds a fractional id; the port's
// creates rounded it while the moves, sets and deletes truncated it, so DeleteParticleSource(2.9) missed the source
// CreateParticleSource(2.9) made (id 3). Every command now reads the id the same way.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptFxIdRoundedTest, "CursedLands.Campaign.Script.FxIdRoundedEverywhere",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptFxIdRoundedTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Script = World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestTrue(TEXT("map and script"), Map && Script)) return false;
	ei::Bytes Header(38, 0);
	auto Put = [&](int At, uint32_t Value) { for (int I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
	if (!TestTrue(TEXT("a level script runs"), Script->Start(Map, {}, {}))) return false;
	const auto Journal = [&](const TCHAR* Command)
	{
		TArray<FEISavedScriptFxCommand> Records;
		Script->WorldFxRecords(Records);
		TArray<int32> Ids;
		for (const FEISavedScriptFxCommand& R : Records) if (R.Name == Command) Ids.Add(R.Id);
		return Ids;
	};
	Script->RunSnippet(TEXT("CreateParticleSource(2.9,3,3,0,1,\"teleport\")"), nullptr, true);
	TestTrue(TEXT("the source is made under the rounded id"), Journal(TEXT("CreateParticleSource")) == TArray<int32>({3}));
	Script->RunSnippet(TEXT("DeleteParticleSource(2.9)"), nullptr, true);
	TestTrue(TEXT("the same fractional id deletes it (before: it addressed 2, and the source stayed)"), Journal(TEXT("CreateParticleSource")).IsEmpty());
	Script->RunSnippet(TEXT("CreatePointLight(4.6,1,1,0,5,1,1,1)"), nullptr, true);
	TestTrue(TEXT("a point light too: the rounded id"), Journal(TEXT("CreatePointLight")) == TArray<int32>({5}));
	// AUD-54b8b19: two automatic particle sources are two sources.
	const auto ParticleIds = [&]
	{
		TArray<FEISavedScriptFxCommand> Records;
		Script->WorldFxRecords(Records);
		TArray<int32> Ids;
		for (const FEISavedScriptFxCommand& R : Records)
			if (R.Name == TEXT("CreateParticleSource")) Ids.Add(R.Id);
		return Ids;
	};
	const TArray<int32> ParticlesBefore = ParticleIds();
	Script->RunSnippet(TEXT("CreateParticleSource(-1,5,5,0,1,\"teleport\") CreateParticleSource(-1,6,6,0,1,\"teleport\")"), nullptr, true);
	const TArray<int32> Particles = ParticleIds();
	if (TestEqual(TEXT("two automatic particle sources add two creations (before: the second replaced the first)"), Particles.Num() - ParticlesBefore.Num(), 2))
	{
		const int32 A = Particles.Last(1), B = Particles.Last();
		TestTrue(TEXT("with two different negative ids"), A < 0 && B < 0 && A != B);
		Script->RunSnippet(FString::Printf(TEXT("DeleteParticleSource(%d)"), A), nullptr, true);
		TestEqual(TEXT("deleting the first leaves the second"), ParticleIds().Num(), Particles.Num() - 1);
		TestTrue(TEXT("and it is the second"), ParticleIds().Contains(B) && !ParticleIds().Contains(A));
	}
	// AUD-ecd7457: a long-lived source keeps one move and one size, not every update.
	Script->RunSnippet(TEXT("CreatePointLight(9,1,1,0,5,1,1,1)"), nullptr, true);
	for (int32 I = 0; I < 40; ++I) Script->RunSnippet(FString::Printf(TEXT("MovePointLight(9,%d,2,0)"), I + 2), nullptr, true);
	Script->RunSnippet(TEXT("CreateParticleSource(11,3,3,0,1,\"teleport\")"), nullptr, true);
	for (int32 I = 0; I < 40; ++I) Script->RunSnippet(FString::Printf(TEXT("SetParticleSourceSize(11,%d)"), I + 2), nullptr, true);
	TArray<FEISavedScriptFxCommand> Kept;
	Script->WorldFxRecords(Kept);
	int32 Moves = 0, Sizes = 0;
	float LastMoveX = 0.0f, LastSize = 0.0f;
	for (const FEISavedScriptFxCommand& R : Kept)
	{
		if (R.Name == TEXT("MovePointLight") && R.Id == 9) { ++Moves; LastMoveX = R.Args[1].Num; }
		if (R.Name == TEXT("SetParticleSourceSize") && R.Id == 11) { ++Sizes; LastSize = R.Args[1].Num; }
	}
	TestEqual(TEXT("40 moves of one light are one command (before: 40)"), Moves, 1);
	TestEqual(TEXT("and it is the last position"), LastMoveX, 41.0f);
	TestEqual(TEXT("40 sizes of one source are one command (before: 40)"), Sizes, 1);
	TestEqual(TEXT("and it is the last size"), LastSize, 41.0f);
	return !HasAnyErrors();
}

#endif
