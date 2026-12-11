#if WITH_DEV_AUTOMATION_TESTS
// PAR-63936ce: orders given while the game is paused lost their acknowledgements. The voice queue timed its lines on
// world time, which stops in a pause, so once a unit had said one line its "speaking" never ended until the game
// resumed: an ordinary order's line was dropped and an urgent one held. The queue now keeps time through a pause, as
// the original's sound manager does; the world stays paused.
#include "EIAudioSubsystem.h"
#include "EIFormats_audio.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPausedAckTest, "CursedLands.Campaign.Audio.PausedOrdersAreAnswered",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPausedAckTest::RunTest(const FString& Parameters)
{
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
	AEIUnit* Unit = World->SpawnActor<AEIUnit>();
	if (!TestTrue(TEXT("audio and a unit"), Audio && Unit)) return false;
	ON_SCOPE_EXIT { Audio->Voices.Reset(); Audio->UnitStates.Reset(); };
	if (!TestTrue(TEXT("the game's acks are open"), Audio->EnsureOpen() && !Audio->AckTable.empty())) return false;
	// Two different move lines of one voice, each a sample the mixer has.
	FString A, B;
	for (const auto& [Section, Names] : Audio->AckTable.sets)
		for (const auto& [Name, Fields] : Names)
		{
			if (!B.IsEmpty()) break;
			const std::vector<ei::acks::Line>* Lines = ei::acks::lines(Audio->AckTable, {Name}, ei::acks::MOVE);
			FString First, Second;
			for (const ei::acks::Line& L : Lines ? *Lines : std::vector<ei::acks::Line>())
			{
				const FString Wav = UTF8_TO_TCHAR(L.wav.c_str());
				if (!Audio->Sfx(Wav)) continue;
				if (First.IsEmpty()) First = Wav;
				else if (Wav != First && Second.IsEmpty()) Second = Wav;
			}
			if (!Second.IsEmpty()) { A = First; B = Second; }
		}
	if (!TestTrue(TEXT("two move lines with samples"), !A.IsEmpty() && !B.IsEmpty())) return false;
	const double Seconds = Audio->Sfx(A)->seconds();

	// The game is paused; the unit answers an order.
	World->GetWorldSettings()->SetPauserPlayerState(World->SpawnActor<APlayerState>());
	if (!TestTrue(TEXT("the world is paused"), World->IsPaused())) return false;
	const double WorldAt = World->GetTimeSeconds();
	Audio->Tick(0.0f);
	const int32 Played = Audio->AcksPlayed, Dropped = Audio->AcksDropped;
	Audio->Queue(Unit, ei::acks::MOVE, A);
	TestEqual(TEXT("the first order is answered in the pause"), Audio->AcksPlayed, Played + 1);
	// The line ends in real time while the game stays paused, then the next order comes.
	World->RealTimeSeconds += Seconds + 0.5;
	Audio->Tick(0.0f);
	Audio->Queue(Unit, ei::acks::MOVE, B);
	TestEqual(TEXT("the next order is answered too (before: dropped, the first line never ended)"), Audio->AcksPlayed, Played + 2);
	TestEqual(TEXT("nothing dropped"), Audio->AcksDropped, Dropped);
	TestEqual(TEXT("the world stayed paused"), World->GetTimeSeconds(), WorldAt);
	return !HasAnyErrors();
}
#endif
