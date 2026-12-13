#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-e71294b: a unit's attack acknowledgements (the attack order 2 and the decision to attack 0x1c) and its
// animation's attack sound kept separate channels, so one could play over the other. Godot's game_sound.gd _ack_play
// (and the original's one attack handle, 534b60) skips these lines while the attack sound plays and lets a said line
// hold that channel, so the attack sound waits for it. Other lines do not use the channel.
#include "EIAudioSubsystem.h"
#include "EIFormats_audio.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAckAttackChannelTest, "CursedLands.Campaign.Audio.AttackLinesShareTheAttackChannel",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAckAttackChannelTest::RunTest(const FString& Parameters)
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
	AEIUnit* Unit = World->SpawnActor<AEIUnit>();
	if (!TestTrue(TEXT("audio and a unit"), Audio && Unit)) return false;
	ON_SCOPE_EXIT { Audio->Voices.Reset(); Audio->UnitStates.Reset(); };
	if (!TestTrue(TEXT("the game's acks are open"), Audio->EnsureOpen() && !Audio->AckTable.empty())) return false;
	// Two attack lines and one move line of the game's own voices, each a sample the mixer has.
	FString Attack, Decide, Move;
	for (const auto& [Section, Names] : Audio->AckTable.sets)
		for (const auto& [Name, Fields] : Names)
		{
			const auto Find = [&](int32 Code, FString& Out)
			{
				const std::vector<ei::acks::Line>* Lines = Out.IsEmpty() ? ei::acks::lines(Audio->AckTable, {Name}, Code) : nullptr;
				for (const ei::acks::Line& L : Lines ? *Lines : std::vector<ei::acks::Line>())
					if (Out.IsEmpty() && Audio->Sfx(UTF8_TO_TCHAR(L.wav.c_str()))) Out = UTF8_TO_TCHAR(L.wav.c_str());
			};
			Find(ei::acks::ATTACK, Attack);
			Find(ei::acks::DECIDE_TO_ATTACK, Decide);
			Find(ei::acks::MOVE, Move);
		}
	if (!TestTrue(TEXT("attack and move lines with samples"), !Attack.IsEmpty() && !Move.IsEmpty())) return false;
	const double Now = World->GetTimeSeconds();

	// The unit's attack sound plays: its attack line is not said over it (before: both played).
	UEIAudioSubsystem::FUnitVoice& Channel = Audio->UnitStates.FindOrAdd(Unit);
	Channel.AttackUntil = Now + 10.0;
	const int32 Played = Audio->AcksPlayed;
	Audio->Play(Unit, ei::acks::ATTACK, Attack);
	TestEqual(TEXT("the attack line waits out the attack sound"), Audio->AcksAttackBusy, 1);
	TestEqual(TEXT("nothing was said"), Audio->AcksPlayed, Played);
	if (!Decide.IsEmpty())
	{
		Audio->Play(Unit, ei::acks::DECIDE_TO_ATTACK, Decide);
		TestEqual(TEXT("so does the decision to attack"), Audio->AcksAttackBusy, 2);
	}
	// Another line is not on the attack channel.
	Audio->Play(Unit, ei::acks::MOVE, Move);
	TestEqual(TEXT("a move line is said over the attack sound"), Audio->AcksPlayed, Played + 1);
	TestEqual(TEXT("and is not counted busy"), Audio->AcksAttackBusy, Decide.IsEmpty() ? 1 : 2);

	// A said attack line holds the channel: the attack sound's gate (voiceWaits on AttackUntil) waits for it.
	AEIUnit* Fresh = World->SpawnActor<AEIUnit>();
	if (!TestNotNull(TEXT("a second unit"), Fresh)) return false;
	Audio->Play(Fresh, ei::acks::ATTACK, Attack);
	const UEIAudioSubsystem::FUnitVoice* Held = Audio->UnitStates.Find(Fresh);
	const UEIAudioSubsystem::FVoice* Said = Audio->Voices.Find(Fresh);
	TestTrue(TEXT("the line was said"), Said && Said->Until > Now);
	TestTrue(TEXT("it holds the attack channel until it ends (before: the channel stayed free)"),
		Held && Said && Held->AttackUntil == Said->Until && ei::unitsound::voiceWaits(Now, Held->AttackUntil));
	TestTrue(TEXT("a unit first entered by its line starts its frames silently"), Held && Held->bFar);
	return !HasAnyErrors();
}
// AUD-94235da: game_sound.gd _ack_play compares only the unit's last line, so A, B, A plays the second A; the same line
// again at once is still the repeat the 5 s filter drops.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIVoiceLastLineTest, "CursedLands.Campaign.Audio.RepeatFilterKeepsTheLastLine",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIVoiceLastLineTest::RunTest(const FString& Parameters)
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
	// Two different move lines of the game's own voices, each a sample the mixer has.
	TArray<FString> Lines;
	for (const auto& [Section, Names] : Audio->AckTable.sets)
		for (const auto& [Name, Fields] : Names)
		{
			const std::vector<ei::acks::Line>* Found = Lines.Num() < 2 ? ei::acks::lines(Audio->AckTable, {Name}, ei::acks::MOVE) : nullptr;
			for (const ei::acks::Line& L : Found ? *Found : std::vector<ei::acks::Line>())
			{
				const FString Wav = UTF8_TO_TCHAR(L.wav.c_str());
				if (Lines.Num() < 2 && !Lines.Contains(Wav) && Audio->Sfx(Wav)) Lines.Add(Wav);
			}
		}
	if (!TestEqual(TEXT("two different move lines with samples"), Lines.Num(), 2)) return false;
	const FString& A = Lines[0];
	const FString& B = Lines[1];
	const int32 Played = Audio->AcksPlayed, Repeated = Audio->AcksRepeated;
	Audio->Play(Unit, ei::acks::MOVE, A);
	Audio->Play(Unit, ei::acks::MOVE, B);
	Audio->Play(Unit, ei::acks::MOVE, A);
	TestEqual(TEXT("A, B, A: all three are said (before: the second A was dropped)"), Audio->AcksPlayed, Played + 3);
	TestEqual(TEXT("and none is counted as a repeat"), Audio->AcksRepeated, Repeated);
	// Control: the same line straight after itself is the repeat the filter exists for.
	Audio->Play(Unit, ei::acks::MOVE, A);
	TestEqual(TEXT("A, A: the second is a repeat"), Audio->AcksRepeated, Repeated + 1);
	TestEqual(TEXT("and is not said"), Audio->AcksPlayed, Played + 3);
	return !HasAnyErrors();
}

#endif
