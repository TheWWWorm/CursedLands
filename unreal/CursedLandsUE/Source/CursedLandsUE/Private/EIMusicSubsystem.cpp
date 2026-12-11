#include "EIMusicSubsystem.h"
#include "EIAudioRetain.h"
#include "EIArenaGameMode.h"
#include "EIMenuGameMode.h"
#include "EIPlayGameMode.h"
#include "Misc/Paths.h"
#include "EIArenaState.h"

#include "AudioDevice.h"
#include "Async/Async.h"
#include "Components/AudioComponent.h"
#include "EIDaylightSubsystem.h"
#include "EICamp.h"
#include "EIGameData.h"
#include "EITravelMap.h"
#include "EIOptions.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopCommandFacade.h"
#include "EILmp.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/FileHelper.h"
#include "Sound/SoundWaveProcedural.h"

#if WITH_DR_LIBS_MP3
#include "dr_libs_mp3decoder.h"
#endif

#include "EIFormats_musicfeed.h"
#include <atomic>

// A decoded track and the feed cursor the audio thread advances.
struct FEIMusicStream
{
	FString Track;
	TArray<int16> Pcm;  // interleaved
	int32 Channels = 2;
	int32 Rate = 44100;
	ei::music::FeedCursor Cursor;  // frames fed; only the audio callback moves it, a seek is posted (AUD-429492c)
	std::atomic<bool> Ended{false};
	std::atomic<bool> Ready{false};
	int64 Frames() const { return Channels > 0 ? Pcm.Num() / Channels : 0; }
};

bool UEIMusicSubsystem::FDeckAdapter::playing() const { return Owner->DeckPlaying(); }
int64_t UEIMusicSubsystem::FDeckAdapter::position() const { return Owner->DeckPosition(); }
bool UEIMusicSubsystem::FDeckAdapter::start(const std::string& Track, float& Rate) { return Owner->DeckStart(UTF8_TO_TCHAR(Track.c_str()), Rate); }
void UEIMusicSubsystem::FDeckAdapter::stop() { Owner->DeckStop(); }
void UEIMusicSubsystem::FDeckAdapter::seekStart() { Owner->DeckSeekStart(); }
void UEIMusicSubsystem::FDeckAdapter::seek(int64_t Samples) { Owner->DeckSeek(Samples); }
void UEIMusicSubsystem::FDeckAdapter::setVolume(float V) { Owner->DeckVolume(V); }

namespace
{
// stream/<name>.mp3 decoded to 16-bit PCM.
bool DecodeTrack(const TArray<uint8>& Data, FEIMusicStream& Out)
{
	return UEIMusicSubsystem::DecodeMp3(Data, Out.Pcm, Out.Channels, Out.Rate);
}
}  // namespace

// FMP3Decoder: one MPEG frame per call.
bool UEIMusicSubsystem::DecodeMp3(const TArray<uint8>& Data, TArray<int16>& OutPcm, int32& OutChannels, int32& OutRate)
{
#if WITH_DR_LIBS_MP3
	FMP3Decoder Decoder;
	FMP3Decoder::FFrameInfo Info;
	TArray<float> Frame;
	Frame.SetNumUninitialized(1152 * 2 * 2);
	int32 Offset = 0;
	// AUD-306f823: the samples are reserved from the first frame's size and the bytes left (about 2.2 times the
	// decoded size was reserved before, from 12 samples per byte), and trimmed if a variable-rate file overshoots.
	bool bReserved = false;
	while (Offset < Data.Num())
	{
		const int Samples = Decoder.Decode(&Info, Frame.GetData(), Frame.Num(), Data.GetData() + Offset, Data.Num() - Offset);
		if (Info.NumFrameBytes <= 0)
		{
			break;
		}
		Offset += Info.NumFrameBytes;
		if (Samples <= 0 || Info.NumChannels <= 0)
		{
			continue;  // a tag or a frame the decoder skipped
		}
		OutChannels = Info.NumChannels;
		OutRate = Info.SampleRate;
		if (!bReserved)
		{
			bReserved = true;
			const int64 Left = int64(Data.Num()) - (Offset - Info.NumFrameBytes);
			const int64 Frames = Left / Info.NumFrameBytes + 1;
			const int64 Wanted = (Frames + Frames / 50 + 1) * Samples * Info.NumChannels;
			OutPcm.Reserve(int32(FMath::Min<int64>(OutPcm.Num() + Wanted, MAX_int32 / 2)));
		}
		for (int32 I = 0; I < Samples * Info.NumChannels; ++I)
		{
			OutPcm.Add(int16(FMath::Clamp(FMath::RoundToInt(Frame[I] * 32767.0f), -32768, 32767)));
		}
	}
	if (OutPcm.Max() > OutPcm.Num() + OutPcm.Num() / 8) OutPcm.Shrink();
	return OutPcm.Num() > 0;
#else
	return false;
#endif
}

