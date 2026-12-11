#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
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
#endif
