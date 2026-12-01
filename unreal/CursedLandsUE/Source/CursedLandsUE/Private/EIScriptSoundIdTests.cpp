#if WITH_DEV_AUTOMATION_TESTS
// AUD-f973ade: automatic script sound ids counted from -1 on the counter the particle sources share, so after two
// automatic CreateFXSource calls DeleteFXSource(-2) stopped the second loop. The original (0x4be6e0, 0x4bd310) keeps
// a counter for the sounds, reset to -2: the first loop is -2. A save carries the sounds' counter.
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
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
	Script->RunSnippet(TEXT("CreateFXSource(-1,4,4,0,10,20,\"third.wav\")"), nullptr, true);
	TestEqual(TEXT("the next automatic loop is -4"), Sounds().FindRef(-4), FString(TEXT("third.wav")));
	return !HasAnyErrors();
}
#endif