UEIMusicSubsystem* UEIMusicSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEIMusicSubsystem>() : nullptr;
}

bool UEIMusicSubsystem::EnsureOpen()
{
	if (bOpened)
	{
		return true;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen())
	{
		return false;
	}
	bOpened = true;
	ei::GameData& Game = Data->Game();
	Music.table = ei::reg::parse(Game.readFile("res/music.reg"));
	Music.streams = ei::reg::parse(Game.readFile("res/streamsn.reg"));
	Music.random = [] { return int(FMath::Rand()); };
	// music_system.gd music_path: a track whose file is not there does not exist (findFile always names a path), and
	// the check reads the game open now, not the one this deck first saw (AUD-08c8cad).
	// Load audit LDP: each Arena setup asked about ten combat tracks (findFile's two checks and FileExists each). A
	// track's answer is kept per game folder for the subsystem's life.
	Music.exists = [WeakData = TWeakObjectPtr<UEIGameDataSubsystem>(Data), Known = MakeShared<TMap<FString, bool>>()](const std::string& Track)
	{
		UEIGameDataSubsystem* Now = WeakData.Get();
		if (!Now || !Now->IsOpen()) return false;
		const FString Key = FString(UTF8_TO_TCHAR(Now->Game().root.c_str())) + TEXT("|") + UTF8_TO_TCHAR(ei::lower(Track).c_str());
		if (const bool* Seen = Known->Find(Key)) return *Seen;
		const std::string Path = Now->Game().findFile("stream/" + ei::lower(Track) + ".mp3");
		const bool bFound = !Path.empty() && FPaths::FileExists(UTF8_TO_TCHAR(Path.c_str()));
		Known->Add(Key, bFound);
		return bFound;
	};
	Adapter = MakeUnique<FDeckAdapter>();
	Adapter->Owner = this;
	Music.deck = Adapter.Get();
	bVirtual = !(GEngine && GEngine->GetMainAudioDeviceRaw());
	return true;
}

void UEIMusicSubsystem::Deinitialize()
{
	Music.deck = nullptr;
	if (Stream)
	{
		Stream->Ended = true;
	}
	DeckStop();
	Super::Deinitialize();
}

bool UEIMusicSubsystem::DeckPlaying() const
{
	return Stream.IsValid();
}

int64 UEIMusicSubsystem::DeckPosition() const
{
	if (!Stream || !Stream->Ready)
	{
		return 0;
	}
	if (bVirtual)
	{
		return int64(VirtualAt);
	}
	// Fed minus still queued.
	const int64 Queued = Wave ? Wave->GetAvailableAudioByteCount() / (int32(sizeof(int16)) * Stream->Channels) : 0;
	// A posted seek has not been fed yet: the old queue is being reset, the place is the seek's.
	if (Stream->Cursor.seekPending()) return Stream->Cursor.fedFrames();
	return FMath::Max<int64>(0, Stream->Cursor.fedFrames() - Queued);
}

