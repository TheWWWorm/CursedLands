#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "EIFormats_bink.h"
#include "EIMovieSubsystem.generated.h"

class FJsonObject;
class SEIMovieView;
class UAudioComponent;
class UTexture2D;

// Cutscenes (ui/movie_player.gd MoviePlayer and Session's movie queue): script
// PlayMovie and the dcity movie on entering bz3g. movies/<name>.bik is decoded
// by ei::bink (bit-exact with FFmpeg) frame by frame on the game thread
// (about 1 ms a frame) into a BGRA texture shown letterboxed on black over
// everything (a Slate widget); its sound track is decoded at once and played
// as a 2D sound. The original plays a movie in a modal loop, so the world
// pauses (and the music with it) until the movie ends or Esc / Space skips it;
// a zone change the script asked for meanwhile waits for the end. A movie
// asked for while one plays waits its turn (Session._movie_queue).
//
// Smoke runs (-EIPlayLog) end movies at once, as the remake's tools do,
// unless -EIPlayMovies (script calls play) or -EIPlayMovie=<name> (played at
// 30 % of the run) is given; -EIPlayMovieSkip=<s> presses Esc after that much
// of the movie, -EIPlayMovieShot=<s>[,<s>...] takes screenshots with the UI.
// -EIPlayMovieShotName=<name> limits the captures to that film.
UCLASS()
class CURSEDLANDSUE_API UEIMovieSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	// The film's bytes: a mounted mod's "movies" override of <name>.bik first (GitHub #141), else the game's
	// Movies folder. From: the path read (smoke and the mods' test driver).
	static std::vector<uint8_t> ReadMovie(class UEIGameDataSubsystem& Data, const FString& Name, FString* From = nullptr);
	static UEIMovieSubsystem* Get(const UObject* WorldContext);
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// Session.broadcast "movie": `Name` in any case, with or without ".bik".
	void Play(const FString& Name);
	// MoviePlayer.stop: the movie ends now (Esc / Space).
	void Skip();
	bool IsPlaying() const { return bPlaying; }
	// Co-op (Session._movie_ev): a guest plays the host's movie `Serial` without
	// pausing its world and acknowledges its end ("movie_done"); the host's
	// "movie_release" ends it. The host keeps its world paused after its own
	// movie until every guest acknowledged (ReleaseHold).
	void PlayRemote(const FString& Name, int64 Serial);
	void ReleaseRemote(int64 Serial);
	void ReleaseHold();
	bool IsHeld() const { return bHeld; }
	// Port audit AUD-40a5599 (session.gd save_game -> _movie_saves): a save asked for while the host holds its
	// guests' film waits, one per slot (the last name), and is written after the release and the films queued
	// behind it; a map load drops it (_cancel_movie). True when the save was deferred.
	bool DefersSave(const FString& Slot, const FString& Name);
	int32 SavesDeferred = 0, DeferredSavesWritten = 0;
	// Writes a deferred save; by default the world's AEIPlayGameMode::SaveToSlot (tests replace it).
	TFunction<void(const FString& Slot, const FString& Name)> WriteDeferredSave;
	// A map load (PreLoadMap): the film, its queue and its list callback belong to the world that is going.
	void EndForLevelChange();
	int32 LevelChangeStops = 0;
	int64 RemoteSerial = -1;
	int32 RemoteAcks = 0, Holds = 0, Releases = 0;
	// movie_player.gd wait_for_peers: a co-op film that ended here (a guest's acknowledged copy, the host's hold)
	// leaves "Waiting for other players..." up until its release; a guest keeps the serial it waits on.
	bool IsWaitingForPeers() const { return bWaitingPeers; }
	int64 WaitSerial = -1;
	int32 PeerWaits = 0;
	// MovieSequence: the movies in turn, then OnDone (at once when none plays).
	// bLocal: this viewer's films only (the credits outro), not a co-op movie for the session.
	void PlayList(const TArray<FString>& InNames, TFunction<void()> OnDone, bool bLocal = false);
	// CreditsPanel's background (MoviePlayer.loop / silent): the movie over and
	// over without its sound, under the widgets above it, until StopLoop.
	bool PlayLoop(const FString& Name);
	void StopLoop();
	bool IsLooping() const { return bPlaying && bLoop; }
	int32 Loops = 0;
	void Fields(FJsonObject& J) const;

	// Smoke counters.
	int32 Requested = 0, Played = 0, Finished = 0, Skipped = 0, Unplayed = 0, Queued = 0;
	int32 FramesDecoded = 0, FramesShown = 0, FramesCut = 0, DecodeErrors = 0, TravelHeld = 0, WorldPauses = 0, Shots = 0;
	// LDP-e42b6a8: frames a late tick never showed and the longest gap between two ticks, over the process's films.
	int32 FramesLate = 0;
	float TickGapMaxMs = 0.0f;
	double LastTickAt = 0.0;
	int32 Width = 0, Height = 0, FrameCount = 0, AudioSamples = 0, AudioRate = 0, AudioChannels = 0;
	// The sound track's packets decoded so far, and those decoded before the first frame (AUD-be158a4).
	int32 AudioFrames = 0, AudioStartFrames = 0;
	float Fps = 0.0f, DecodeMs = 0.0f, AudioDecodeMs = 0.0f, ShownSeconds = 0.0f;
	FString Current, Names, LastUnplayed, LastError;
	bool bSmokeMovies = false;

