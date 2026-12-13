#if WITH_DEV_AUTOMATION_TESTS
#include "EILmp.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "EIMapActor.h"
#include "EIScript.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Port audit AUD-ab2a95f: GetObjectByName hashes the name and the original (4b56c0 -> 593aa0) looks the hash up in
// the server's single object index, scenery included. The port looked the hash up among units only, so a lever whose
// NID is its script alias's hash, with another .mob label, was found by its label but not by the alias.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptNameLookupTest, "CursedLands.Campaign.Script.ObjectByHashedName",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptNameLookupTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	UEIScriptSubsystem* Script = World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestTrue(TEXT("map and script"), Map && Script)) return false;
	ei::Bytes Header(38, 0);
	auto Put = [&Header](int At, uint32 Value)
	{
		for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	const int64 Alias = ei::script::nameId("questlever_alias");
	ei::MobObject Lever;
	Lever.kind = "LEVER";
	Lever.nid = uint32(Alias);
	Lever.name = "Quest Lever";
	Mob.objects.push_back(Lever);
	ei::MobObject Prop;
	Prop.kind = "OBJECT";
	Prop.nid = 4242;
	Prop.name = "Plain Prop";
	Mob.objects.push_back(Prop);
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});

	// A named unit, the authored control: its NID is its name's hash.
	const FTransform At(FVector(5000, 5000, 200));
	AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, Map, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("unit and controller"), Unit && AI)) return false;
	Unit->AutoPossessAI = EAutoPossessAI::Disabled;
	Unit->FinishSpawning(At);
	Unit->ScriptId = ei::script::nameId("named_guard");
	Unit->SpawnIndex = 0;
	AI->Possess(Unit);
	AI->Configure(1, 500.0f, FVector::ZeroVector);
	if (!TestTrue(TEXT("the script runs"), Script->Start(Map, {Unit}, {}))) return false;

	auto Id = [&](const FString& Expression)
	{
		double Number = -1.0;
		FString Error;
		TestTrue(TEXT("evaluates ") + Expression + TEXT(": ") + Error, Script->RecordedEval(Expression, true, Number, Error));
		return int64(Number);
	};
	// Script numbers are floats: an ID read back as a number is the float nearest to it.
	auto AsNumber = [](int64 Value) { return int64(float(Value)); };
	TestEqual(TEXT("the lever by its hashed alias"), Id(TEXT("GetObjectID(GetObjectByName(\"questlever_alias\"))")), AsNumber(Alias));
	TestEqual(TEXT("the alias and the label are one object"),
		Id(TEXT("IsEqual(GetObjectByName(\"questlever_alias\"), GetObjectByName(\"Quest Lever\"))")), int64(1));
	TestEqual(TEXT("the alias in any case"),
		Id(TEXT("IsEqual(GetObjectByName(\"QUESTLEVER_ALIAS\"), GetObjectByName(\"Quest Lever\"))")), int64(1));
	TestEqual(TEXT("a prop by its label"), Id(TEXT("GetObjectID(GetObjectByName(\"plain prop\"))")), int64(4242));
	TestEqual(TEXT("the named unit by its name"), Id(TEXT("GetObjectID(GetObjectByName(\"named_guard\"))")), AsNumber(ei::script::nameId("named_guard")));
	TestEqual(TEXT("an unknown name is nothing"), Id(TEXT("GetObjectID(GetObjectByName(\"no_such_alias\"))")), int64(0));
	return true;
}