bool UEIMusicSubsystem::DeckStart(const FString& Track, float& OutRate)
{
	DeckStop();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const std::string Path = Data && Data->IsOpen() ? Data->Game().findFile("stream/" + ei::lower(TCHAR_TO_UTF8(*Track)) + ".mp3") : std::string();
	// findFile always names a path: an absent file is a missing track, not a decode left to fail (AUD-697f911).
	if (Path.empty() || !FPaths::FileExists(UTF8_TO_TCHAR(Path.c_str())))
	{
		++TracksMissing;
		return false;
	}
	++TracksStarted;
	StartedTracks += Track + TEXT(" ");
	TSharedPtr<FEIMusicStream> S = MakeShared<FEIMusicStream>();
	S->Track = Track;
	Stream = S;
	Loading = Track;
	VirtualAt = 0.0;
	PendingSeek = 0;
	// The file and its decode on a worker: a combat track starts without a hitch.
	const FString File = UTF8_TO_TCHAR(Path.c_str());
	TWeakObjectPtr<UEIMusicSubsystem> Self(this);
	Async(EAsyncExecution::ThreadPool, [S, File, Self]()
		{
			TArray<uint8> Bytes;
			FFileHelper::LoadFileToArray(Bytes, *File);
			const bool bOk = DecodeTrack(Bytes, *S);
			AsyncTask(ENamedThreads::GameThread, [S, Self, bOk]()
				{
					UEIMusicSubsystem* Me = Self.Get();
					if (!Me || Me->Stream != S)
					{
						return;  // stopped or replaced meanwhile
					}
					if (!bOk)
					{
						// The rules drop it as the current track (System::deckFailed, AUD-697f911).
						Me->Stream.Reset();
						++Me->TracksFailed;
						Me->Music.deckFailed(TCHAR_TO_UTF8(*S->Track));
						return;
					}
					if (Me->PendingSeek > 0)
					{
						S->Cursor.seek(Me->PendingSeek, S->Frames());
						Me->VirtualAt = double(S->Cursor.fedFrames());
						Me->PendingSeek = 0;
					}
					S->Ready = true;
					++Me->Decodes;
					Me->DecodedSeconds += float(S->Frames()) / float(FMath::Max(1, S->Rate));
					Me->StartPlayback();
				});
		});
	// The rate is the file's (streamsn.reg markers count its samples).
	TArray<uint8> Head;
	if (TUniquePtr<FArchive> Reader = TUniquePtr<FArchive>(IFileManager::Get().CreateFileReader(*File)))
	{
		Head.SetNumUninitialized(int32(FMath::Min<int64>(Reader->TotalSize(), 65536)));
		Reader->Serialize(Head.GetData(), Head.Num());
	}
	OutRate = ei::music::mp3Rate(ei::Bytes(Head.GetData(), Head.GetData() + Head.Num()));
	return true;
}

void UEIMusicSubsystem::StartPlayback()
{
	if (bVirtual || !Stream)
	{
		return;
	}
	TSharedPtr<FEIMusicStream> S = Stream;
	Wave = EIAudioRetain::NewWave();
	EIAudioRetain::HoldWhile(Wave, this);
	Wave->SetSampleRate(S->Rate);
	Wave->NumChannels = S->Channels;
	Wave->Duration = INDEFINITELY_LOOPING_DURATION;
	Wave->SoundGroup = SOUNDGROUP_Music;
	Wave->Priority = EIAudioRetain::StreamPriority;  // the music keeps its voice when the effects fill the mixer
	Wave->bLooping = true;
	EIOptions::Track(Wave, EIOptions::ESound::Stream);  // volume_stream
	// The mixer asks for more: the next chunk from the cursor; at the end of the
	// data nothing more (the game thread hears Ended and restarts or switches).
	Wave->OnSoundWaveProceduralUnderflow.BindLambda([S](USoundWaveProcedural* W, int32 SamplesRequired)
		{
			const int64 Frames = S->Frames();
			const ei::music::FeedCursor::Block Next = S->Cursor.take(FMath::Max(SamplesRequired / FMath::Max(1, S->Channels), 4096), Frames);
			if (Next.frames <= 0)
			{
				S->Ended = true;
				return;
			}
			W->QueueAudio(reinterpret_cast<const uint8*>(S->Pcm.GetData() + Next.at * S->Channels), int32(Next.frames * S->Channels * sizeof(int16)));
			S->Cursor.fed(Next);
		});
	Component = UGameplayStatics::CreateSound2D(this, Wave, 1.0f, 1.0f, 0.0f, nullptr, true, false);
	if (Component)
	{
		Component->SetUISound(true);  // PAR-7f714db: not held by the world's pause (a movie still pauses it)
		Component->SetVolumeMultiplier(FMath::Max(Volume, 0.001f));
		Component->Play();
		if (bMoviePaused)
		{
			Component->SetPaused(true);
		}
	}
}

