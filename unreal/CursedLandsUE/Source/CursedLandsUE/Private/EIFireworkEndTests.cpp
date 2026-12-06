#if WITH_DEV_AUTOMATION_TESTS
// AUD-e166ff6: the Fireworks end cue played over the burst wave that was still sounding. game.exe (0x68316d) plays
// end.wav and removes the sound object attached to the effect; Godot stops its player first. The burst a wave
// started is now kept and stopped before end.wav; an ending with no burst left (already gone) stops nothing.
#include "Components/AudioComponent.h"
#include "EISpells.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFireworkEndStopsBurstTest, "CursedLands.Campaign.Spells.FireworkEndStopsBurst",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFireworkEndStopsBurstTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	auto* Game = NewObject<UGameInstance>(GEngine);
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.OwningGameInstance = Game;
	Context.SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Spells = UEISpellSubsystem::Get(World);
	if (!TestNotNull(TEXT("spells"), Spells)) return false;

	UAudioComponent* Burst = NewObject<UAudioComponent>(World);
	UEISpellSubsystem::FFireworkSound Sounding;
	Sounding.Left = 0.01f;
	Sounding.WaveLeft = 5.0f;
	Sounding.Burst = Burst;
	UEISpellSubsystem::FFireworkSound Quiet = Sounding;
	Quiet.Burst = nullptr;  // no burst kept: its wave is gone
	Spells->FireworkSounds = {Sounding, Quiet};

	const int32 Ends = Spells->SoundEnds;
	Spells->FireworkSoundTick(0.1f);
	TestEqual(TEXT("both fireworks ended"), Spells->SoundEnds - Ends, 2);
	TestEqual(TEXT("both removed"), Spells->FireworkSounds.Num(), 0);
	// Before: 0, the burst played on under end.wav.
	TestEqual(TEXT("the sounding burst stopped before the end cue"), Spells->FireworkBurstsStopped, 1);
	return !HasAnyErrors();
}
#endif
