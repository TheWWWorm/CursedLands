#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "EIFormats_music.h"
#include "EIMusicSubsystem.generated.h"

class UAudioComponent;
class USoundWaveProcedural;
struct FEIMusicStream;

// Music (game/music_system.gd MusicSystem, GameSound's zone and combat
// rules): ei::music::System decides what plays; this subsystem is its deck.
// A track is read from stream/<name>.mp3 and decoded on a worker thread with
// the engine's MP3 decoder (dr_libs FMP3Decoder) into 16-bit PCM, then fed
// to a procedural sound wave (Music sound group) in chunks as the mixer asks
// for them, so the play position is known to the sample for the streamsn.reg
// markers. Without an audio device (-nosound) the position advances with
// real time instead, so the rules still run.
//
// The zone mode starts with the play map (allod from map.txt, CalmDungeon in
// a cave), held until world tick 90 or combat. The combat flag is 2 while a
// living unit the party sees (or a party unit) attacks (GameSound._hostile_act).
UCLASS()
class CURSEDLANDSUE_API UEIMusicSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UEIMusicSubsystem* Get(const UObject* WorldContext);
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEIMusicSubsystem, STATGROUP_Tickables); }
	virtual void Deinitialize() override;
	// PAR-7f714db: the music plays on in a pause (game_sound.gd's music_system runs always).
	virtual bool IsTickableWhenPaused() const override { return true; }

	// Script PlayMusic.
	void PlayForced(const FString& Track, int64 At = 0);
	// The script's forced track while it still plays, else empty; DeckPosition() is where (AUD-5c5594f).
	FString ForcedPlaying() const;
	// GameSound._dialogue_tick: a conversation starts (fade out) or ends (back in).
	void Conversation(bool bTalking);
	// GameSound._screens: the trade / camp screen opened (Constructor music) or closed (the zone rules), CL-168.
	void ShopScreen(bool bOpen);
	int32 ShopSwitches = 0;
	// GameSound "travel" / "travel_close": the open global map silences the music, "Stay here" restarts the zone
	// rules (ei::music::System::travelMap, AUD-5f52e94). Tick reads every seat's own map actor.
	void TravelMap(bool bOpen);
	int32 MapSilences = 0, MapReturns = 0;
	int32 FadeOuts = 0, FadeIns = 0;
	const ei::music::System& Rules() const { return Music; }
	// An MP3 decoded to interleaved 16-bit PCM (also speech.res lines).
	static bool DecodeMp3(const TArray<uint8>& Data, TArray<int16>& OutPcm, int32& OutChannels, int32& OutRate);

	// Smoke counters.
	int32 TracksFailed = 0;  // decodes that failed after the start (AUD-697f911)
	int32 TracksStarted = 0, TracksMissing = 0, Decodes = 0, CombatTicks = 0, WorldTicks = 0, Ends = 0, Seeks = 0;
	float DecodedSeconds = 0.0f;
	bool bVirtual = false;
	bool bMoviePaused = false;  // a movie holds the music; a track that finishes decoding meanwhile starts paused (AUD-9069137)
	FString StartedTracks;  // in order, space separated
	int32 CombatFlag = 0;
	int32 CombatSamples = 0;  // ComputeCombatFlag calls of the world ticks: one a frame (AUD-35f8f9f)
	int32 ComputeCombatFlag() const;
	// ai.gd _player_in_combat(p): whether the player owning `Runner` is in combat (flag 2). Campaign and campaign
	// co-op share every party member's eyes (the world flag); in LMP only that player's own units and what they see
	// count (Port audit AUD-8f4d7b0: one player's fight stopped free running for everyone).
	bool PlayerInCombat(const class AEIUnit& Runner) const;
	// GameSound._player_combat_flag(p): player Owner's flag (0 or 2) for its music, its units' Bored lines and its
	// guest view (PAR-3b115c9: under LMP every player had the host's one pooled flag).
	int32 CombatFlagFor(int64 Owner) const;
	// The rule: outside LMP the shared sampled flag; under LMP that player's own (OwnInCombat).
	static int32 CombatFlagOf(const UWorld* World, bool bLmp, int32 SharedFlag, int64 Owner, TFunctionRef<int64(const class AEIUnit*)> CommanderOf);
	// The LMP rule: a living unit of `Owner` (CommanderOf) attacks, or one its living units see attacks.
	static bool OwnInCombat(const UWorld* World, int64 Owner, TFunctionRef<int64(const class AEIUnit*)> CommanderOf);

	// The deck (ei::music::Deck) over a procedural wave.
	bool DeckPlaying() const;
	int64 DeckPosition() const;
	bool DeckStart(const FString& Track, float& OutRate);
	void DeckStop();
	void DeckSeekStart();
	void DeckSeek(int64 At);
	void DeckVolume(float Linear);
	// A movie plays (UEIMovieSubsystem): the track holds where it is until it ends.
	void MoviePause(bool bPause);

private:
	friend class FEIMusicTrackExistsTest;
	friend class FEIMusicFadeEndTest;
	friend class FEIMusicCatchUpSampleTest;
	friend class FEIPausedMusicTest;  // CursedLands.Campaign.Music.PlaysOnInAPause (PAR-7f714db)
	double LastRealTime = -1.0;
	bool EnsureOpen();
	// The world ticks (55 ms) a frame of DeltaTime owes: the combat flag and the zone rules.
	void WorldTicksFor(float DeltaTime);
	void StartPlayback();

	struct FDeckAdapter : ei::music::Deck
	{
		UEIMusicSubsystem* Owner = nullptr;
		bool playing() const override;
		int64_t position() const override;
		bool start(const std::string& Track, float& Rate) override;
		void stop() override;
		void seekStart() override;
		void seek(int64_t Samples) override;
		void setVolume(float V) override;
	};
	TUniquePtr<FDeckAdapter> Adapter;
	ei::music::System Music;
	bool bOpened = false, bZone = false;
	bool bShopWas = false;
	int32 ArenaBoard = -1, ArenaRound = -1, ArenaWave = -1;
	bool bArenaVictory = false;
	double TickAcc = 0.0;
	float Volume = 1.0f;
	FString Loading;  // the track being decoded
	TSharedPtr<FEIMusicStream> Stream;
	int64 PendingSeek = 0;  // a seek before the track finished decoding
	double VirtualAt = 0.0;  // -nosound: the position in samples
	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> Component;
	UPROPERTY(Transient)
	TObjectPtr<USoundWaveProcedural> Wave;
};