void UEIMusicSubsystem::DeckStop()
{
	if (Component)
	{
		Component->Stop();
		Component->DestroyComponent();
		Component = nullptr;
	}
	if (Wave)
	{
		Wave->OnSoundWaveProceduralUnderflow.Unbind();
		Wave = nullptr;
	}
	Stream.Reset();
	Loading.Reset();
}

void UEIMusicSubsystem::DeckSeekStart()
{
	++Seeks;
	VirtualAt = 0.0;
	if (Stream)
	{
		if (Wave)
		{
			Wave->ResetAudio();
		}
		Stream->Cursor.seek(0, Stream->Frames());
		Stream->Ended = false;
	}
}

void UEIMusicSubsystem::DeckVolume(float Linear)
{
	Volume = Linear;
	if (Component)
	{
		Component->SetVolumeMultiplier(FMath::Max(Linear, 0.001f));
	}
}

void UEIMusicSubsystem::MoviePause(bool bPause)
{
	bMoviePaused = bPause;
	if (Component)
	{
		Component->SetPaused(bPause);
	}
}

void UEIMusicSubsystem::Conversation(bool bTalking)
{
	if (!EnsureOpen())
	{
		return;
	}
	if (bTalking)
	{
		Music.fadeOut();
		++FadeOuts;
	}
	else
	{
		Music.fadeIn();
		++FadeIns;
	}
}

void UEIMusicSubsystem::PlayForced(const FString& Track, int64 At)
{
	if (EnsureOpen())
	{
		Music.playForced(TCHAR_TO_UTF8(*Track), At);
	}
}

FString UEIMusicSubsystem::ForcedPlaying() const
{
	return UTF8_TO_TCHAR(Music.forcedPlaying().c_str());
}

void UEIMusicSubsystem::DeckSeek(int64 At)
{
	if (!Stream || At <= 0) return;
	if (!Stream->Ready)
	{
		PendingSeek = At;  // applied when the decode finishes, before playback starts
		return;
	}
	++Seeks;
	if (Wave) Wave->ResetAudio();
	Stream->Cursor.seek(At, Stream->Frames());
	Stream->Ended = false;
	VirtualAt = double(Stream->Cursor.fedFrames());
}

bool UEIMusicSubsystem::PlayerInCombat(const AEIUnit& Runner) const
{
	return CombatFlagFor(EICoopCommand::Commander(&Runner)) == 2;
}

int32 UEIMusicSubsystem::CombatFlagFor(int64 Owner) const
{
	return CombatFlagOf(GetWorld(), EILmp::Active(this), CombatFlag, Owner, [](const AEIUnit* U) { return int64(EICoopCommand::Commander(U)); });
}

int32 UEIMusicSubsystem::CombatFlagOf(const UWorld* World, bool bLmp, int32 SharedFlag, int64 Owner, TFunctionRef<int64(const AEIUnit*)> CommanderOf)
{
	// Campaign and co-op share every party member's eyes (the sampled flag); LMP lists stay per player.
	if (!bLmp) return SharedFlag;
	return OwnInCombat(World, Owner, CommanderOf) ? 2 : 0;
}

