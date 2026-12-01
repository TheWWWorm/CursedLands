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
#endif
