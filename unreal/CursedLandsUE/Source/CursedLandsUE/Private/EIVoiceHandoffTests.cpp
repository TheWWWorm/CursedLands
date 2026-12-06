#if WITH_DEV_AUTOMATION_TESTS
// AUD-5953ee8: a scenario line queued behind a unit's playing line started on the first frame after that line ended.
// Godot's queue (game_sound.gd _ack_tick) gives the line at the front a three-tick countdown first, so a queued line
// starts 165 ms after the one before it at normal speed. A line said to a silent unit still starts at once.
#include "EIAudioSubsystem.h"
#include "EIFormats.h"
#include "EIFormats_audio.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIVoiceHandoffTest, "CursedLands.Campaign.Audio.QueuedLineWaitsThreeTicks",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIVoiceHandoffTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
	AEIUnit* Unit = World->SpawnActor<AEIUnit>();
	if (!TestTrue(TEXT("audio and a unit"), Audio && Unit)) return false;
	ON_SCOPE_EXIT { Audio->Voices.Reset(); };

	// The unit says a line until 1 s; a scenario line queues behind it.
	auto& Voice = Audio->Voices.FindOrAdd(Unit);
	Voice.Until = 1000.0;
	Voice.Code = ei::acks::SELECTED;
	Audio->Queue(Unit, ei::acks::SCENARIO, TEXT("queued.wav"));
	if (!TestEqual(TEXT("the scenario line queues"), Voice.Pending.Num(), 1)) return false;
	Voice.Until = 1.0;
	const double Tick = double(ei::play::LogicTick);
	Audio->TickVoices(1.0);
	TestEqual(TEXT("when the line ends, the next waits (before: it started at once)"), Voice.Pending.Num(), 1);
	Audio->TickVoices(1.0 + 2.9 * Tick);
	TestEqual(TEXT("still waiting after two ticks and more"), Voice.Pending.Num(), 1);
	Audio->TickVoices(1.0 + 3.0 * Tick + 1e-6);
	AddInfo(FString::Printf(TEXT("queued line started at +%.0f ms"), 3.0 * Tick * 1000.0));
	TestEqual(TEXT("three ticks after the line before it, it starts"), Voice.Pending.Num(), 0);
	TestEqual(TEXT("and the countdown is reset"), Voice.NextAt, -1.0);

	// A silent unit: the line is not queued, it starts at once (the empty-queue control).
	AEIUnit* Silent = World->SpawnActor<AEIUnit>();
	if (!TestNotNull(TEXT("a silent unit"), Silent)) return false;
	Audio->Queue(Silent, ei::acks::SCENARIO, TEXT("now.wav"));
	const auto* Quiet = Audio->Voices.Find(Silent);
	TestTrue(TEXT("no line waits for a silent unit"), Quiet && Quiet->Pending.IsEmpty() && Quiet->NextAt < 0.0);
	return !HasAnyErrors();
}
#endif