bool UEIMusicSubsystem::OwnInCombat(const UWorld* World, int64 Owner, TFunctionRef<int64(const AEIUnit*)> CommanderOf)
{
	if (!World) return false;
	TArray<const AEIUnitAI*> Eyes;
	for (TActorIterator<AEIUnitAI> It(World); It; ++It)
	{
		const AEIUnit* P = Cast<AEIUnit>(It->GetPawn());
		if (P && P->bPlayerUnit && P->IsAlive() && CommanderOf(P) == Owner) Eyes.Add(*It);
	}
	for (TActorIterator<AEIUnitAI> It(World); It; ++It)
	{
		const AEIUnit* U = Cast<AEIUnit>(It->GetPawn());
		if (!U || !U->IsAlive() || !It->HostileAct()) continue;
		if (U->bPlayerUnit && CommanderOf(U) == Owner) return true;
		for (const AEIUnitAI* E : Eyes)
			if (E->Sees(U)) return true;
		// Its target is relevant too: the owner's unit, or one the owner's units see (AUD-4b8b3e0).
		const AEIUnit* T = It->ActTarget();
		if (!T || !T->IsAlive()) continue;
		if (T->bPlayerUnit && CommanderOf(T) == Owner) return true;
		for (const AEIUnitAI* E : Eyes)
			if (E->Sees(T)) return true;
	}
	return false;
}

int32 UEIMusicSubsystem::ComputeCombatFlag() const
{
	if (auto Arena = AEIArenaGameMode::Get(this))
	{
		const auto* State = Arena->State();
		if (!State || State->bLanding) return 0;
		const auto Board = State->Boards.find(State->Watched);
		return Board != State->Boards.end() && Board->second && Board->second->IsPresentingCombat() ? 2 : 0;
	}
	// A co-op guest's world has replicas, not units: the host's flag comes with the guest view.
	if (GetWorld()->GetNetMode() == NM_Client)
		if (const auto* Guest = Cast<AEICoopSessionPlayerController>(GetWorld()->GetFirstPlayerController()))
			return Guest->GuestRecord().MusicCombat == 2 ? 2 : 0;
	// GameSound._player_combat_flag (2 only; 1, the party nearly detected,
	// does not change the music): a living unit relevant to the party that
	// attacks. Relevant: the party's own units and those a party unit sees, or
	// whose target is one of those. The same scan as each co-op owner's, with
	// every player unit as the one owner. LMP: this seat's own, the host's (owner 0; PAR-3b115c9).
	if (EILmp::Active(this)) return CombatFlagFor(0);
	return OwnInCombat(GetWorld(), 0, [](const AEIUnit*) { return int64(0); }) ? 2 : 0;
}

void UEIMusicSubsystem::ShopScreen(bool bOpen)
{
	if (bOpen == bShopWas) return;
	bShopWas = bOpen;
	if (bOpen) Music.setConstructor();
	else Music.backToZone();
	++ShopSwitches;
}

void UEIMusicSubsystem::TravelMap(bool bOpen)
{
	if (bOpen == Music.onMap()) return;
	if (Music.travelMap(bOpen))
	{
		bZone = false;  // "Stay here": the zone music as at a zone load
		++MapReturns;
	}
	else ++MapSilences;
}