// AUD-97785f7, AUD-eb07602, AUD-94dd4e0, AUD-a9f766c, AUD-ae71632: the script's party queries and campaign variables,
// through the level script's own machine and host.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptPartyQueriesTest, "CursedLands.Campaign.Script.PartyQueries",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptPartyQueriesTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	UEIScriptSubsystem* Script = World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestTrue(TEXT("map and script"), Map && Script)) return false;
	ei::Bytes Header(38, 0);
	auto Put = [&Header](int At, uint32 Value)
	{
		for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
	TArray<AEIUnit*> Party;
	for (int32 I = 0; I < 3; ++I)
	{
		const FTransform At(FVector(1000.0 * I, 0.0, 200.0));
		AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, Map, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!TestNotNull(TEXT("a party member"), Unit)) return false;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(At);
		Unit->bPlayerUnit = true;
		Unit->HP = Unit->Stats.MaxHP = 100.0f;
		Party.Add(Unit);
	}
	if (!TestTrue(TEXT("the script runs with a party of three"), Script->Start(Map, {}, Party))) return false;
	const auto Eval = [&](const TCHAR* Expression)
	{
		double Number = -100.0;
		FString Error;
		const bool bOk = Script->RecordedEval(Expression, true, Number, Error);
		TestTrue(FString(TEXT("evaluates ")) + Expression + TEXT(": ") + Error, bOk);
		return Number;
	};
	// The slot rounds half to even (0x4b56c0 case 0xb4).
	TestEqual(TEXT("slots 1 and 2 are two units"), Eval(TEXT("IsEqual(GetUnitOfPlayer(0,1),GetUnitOfPlayer(0,2))")), 0.0);
	TestEqual(TEXT("1.6 is slot 2 (before: slot 1)"), Eval(TEXT("IsEqual(GetUnitOfPlayer(0,1.6),GetUnitOfPlayer(0,2))")), 1.0);
	TestEqual(TEXT("1.5 is the even slot 2 (before: slot 1)"), Eval(TEXT("IsEqual(GetUnitOfPlayer(0,1.5),GetUnitOfPlayer(0,2))")), 1.0);
	TestEqual(TEXT("1.4 is slot 1"), Eval(TEXT("IsEqual(GetUnitOfPlayer(0,1.4),GetUnitOfPlayer(0,1))")), 1.0);
	TestEqual(TEXT("0.5 is slot 0, the leader"), Eval(TEXT("IsEqual(GetUnitOfPlayer(0,0.5),GetLeader())")), 1.0);
	// The living records from slot 0, less one.
	TestEqual(TEXT("a whole party of three has two mercenaries"), Eval(TEXT("GetMercsNumber(0)")), 2.0);
	Party[0]->Kill();
	TestEqual(TEXT("with the protagonist dead, one (before: two)"), Eval(TEXT("GetMercsNumber(0)")), 1.0);
	TestEqual(TEXT("the leader is still the dead protagonist"), Eval(TEXT("IsDead(GetLeader())")), 1.0);
	Party[1]->Kill();
	Party[2]->Kill();
	TestEqual(TEXT("with the whole party dead, minus one (before: none)"), Eval(TEXT("GetMercsNumber(0)")), -1.0);

	const auto Expect = [&](const TCHAR* Name, float Expected)
	{
		const TMap<FString, float> Vars = Script->Vars();
		const float* Actual = Vars.Find(Name);
		TestTrue(FString::Printf(TEXT("%s is %.0f, read %f"), Name, Expected, Actual ? *Actual : -100.0f),
			Actual && FMath::IsNearlyEqual(*Actual, Expected, 0.00001f));
	};
	if (!TestTrue(TEXT("the commands are taken"), Script->RunSnippet(TEXT("GSSetVar(0,\"kept\",2) GSSetVar(0,\"kept\",Div(0,0)) "
		"GSSetVarMax(0,\"kept\",5) GSSetVar(0,\"kept_after\",GSGetVar(0,\"kept\")) "
		"GSSetVar(0,\"p\",1) GSSetVar(1,\"p\",4) GSSetVarMax(1,\"p\",9) GSSetVar(0,\"p_after\",GSGetVar(0,\"p\")) "
		"GSSetVar(0,\"p_other\",Add(GSGetVar(1,\"p\"),7))")))) return false;
	Script->Tick(0.055f);
	Expect(TEXT("kept_after"), 5.0f);  // before: the stored NaN won every maximum
	Expect(TEXT("p_after"), 1.0f);     // before: an absent player's command wrote player zero's variable
	Expect(TEXT("p_other"), 7.0f);     // before: its read answered with player zero's
	return !HasAnyErrors();
}

namespace
{
// One isolated world: a courtyard map, a level script made of ScriptText, a party of PartySize player units.
struct FScriptRig
{
	UWorld* World = nullptr;
	AEIMapActor* Map = nullptr;
	UEIScriptSubsystem* Script = nullptr;
	TArray<AEIUnit*> Party;
	~FScriptRig() { if (World) World->DestroyWorld(false); }
	bool Make(const char* ScriptText, int32 PartySize)
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(true);
		World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!World) return false;
		Map = World->SpawnActor<AEIMapActor>();
		Script = World->GetSubsystem<UEIScriptSubsystem>();
		if (!Map || !Script) return false;
		ei::Bytes Header(38, 0);
		auto Put = [&Header](int At, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
		Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
		ei::Mob Mob;
		Mob.scriptText = ScriptText;
		Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
		for (int32 I = 0; I < PartySize; ++I)
		{
			const FTransform At(FVector(1000.0 * I, 0.0, 200.0));
			AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, Map, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (!Unit) return false;
			Unit->AutoPossessAI = EAutoPossessAI::Disabled;
			Unit->FinishSpawning(At);
			Unit->bPlayerUnit = true;
			Unit->HP = Unit->Stats.MaxHP = 100.0f;
			Party.Add(Unit);
		}
		return Script->Start(Map, {}, Party);
	}
};
}

