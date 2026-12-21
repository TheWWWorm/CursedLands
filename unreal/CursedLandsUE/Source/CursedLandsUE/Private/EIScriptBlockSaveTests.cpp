#if WITH_DEV_AUTOMATION_TESTS
#include "EIAudioSubsystem.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EICoopReplica.h"
#include "EIFormats_audio.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Port audit AUD-0848ed4: BlockUnit's flag survives a save and load (the original's unit writer streams the flag
// word that holds it); a Scenario line's temporary hold does not, and one still playing at the load is kept.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptBlockSaveTest, "CursedLands.Campaign.Save.ScriptBlock",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIScriptBlockSaveTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
	if (!TestNotNull(TEXT("audio subsystem"), Audio)) return false;

	TArray<AEIUnit*> Units;
	for (int32 I = 0; I < 3; ++I)
	{
		const FTransform At(FVector(1000 * I, 0, 200));
		AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!TestNotNull(TEXT("unit"), Unit)) return false;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(At);
		Units.Add(Unit);
	}
	// 0: BlockUnit(u, 1). 1: a Scenario line playing (EIAudioSubsystem::PlayAck's say_block). 2: free.
	Units[0]->bScriptBlocked = true;
	Units[1]->bScriptBlocked = true;
	Audio->Voices.FindOrAdd(Units[1]).BlockUntil = 1.0e9;

	UEISaveGame* Save = NewObject<UEISaveGame>();
	for (AEIUnit* Unit : Units)
	{
		Unit->SaveState(Save->Units.AddDefaulted_GetRef());
	}
	TArray<uint8> Bytes;
	UEISaveGame* Loaded = UGameplayStatics::SaveGameToMemory(Save, Bytes)
		? Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes)) : nullptr;
	if (!TestTrue(TEXT("the save round-trips"), Loaded && Loaded->Units.Num() == 3)) return false;

	// The load: a fresh world's units start free and no line is playing.
	Audio->Voices.Reset();
	for (int32 I = 0; I < 3; ++I)
	{
		Units[I]->bScriptBlocked = false;
		Units[I]->RestoreState(Loaded->Units[I]);
	}
	TestTrue(TEXT("BlockUnit's block is restored"), Units[0]->bScriptBlocked);
	TestFalse(TEXT("a Scenario line's hold is not saved"), Units[1]->bScriptBlocked);
	TestFalse(TEXT("a free unit stays free"), Units[2]->bScriptBlocked);

	// A line still playing when the state is put back keeps its hold.
	Audio->Voices.FindOrAdd(Units[2]).BlockUntil = 1.0e9;
	Units[2]->bScriptBlocked = true;
	Units[2]->RestoreState(Loaded->Units[2]);
	TestTrue(TEXT("a playing line's hold outlives the restore"), Units[2]->bScriptBlocked);
	Audio->Voices.Reset();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopVoiceIdentityTest, "CursedLands.Coop.Architecture.VoiceIdentity",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopVoiceIdentityTest::RunTest(const FString& Parameters)
{
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("world"),World))return false;
    // DestroyActor notifies the world's net drivers when the replica is retired.
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        if (GEngine->GetWorldContextFromWorld(World)) GEngine->DestroyWorldContext(World);
        TestNull(TEXT("voice world is released"), GEngine->GetWorldContextFromWorld(World));
    };
    auto* Audio=UEIAudioSubsystem::Get(World);
    auto* Native=World->SpawnActor<AEIUnit>();
    auto* Remote=World->SpawnActor<AEICoopReplica>();
    if(!TestTrue(TEXT("native and presented actors"),Audio && Native && Remote))return false;
    for(AActor* Actor:TArray<AActor*>{Native,Remote})
    {
        auto& Voice=Audio->Voices.FindOrAdd(Actor);
        Voice.Until=1000;Voice.Code=ei::acks::SELECTED;
        Audio->Queue(Actor,ei::acks::SCENARIO,TEXT("queued.wav"));
        TestEqual(TEXT("urgent speech queues on either actor type"),Voice.Pending.Num(),1);
        Audio->Queue(Actor,ei::acks::MOVE,TEXT("dropped.wav"));
        TestEqual(TEXT("nonurgent speech does not stack"),Voice.Pending.Num(),1);
        Voice.Pending.Add({ei::acks::MOVE,TEXT("superseded.wav")});
        Audio->Queue(Actor,ei::acks::NO_PATH,TEXT("refused.wav"));
        TestFalse(TEXT("refusal removes obsolete queued movement"),Voice.Pending.ContainsByPredicate([](const auto& P){return P.Key==ei::acks::MOVE;}));
        Voice.Pending.Reset();Voice.Until=0;
        Voice.LastPlayed.Add(TEXT("repeat.wav"),World->GetTimeSeconds());
        Audio->Queue(Actor,ei::acks::SELECTED,TEXT("repeat.wav"));
    }
    TestEqual(TEXT("same repeat suppression for local and remote"),Audio->AcksRepeated,2);
    Native->bScriptBlocked=true;
    Audio->Voices.FindChecked(Native).BlockUntil=0;
    Audio->Voices.FindChecked(Remote).BlockUntil=0;
    Audio->TickVoices(1);
    TestFalse(TEXT("real scenario hold releases normally"),Native->bScriptBlocked);
    TestEqual(TEXT("remote actor expires without a simulation unit"),Audio->Voices.FindChecked(Remote).BlockUntil,-1.0);
    TestEqual(TEXT("independent voice identities"),Audio->Voices.Num(),2);
    TestNotNull(TEXT("the retiring replica has a world context"), GEngine->GetWorldContextFromWorld(Remote->GetWorld()));
    TestTrue(TEXT("retire the remote actor"), Remote->Destroy());
    Audio->TickVoices(2);
    TestEqual(TEXT("retired presentation drops voice queue"),Audio->Voices.Num(),1);
    return !HasAnyErrors();
}
#endif