void UEIMusicSubsystem::Tick(float DeltaTime)
{
	if (GetWorld()->GetAuthGameMode<AEIMenuGameMode>() || AEIPlayGameMode::AbsenceRunning(this))
	{
		return;
	}
	if (!EnsureOpen())
	{
		return;
	}
	// PAR-7f714db: in a pause the frame rules (map, shop, switch points, loop, fader, end) run on real time; the world
	// ticks (combat flag, the zone's hold) wait with the world, as game_sound.gd's _world_tick.
	const double RealNow = GetWorld()->GetRealTimeSeconds();
	const bool bPaused = GetWorld()->IsPaused();
	const float FrameDelta = !bPaused ? DeltaTime : LastRealTime < 0.0 ? 0.0f : float(FMath::Clamp(RealNow - LastRealTime, 0.0, 0.5));
	LastRealTime = RealNow;
	if (auto Arena = AEIArenaGameMode::Get(this))
	{
		auto S = Arena->State(); auto Run = Arena->Run();
		if (!S || S->bRetiring || S->bLanding || !Run) { if (Music.mode != ei::music::Mode::None) Music.setNone(); ArenaBoard = ArenaRound = ArenaWave = -1; bArenaVictory = false; return; }
		// arena_pve_match.gd builds the world again for every round and _listen_to restarts its zone music, so each
		// setup opens with a calm track instead of the fight's 2-3 minute fade-out silence (CL-187: the guest's setup
		// was silent). One path for both seats.
		const bool bNewSetup = Run->stage == "prepare" && Run->wave != ArenaWave;
		if (bNewSetup || ArenaRound != S->RoundStarts || (ArenaBoard != S->Watched && !bArenaVictory))
		{
			ArenaBoard = S->Watched; ArenaRound = S->RoundStarts; bArenaVictory = false;
			if (Run->stage == "prepare") ArenaWave = Run->wave;
			Music.combatTracks.clear();
			for (const auto* Track : {"rage","enemies","atwar","battle","combat","attack","blood","clash","murder","fight"}) if (Music.exists && Music.exists(Track)) Music.combatTracks.push_back(Track);
			Music.setZone("gipat", false); Music.hold = false; bZone = true;
		}
		const bool Champion = Run->stage == "won" && (S->Mode == 0 || static_cast<ei::arena::Tournament*>(Run)->placements[0] == 1);
		if (Champion && !bArenaVictory) { bArenaVictory = true; Music.setNone(); Music.setZone("gipat", false); Music.hold = false; Music.playForced("victory"); }
	}
	// GameSound "travel" / "travel_close" (every seat: the host's and a guest's map are both AEITravelMap actors in
	// their own world).
	bool bMapOpen = false;
	for (TActorIterator<AEITravelMap> MapIt(GetWorld()); MapIt; ++MapIt)
		bMapOpen = bMapOpen || MapIt->IsOpen();
	TravelMap(bMapOpen);
	if (!bZone && !bMapOpen)
	{
		// Terrain can appear before the guest receives the zone that owns it.
		const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
		if (!Day || !Day->IsRunning())
		{
			return;
		}
		// GameSound._zone_music: a village plays its allod's Briefing track at
		// once, any other zone the zone rules (CalmDungeon in a cave).
		const ei::music::ZoneMusic Z = ei::music::zoneMusic(Day->Zone);
		if (Z.briefing)
		{
			Music.allod = Z.allod;
			Music.setBriefing();
		}
		else
		{
			Music.setZone(Z.allod, Z.dungeon);
		}
		bZone = true;
	}
	// GameSound._screens (every seat): the trade / camp screen plays the Constructor music, and closing it returns
	// to the zone rules (CL-168: the port never switched, so the shop kept the zone's track or silence).
	if (bZone)
	{
		const UEICampSubsystem* Camp = UEICampSubsystem::Get(this);
		ShopScreen(Camp && Camp->IsOpen());
	}
	if (Stream && Stream->Ready)
	{
		if (bVirtual)
		{
			VirtualAt += double(FrameDelta) * Stream->Rate;
			Stream->Ended = VirtualAt >= double(Stream->Frames());
		}
		if (Stream->Ended)
		{
			++Ends;
			Stream->Ended = false;
			Music.onEnd();
		}
	}
	Music.process(FrameDelta);
	if (!bPaused)
	{
		WorldTicksFor(DeltaTime);
	}
}

void UEIMusicSubsystem::WorldTicksFor(float DeltaTime)
{
	// The world tick (55 ms): the combat flag and the zone rules. game_sound.gd samples combat on the first tick of a
	// frame only: the catch-up ticks see the same unit positions and orders (AUD-35f8f9f: each one scanned every AI
	// controller twice).
	TickAcc = FMath::Min(TickAcc + DeltaTime, 0.5);
	bool bSample = true;
	for (; TickAcc >= 0.055; TickAcc -= 0.055)
	{
		++WorldTicks;
		if (bSample)
		{
			CombatFlag = ComputeCombatFlag();
			++CombatSamples;
			bSample = false;
		}
		CombatTicks += CombatFlag == 2 ? 1 : 0;
		if (WorldTicks >= ei::music::MUSIC_TICK || CombatFlag == 2)
		{
			Music.hold = false;
		}
		Music.tick(CombatFlag, int64(FPlatformTime::Seconds() * 1000.0));
	}
}