// AUD-c81f056, AUD-bb75836, AUD-a38f097, AUD-4174ec4, AUD-6fb6bf7, AUD-818a5a1, AUD-001c8ea: the script VM's original
// builtins and clock through the production level-script subsystem.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptOriginalBuiltinsTest, "CursedLands.Campaign.Script.OriginalBuiltins",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptOriginalBuiltinsTest::RunTest(const FString& Parameters)
{
	// AUD-4174ec4: the campaign clock follows the script variable gtime.
	{
		FScriptRig Clock;
		if (!TestTrue(TEXT("clock rig"), Clock.Make("WorldScript()", 1))) return false;
		Clock.Script->RunSnippet(TEXT("GSSetVar(0,\"gtime\",6)"), nullptr, true);
		Clock.Script->RunSnippet(TEXT("GSSetVarMax(0,\"gtime\",45)"), nullptr, true);
		TestEqual(TEXT("a larger maximum raises the campaign clock (before: it stayed 6)"), Clock.Script->GameHours, 45.0);
		Clock.Script->RunSnippet(TEXT("GSSetVarMax(0,\"gtime\",30)"), nullptr, true);
		TestEqual(TEXT("a smaller maximum changes nothing"), Clock.Script->GameHours, 45.0);
		Clock.Script->RunSnippet(TEXT("GSDelVar(0,\"gtime\")"), nullptr, true);
		TestEqual(TEXT("a deletion zeroes the clock (before: 45 stayed)"), Clock.Script->GameHours, 0.0);
		double Read = -1.0;
		FString Error;
		TestTrue(TEXT("GSGetVar evaluates"), Clock.Script->RecordedEval(TEXT("GSGetVar(0,\"gtime\")"), false, Read, Error));
		TestEqual(TEXT("and reads the zeroed clock"), Read, 0.0);
	}
	// AUD-6fb6bf7: RunWorldTime(19), then 907 logic ticks: the original fixtures read 20.007778168 h.
	{
		FScriptRig Clock;
		if (!TestTrue(TEXT("clock rig"), Clock.Make("WorldScript()", 1))) return false;
		Clock.Script->RunSnippet(TEXT("RunWorldTime(19)"), nullptr, true);
		TestEqual(TEXT("RunWorldTime sets the hour"), Clock.Script->WorldHour, 19.0f, 0.0001f);
		for (int32 I = 0; I < 907; ++I) Clock.Script->Tick(0.055f);
		TestEqual(TEXT("907 ticks after 19 h (before: 20.00857)"), Clock.Script->WorldHour, 20.007778f, 5e-6f);
	}
	{
		FScriptRig Net;
		if (!TestTrue(TEXT("diplomacy rig"), Net.Make("WorldScript()", 1))) return false;
		Net.Script->RunSnippet(TEXT("SetDiplomacy(3,4,0.5)"), nullptr, true);
		TestEqual(TEXT("+0.5 is an alliance (before: neutral)"), AEIMapActor::ReadRelation(Net.Map, 3, 4), 0);
		Net.Script->RunSnippet(TEXT("SetDiplomacy(3,4,-0.5)"), nullptr, true);
		TestEqual(TEXT("-0.5 is hostile (before: neutral)"), AEIMapActor::ReadRelation(Net.Map, 3, 4), 2);
		Net.Script->RunSnippet(TEXT("SetDiplomacy(3,4,0)"), nullptr, true);
		TestEqual(TEXT("0 is neutral"), AEIMapActor::ReadRelation(Net.Map, 3, 4), 1);
		Net.Script->RunSnippet(TEXT("InvokeAlarm(1,0,0) InvokeAlarm(2,0,0) InvokeAlarm(3,0,0)"), nullptr, true);
		const auto Alarm = [&](const TCHAR* Expression)
		{
			double Number = -100.0;
			FString Error;
			TestTrue(FString(TEXT("evaluates ")) + Expression + TEXT(": ") + Error, Net.Script->RecordedEval(Expression, false, Number, Error));
			return Number;
		};
		TestEqual(TEXT("IsAlarm(3.5) rounds to the even slot 4, which is clear (before: slot 3, raised)"), Alarm(TEXT("IsAlarm(3.5)")), 0.0);
		TestEqual(TEXT("IsAlarm(0.6) rounds to slot 1, which is raised (before: slot 0, clear)"), Alarm(TEXT("IsAlarm(0.6)")), 1.0);
		TestEqual(TEXT("IsAlarm(2.4) is slot 2 on both rules"), Alarm(TEXT("IsAlarm(2.4)")), 1.0);
	}
	// AUD-c81f056 (+ the Sum builtin of AUD-a38f097): the native script_groups_tests case through the level script.
	{
		FScriptRig Groups;
		if (!TestTrue(TEXT("groups rig"), Groups.Make(R"q(GlobalVars ( G : group, H : group, U : group, D : group, E : group, n : float, has : float, i : object )
WorldScript
(
	AddObject( G, GetUnitOfPlayer( 0, 0 ) )
	AddObject( G, GetUnitOfPlayer( 0, 1 ) )
	AddObject( G, GetUnitOfPlayer( 0, 2 ) )
	RemoveObject( G, GetUnitOfPlayer( 0, 1 ) )
	RemoveObject( G, GetUnitOfPlayer( 0, 3 ) )
	AddObject( H, GetUnitOfPlayer( 0, 2 ) )
	AddObject( H, GetUnitOfPlayer( 0, 3 ) )
	U = GroupAdd( G, H )
	D = GroupSub( G, H )
	E = GroupSub( GroupAdd( E, G ), G )
	n = 0
	For( i, G )
	(
		n = Add( n, 1 )
	)
	has = GroupHas( G, GetUnitOfPlayer( 0, 1 ) )
	GSSetVar( 0, "g_n", Add( n, 7 ) )
	GSSetVar( 0, "g_has", Add( has, 7 ) )
	GSSetVar( 0, "g_u", Add( GroupSize( U ), 7 ) )
	GSSetVar( 0, "g_d", Add( GroupSize( D ), 7 ) )
	GSSetVar( 0, "g_e", Add( GroupSize( E ), 7 ) )
	GSSetVar( 0, "g_sum", Sum( i, U, Mana( i ) ) )
)
)q", 4))) return false;
		Groups.Party[0]->Mana = 10.0f;
		Groups.Party[2]->Mana = 20.0f;
		Groups.Party[3]->Mana = 30.0f;
		for (int32 I = 0; I < 3; ++I) Groups.Script->Tick(0.055f);
		const TMap<FString, float> Vars = Groups.Script->Vars();
		const auto Expect = [&](const TCHAR* Name, float Expected)
		{
			const float* Actual = Vars.Find(Name);
			TestTrue(FString::Printf(TEXT("%s is %.0f, read %f"), Name, Expected, Actual ? *Actual : -100.0f), Actual && FMath::IsNearlyEqual(*Actual, Expected, 1e-5f));
		};
		Expect(TEXT("g_n"), 2.0f + 7.0f);    // member 1 removed, absent member 3 changes nothing (before: 3)
		Expect(TEXT("g_has"), 0.0f + 7.0f);  // GroupHas of the removed member (before: 1)
		Expect(TEXT("g_u"), 3.0f + 7.0f);    // union {0,2,3}, shared member once (before: unknown call, empty)
		Expect(TEXT("g_d"), 1.0f + 7.0f);    // difference {0} (before: empty)
		Expect(TEXT("g_e"), 0.0f + 7.0f);    // empty operand stays empty
		Expect(TEXT("g_sum"), 60.0f);        // Sum over the union: 10 + 20 + 30 (AUD-a38f097; before: unknown call, 0)
			Groups.Party[0]->Mana = 33.0f;
		Groups.Party[0]->Stats.MaxMana = 50.0f;
		Groups.Party[0]->Side = 3;
		const auto Eval = [&](const TCHAR* Expression)
		{
			double Number = -100.0;
			FString Error;
			TestTrue(FString(TEXT("evaluates ")) + Expression + TEXT(": ") + Error, Groups.Script->RecordedEval(Expression, false, Number, Error));
			return Number;
		};
		TestEqual(TEXT("Mana of the leader"), Eval(TEXT("Mana(GetLeader())")), 33.0);
		TestEqual(TEXT("MaxMana of the leader"), Eval(TEXT("MaxMana(GetLeader())")), 50.0);
		TestEqual(TEXT("GetPlayer is the unit's side"), Eval(TEXT("GetPlayer(GetLeader())")), 3.0);
		TestEqual(TEXT("a missing object has no mana"), Eval(TEXT("Mana(GetObject(999999))")), 0.0);
		TestEqual(TEXT("IsInSquare includes its edge"), Eval(TEXT("IsInSquare(5,5,5,5,10,10)")), 1.0);
		TestEqual(TEXT("and excludes a point just outside"), Eval(TEXT("IsInSquare(4.9,5,5,5,10,10)")), 0.0);
		TestEqual(TEXT("a reversed square holds nothing (no corner swap)"), Eval(TEXT("IsInSquare(7,7,10,10,5,5)")), 0.0);
		Eval(TEXT("IsNight()"));
		Eval(TEXT("GetLootItemsCount(0)"));
	}
	// AUD-bb75836: a Sleep in a For body ends that member's body.
	{
		FScriptRig Sleepy;
		if (!TestTrue(TEXT("sleep rig"), Sleepy.Make(R"q(GlobalVars ( G : group, H : group, i : object, j : object, order : float, inner : float, seen : float, finished : float, after : float )
WorldScript
(
	AddObject( G, GetUnitOfPlayer( 0, 0 ) )
	AddObject( G, GetUnitOfPlayer( 0, 1 ) )
	AddObject( H, GetUnitOfPlayer( 0, 2 ) )
	For( i, G )
	(
		seen = Add( seen, 1 )
		Sleep( 20 )
		order = 1
	)
	For( i, G )
	(
		For( j, H )
		(
			Sleep( 20 )
			inner = 1
		)
		order = Add( order, 10 )
	)
	finished = 1
	GSSetVar( 0, "s_seen", Add( seen, 7 ) )
	GSSetVar( 0, "s_inner", Add( inner, 7 ) )
	GSSetVar( 0, "s_order", Add( order, 7 ) )
	GSSetVar( 0, "s_finished", Add( finished, 7 ) )
	Sleep( 20 )
	after = 1
	GSSetVar( 0, "s_after", Add( after, 7 ) )
)
)q", 3))) return false;
		Sleepy.Script->Tick(0.055f);  // the first slice
		TMap<FString, float> Vars = Sleepy.Script->Vars();
		const auto Expect = [&](const TCHAR* Name, float Expected)
		{
			const float* Actual = Vars.Find(Name);
			TestTrue(FString::Printf(TEXT("%s is %.0f, read %f"), Name, Expected, Actual ? *Actual : -100.0f), Actual && FMath::IsNearlyEqual(*Actual, Expected, 1e-5f));
		};
		Expect(TEXT("s_seen"), 2.0f + 7.0f);       // every member's body began
		Expect(TEXT("s_inner"), 0.0f + 7.0f);      // no suffix after a Sleep in a body
		Expect(TEXT("s_order"), 20.0f + 7.0f);     // the outer bodies' rest ran twice, the first loop's suffix never
		Expect(TEXT("s_finished"), 1.0f + 7.0f);   // the statement after the loops ran in the first slice (before: absent)
		TestFalse(TEXT("a Sleep outside a loop still waits"), Vars.Contains(TEXT("s_after")));
		for (int32 I = 0; I < 400; ++I) Sleepy.Script->Tick(0.055f);
		Vars = Sleepy.Script->Vars();
		Expect(TEXT("s_after"), 1.0f + 7.0f);
		Expect(TEXT("s_order"), 20.0f + 7.0f);
	}
	// AUD-001c8ea: a finished quest registered again.
	{
		const auto Recorded = [&](const char* Body, int32 Ticks)
		{
			FScriptRig Quest;
			const FString Text = FString::Printf(TEXT("GlobalVars ( Heroes : group )\nWorldScript\n(\n%s\n)\n"), UTF8_TO_TCHAR(Body));
			if (!Quest.Make(TCHAR_TO_UTF8(*Text), 1)) return -1;
			for (int32 I = 0; I < Ticks; ++I) Quest.Script->Tick(0.055f);
			return Quest.Script->QuestsRecorded();
		};
		TestEqual(TEXT("one registration is one chain"), Recorded("QStart( \"m1\" ) QObjArea( 1 ) QFinish( )", 3), 1);
		TestEqual(TEXT("a second registration of the same id after QFinish is another chain (before: ignored)"),
			Recorded("QStart( \"m2\" ) QObjArea( 1 ) QFinish( ) QStart( \"m2\" ) QObjArea( 2 ) QFinish( )", 3), 2);
		TestEqual(TEXT("an identical registration (a reload's script) adds no second chain"),
			Recorded("QStart( \"m5\" ) QObjArea( 1 ) QFinish( ) QStart( \"m5\" ) QObjArea( 1 ) QFinish( )", 3), 1);
	}
	return !HasAnyErrors();
}

// AUD-f7f149f: completing a quest the game has no record of does nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptQuestRestockTest, "CursedLands.Campaign.Script.QuestCompleteNeedsARecord",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptQuestRestockTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	const ei::Database* Db = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				Db = Data->Game().db.get();
				break;
			}
	if (!TestTrue(TEXT("open campaign data and game instance"), Game && Db)) return false;
	std::string Known;  // a quest row picked at run time
	for (const ei::DbRow& Row : Db->table("quests"))
		if (const std::string Name = ei::Database::text(Row, "name"); !Name.empty()) { Known = Name; break; }
	if (!TestFalse(TEXT("the database has a quest"), Known.empty())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	World->SetGameMode(FURL(nullptr, TEXT("/Temp/EIQuestRestock?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute));
	AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>();
	if (!TestNotNull(TEXT("a play state"), GS)) return false;
	World->SetGameState(GS);
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	UEIScriptSubsystem* Script = World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestTrue(TEXT("map and script"), Map && Script)) return false;
	ei::Bytes Header(38, 0);
	auto Put = [&Header](int At, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
	if (!TestTrue(TEXT("the level script runs"), Script->Start(Map, {}, {}))) return false;

	GS->Shops.FindOrAdd(3).bRestock = false;  // an initialised trader record (FEIShopRecord::bRestock defaults to true)
	Script->RunSnippet(TEXT("QuestComplete(0,\"audit_nonexistent_quest\")"), nullptr, true);
	TestEqual(TEXT("the unknown quest is counted"), Script->UnknownQuestsCompleted, 1);
	TestFalse(TEXT("and does not flag the trader (before: flagged)"), GS->Shops.FindOrAdd(3).bRestock);
	TestEqual(TEXT("no restock is counted"), Script->ShopRestocksFlagged, 0);
	Script->RunSnippet(FString::Printf(TEXT("QuestComplete(0,\"%s\")"), UTF8_TO_TCHAR(Known.c_str())), nullptr, true);
	TestEqual(TEXT("a quest with a record is not counted unknown"), Script->UnknownQuestsCompleted, 1);
	TestTrue(TEXT("and flags the trader as before"), GS->Shops.FindOrAdd(3).bRestock);
	TestEqual(TEXT("one restock is counted"), Script->ShopRestocksFlagged, 1);
	// AUD-6b99c85: in the original multiplayer a completed quest leaves the traders' stock alone.
	UEILmpSubsystem* Lmp = Game->GetSubsystem<UEILmpSubsystem>();
	if (TestNotNull(TEXT("the multiplayer subsystem"), Lmp))
	{
		TGuardValue<bool> Multiplayer(Lmp->bActive, true);
		GS->Shops.FindOrAdd(3).bRestock = false;  // an initialised record, as above
		const int32 Flagged = Script->ShopRestocksFlagged, Kept = Script->ShopRestocksKept;
		Script->RunSnippet(FString::Printf(TEXT("QuestComplete(0,\"%s\")"), UTF8_TO_TCHAR(Known.c_str())), nullptr, true);
		TestFalse(TEXT("in the original multiplayer the trader is not flagged (before: flagged, its goods were replaced)"),
			GS->Shops.FindOrAdd(3).bRestock);
		TestEqual(TEXT("no restock is counted"), Script->ShopRestocksFlagged, Flagged);
		TestEqual(TEXT("the kept stock is counted"), Script->ShopRestocksKept, Kept + 1);
	}
	TestTrue(TEXT("back in single player the same quest flags again"), [&]
	{
		GS->Shops.FindOrAdd(3).bRestock = false;
		Script->RunSnippet(FString::Printf(TEXT("QuestComplete(0,\"%s\")"), UTF8_TO_TCHAR(Known.c_str())), nullptr, true);
		return GS->Shops.FindOrAdd(3).bRestock;
	}());
	return !HasAnyErrors();
}
#endif
