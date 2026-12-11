#if WITH_DEV_AUTOMATION_TESTS
// PAR-8f8eb12: a script "say" went through two wrappers of ScenarioLine. The host's (SayScenario) said nothing for
// a speaker that had fallen, and a guest's (SayRemote) said the line and showed its text, so the seats disagreed.
// Godot has one function on every peer and no life gate (session.gd _say, game_sound.gd say: the unit only has to
// exist). Both seats now call the one UEIAudioSubsystem::SayScenario: the host with its unit, a guest with the
// speaker's shown actor. A fallen speaker says its line on both.
#include "EIAudioSubsystem.h"
#include "EICoopReplica.h"
#include "EIFormats_audio.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISayFallenSpeakerTest, "CursedLands.Coop.Audio.ScriptSayIsOneFunctionOnEverySeat",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISayFallenSpeakerTest::RunTest(const FString& Parameters)
{
	// An isolated world on the running game's instance, whose game data holds the acks and the voice samples.
	UGameInstance* Game = nullptr;
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	for (const auto& Context : GEngine->GetWorldContexts())
		if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db)
		{
			Game = Context.World()->GetGameInstance();
			break;
		}
	if (!TestNotNull(TEXT("a game with its data open"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIUnit* Unit = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
	AEICoopReplica* Replica = World->SpawnActor<AEICoopReplica>(FVector(300, 0, 0), FRotator::ZeroRotator, Spawn);
	if (!TestTrue(TEXT("audio, a host unit and a guest replica"), Audio && Unit && Replica)) return false;
	ON_SCOPE_EXIT { Audio->Voices.Reset(); Audio->UnitStates.Reset(); };
	if (!TestTrue(TEXT("the game's acks are open"), Audio->EnsureOpen() && !Audio->AckTable.empty())) return false;

	// A Scenario line of the game's own voices whose sample the mixer has.
	FString Prototype, Id;
	for (const auto& [Section, Names] : Audio->AckTable.sets)
		for (const auto& [Name, Fields] : Names)
		{
			const std::vector<ei::acks::Line>* Lines = Id.IsEmpty() ? ei::acks::lines(Audio->AckTable, {Name}, ei::acks::SCENARIO) : nullptr;
			for (const ei::acks::Line& L : Lines ? *Lines : std::vector<ei::acks::Line>())
				if (Id.IsEmpty() && !L.id.empty() && Audio->Sfx(UTF8_TO_TCHAR(L.wav.c_str())))
				{
					Prototype = UTF8_TO_TCHAR(Name.c_str());
					Id = UTF8_TO_TCHAR(L.id.c_str());
				}
		}
	if (!TestFalse(TEXT("a Scenario line with a sample"), Id.IsEmpty())) return false;

	// The speaker has fallen. The host says its line through its unit (before: nothing, and no text).
	Unit->Prototype = Prototype;
	Unit->Kill();
	if (!TestFalse(TEXT("the speaker has fallen"), Unit->IsAlive())) return false;
	const int32 Said = Audio->ScenarioSaid;
	const FString Host = UEIAudioSubsystem::SayScenario(Unit, Unit, Unit->Prototype, Id, false);
	TestEqual(TEXT("the host says the fallen speaker's line"), Host, Id);
	TestTrue(TEXT("through the speaker's own queue"), Audio->Voices.Contains(Unit));
	// A guest says the same line through the speaker's shown actor, by the same function.
	const FString Guest = UEIAudioSubsystem::SayScenario(World, Replica, Prototype, Id, false);
	TestEqual(TEXT("a guest says the same line"), Guest, Host);
	TestTrue(TEXT("through the replica's queue"), Audio->Voices.Contains(Replica));
	TestEqual(TEXT("both seats counted the line"), Audio->ScenarioSaid, Said + 2);
	// A line the record lacks is nothing on either seat.
	TestTrue(TEXT("a missing line is empty"), UEIAudioSubsystem::SayScenario(Unit, Unit, Prototype, TEXT("par8f8eb12-none"), false).IsEmpty());
	return !HasAnyErrors();
}
#endif