private:
	friend class FEIMovieQueueTest;  // CursedLands.Development.Movies.MissingQueue
	friend class FEIMovieLevelChangeTest;  // CursedLands.Development.Movies.LevelChange
	friend class FEIMovieSkipButtonTest;  // CursedLands.Development.Movies.SkipButton
	friend class FEIMoviePeerWaitTest;  // CursedLands.Development.Movies.PeerWait
	friend class FEICoopPresentationHoldTest;  // CursedLands.Coop.Session.PresentationHold
	friend class FEIMovieSkipAudioTest;  // CursedLands.Development.Movies.SkipReleasesAudio
	friend class FEIMovieUploadPoolTest;  // CursedLands.Development.Movies.UploadReusesBuffers
	friend class FEIMovieStreamedSoundTest;  // CursedLands.Development.Movies.SoundTrackStreamsAhead
	friend class FEIMovieLoopFoldTest;  // CursedLands.Development.Movies.LoopFoldsALongStall
	friend class FEIMovieTruncatedFrameTest;  // CursedLands.Development.Movies.CutFramesAreNotShown
	// The film's sound track decoder, fed packet by packet ahead of the picture (ei::bink::audioFramesDue).
	TUniquePtr<ei::bink::Audio> AudioTrack;
	// Decodes and queues the sound track's packets due with frame Shown on screen.
	void PumpAudio(int32 Shown);
	TUniquePtr<ei::bink::Movie> Movie;
	TSharedPtr<SEIMovieView> View;
	UPROPERTY()
	TObjectPtr<UTexture2D> Texture;
	UPROPERTY()
	TObjectPtr<UAudioComponent> Sound;
	// Its decoded track (EIAudioRetain holds it): let go at the mixer's grace when the film ends (AUD-4f740c3).
	TWeakObjectPtr<class USoundWaveProcedural> SoundWave;
	TArray<FString> Queue;
	// The frames' upload buffers (AUD-0541758): the picture is converted straight into one the render thread gives back
	// when it has copied it, instead of a fresh allocation and copy of the whole frame each time (EIMovieSubsystem.cpp).
	TSharedPtr<struct FEIMovieUploadPool, ESPMode::ThreadSafe> UploadPool;
	FTSTicker::FDelegateHandle TickHandle;
	FDelegateHandle PreLoadMapHandle;
	TWeakObjectPtr<UWorld> PausedWorld;
	double StartedAt = 0.0;
	int32 Decoded = -1, ShotsTaken = 0;
	bool bPlaying = false, bSkipSent = false, bLoop = false, bHeld = false, bReleasing = false, bWaitingPeers = false;
	bool bMusicHeld = false;
	bool bLocalList = false;  // the running PlayList is not broadcast  // this copy holds the music's mute (movie_audio_acquire)
	void WaitForPeers();
	void EndPeerWait();
	void Continue();
	void AckRemote();
	TFunction<void()> ListDone;
	void MaybeListDone();
	TMap<FString, FString> DeferredSaves;  // slot -> save name
	void WriteDeferredSaves();
	void OnPreLoadMap(const FString& MapName);
	// Smoke: the run's log (screenshots beside it), the Esc time, the shot times.
	FString PlayLog, ShotMovie;
	float SkipAt = -1.0f;
	float WaitShotAt = -1.0f;  // -EIPlayMovieWaitShot: the waiting overlay after the smoke's skip, shot after this long
	TArray<float> ShotAt;

	bool Start(const FString& Name);
	void Finish(bool bSkipped);
	bool TickMovie(float DeltaTime);
	void Upload();
	void PauseWorld(bool bPause);
};
