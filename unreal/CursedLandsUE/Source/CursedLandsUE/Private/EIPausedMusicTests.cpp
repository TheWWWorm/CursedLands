#if WITH_DEV_AUTOMATION_TESTS
// PAR-7f714db: the music subsystem did not tick in a pause and its stream was a world sound, held by the pause: the
// track stopped, and its fades, loop point and switch points waited for the game. game_sound.gd runs the music's frame
// rules always and holds only the world ticks (the combat flag, the zone's hold). The port now does the same.
#include "EIFormats_music.h"
#include "EIGameData.h"
#include "EIMusicSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
struct FStubDeck : ei::music::Deck
{
	bool bOn = false;
	bool playing() const override { return bOn; }
	int64_t position() const override { return 0; }
	bool start(const std::string&, float& Rate) override { Rate = 44100.f; return bOn = true; }
	void stop() override { bOn = false; }
	void seekStart() override {}
	void setVolume(float) override {}
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPausedMusicTest, "CursedLands.Campaign.Music.PlaysOnInAPause",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPausedMusicTest::RunTest(const FString& Parameters)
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
	UEIMusicSubsystem* Music = World->GetSubsystem<UEIMusicSubsystem>();
	if (!TestTrue(TEXT("the music opens"), Music && Music->EnsureOpen())) return false;
	TestTrue(TEXT("it ticks in a pause (before: it did not)"), Music->IsTickableWhenPaused());
	FStubDeck Deck;
	ei::music::Deck* const WasDeck = Music->Music.deck;
	Music->Music.deck = &Deck;
	Music->Music.exists = [](const std::string&) { return true; };
	ON_SCOPE_EXIT { Music->Music.setNone(); Music->Music.deck = WasDeck; };
	Music->Music.setZone("gipat", false);
	Music->Music.hold = false;
	Music->bZone = true;
	Music->Music.playForced("victory");
	if (!TestTrue(TEXT("a track plays"), Deck.bOn)) return false;

	// The game pauses and a conversation fades the music out.
	World->GetWorldSettings()->SetPauserPlayerState(World->SpawnActor<APlayerState>());
	if (!TestTrue(TEXT("the world is paused"), World->IsPaused())) return false;
	Music->Tick(0.0f);  // takes the real clock
	Music->Conversation(true);
	const float Before = Music->Rules().fade();
	const int32 Ticks = Music->WorldTicks;
	World->RealTimeSeconds += 0.45;
	Music->Tick(0.0f);
	TestTrue(TEXT("the fade runs on real time in the pause (before: held until the game resumed)"), Music->Rules().fade() < Before);
	TestEqual(TEXT("the world ticks wait for the game"), Music->WorldTicks, Ticks);
	// AUD-581ab0d: a cue that arrives before the zone music starts plays when it does; an abandoned world's cue does not.
	World->GetWorldSettings()->SetPauserPlayerState(nullptr);
	Music->Music.setNone();
	Deck.bOn = false;
	Music->PlayForced(TEXT("victory"));
	TestFalse(TEXT("outside the zone mode nothing plays yet"), Deck.bOn);
	Music->Music.setZone("gipat", false);
	TestTrue(TEXT("the kept track starts with the zone music (before: it was lost)"), Deck.bOn);
	TestEqual(TEXT("it is the script's forced track"), Music->ForcedPlaying(), FString(TEXT("victory")));
	Music->Music.setNone();
	Deck.bOn = false;
	Music->PlayForced(TEXT("victory"));
	Music->Music.setNone();  // the world it was meant for is gone
	Music->Music.setZone("gipat", false);
	TestFalse(TEXT("a cue from an abandoned world does not play in the next"), Deck.bOn);
	return !HasAnyErrors();
}

namespace
{
struct FVolumeDeck : ei::music::Deck
{
	bool bOn = false;
	float Volume = 1.0f;
	bool playing() const override { return bOn; }
	int64_t position() const override { return 0; }
	bool start(const std::string&, float& Rate) override { Rate = 44100.f; return bOn = true; }
	void stop() override { bOn = false; }
	void seekStart() override {}
	void setVolume(float V) override { Volume = V; }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMusicFadeEndTest, "CursedLands.Campaign.Music.ConversationFadeReachesTheDeck",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMusicFadeEndTest::RunTest(const FString& Parameters)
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
	UEIMusicSubsystem* Music = World->GetSubsystem<UEIMusicSubsystem>();
	if (!TestTrue(TEXT("the music opens"), Music && Music->EnsureOpen())) return false;
	FVolumeDeck Deck;
	ei::music::Deck* const WasDeck = Music->Music.deck;
	Music->Music.deck = &Deck;
	Music->Music.exists = [](const std::string&) { return true; };
	ON_SCOPE_EXIT { Music->Music.setNone(); Music->Music.deck = WasDeck; };
	Music->Music.setZone("gipat", false);
	Music->Music.hold = false;
	Music->bZone = true;
	Music->Music.playForced("victory");
	if (!TestTrue(TEXT("a track plays"), Deck.bOn)) return false;
	Music->Tick(0.0f);  // takes the real clock
	Music->Conversation(true);
	for (int32 I = 0; I < 200 && Music->Rules().fade() > 0.0f; ++I)
	{
		Music->Tick(0.45f);
	}
	if (!TestEqual(TEXT("the conversation's fade has run out"), Music->Rules().fade(), 0.0f)) return false;
	TestEqual(TEXT("the deck holds the same silence (before: the last gain before the end, above zero)"), Deck.Volume, 0.0f);
	return !HasAnyErrors();
}
#endif
