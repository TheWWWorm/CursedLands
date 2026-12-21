#include "EIAudioSubsystem.h"
#include "EIFormats_audio_sectors.h"
#include "EIFormats_mp3.h"
#include "Async/Async.h"
#include "EICoopReplica.h"
#include "EIFigureComponent.h"
#include "EIFormats_coopguest.h"
#include "EIUnitView.h"
#include "EIMods.h"
#include "EIAudioRetain.h"
#include "EIPcmWave.h"
#include "EIArenaGameMode.h"
#include "EIArenaState.h"
#include "EIArenaHooks.h"
#include "EIBriefings.h"
#include "EIPlayGameMode.h"

#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "EICameraPawn.h"
#include "EIDaylightSubsystem.h"
#include "EIFigureComponent.h"
#include "EIFormats_talk.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIMusicSubsystem.h"
#include "EIOptions.h"
#include "EIPortraits.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopCommandFacade.h"
#include "EILmp.h"
#include "Engine/Engine.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWaveProcedural.h"
#include "AudioDevice.h"
#include "ActiveSound.h"
#include "Audio.h"
#include "AudioThread.h"
#include "EIAudioEffects.h"
#include "EIFormats_soundfx.h"
#include "EIFormats.h"
#include "EIRainSnow.h"
#include "Sound/AudioSettings.h"
#include "Sound/SoundSubmix.h"
#include "SubmixEffects/AudioMixerSubmixEffectReverb.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY_STATIC(LogEIAudio, Log, All);

#include <algorithm>

UEIAudioSubsystem* UEIAudioSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEIAudioSubsystem>() : nullptr;
}

bool UEIAudioSubsystem::HoldsSpeechBlock(const AEIUnit* Unit) const
{
	const FVoice* V = Unit ? Voices.Find(Unit) : nullptr;
	return V && V->BlockUntil >= 0.0;
}

namespace
{
// Each world's ambient sector counts, kept for its terrain (AUD-7f154e5). Here rather than on the subsystem so the
// widely included header does not change.
TMap<const UEIAudioSubsystem*, ei::ambient::SectorCountCache> GAmbientCounts;
// Each world's speech request: a decode that finishes after its line was stopped or replaced is dropped (AUD-cabb7c9).
TMap<const UEIAudioSubsystem*, uint64> GSpeechRequests;
}
// AUD-cabb7c9 (the speech tests read them): lines decoded on a worker, on the game thread, and started.
int32 GEISpeechWorkerDecodes = 0, GEISpeechGameThreadDecodes = 0, GEISpeechStarted = 0, GEISpeechDropped = 0;

void UEIAudioSubsystem::Deinitialize()
{
	GAmbientCounts.Remove(this);
	GSpeechRequests.Remove(this);
	if (bSubmixes)
	{
		if (SubmixDevice.IsValid())
		{
			SubmixDevice->UnregisterSoundSubmix(SfxSubmix, false);
			SubmixDevice->UnregisterSoundSubmix(VoiceSubmix, false);
		}
		SubmixDevice = FAudioDeviceHandle();
		bSubmixes = false;
	}
	Super::Deinitialize();
}

void UEIAudioSubsystem::EnsureSubmixes()
{
	UWorld* World = GetWorld();
	if (bSubmixes || !World || !World->IsGameWorld())
	{
		return;
	}
	SubmixDevice = World->GetAudioDevice();
	if (!SubmixDevice.IsValid()) return;
	// The mixer roots a registered bus and unregisters it on the audio
	// thread. Its graph can still be alive when OpenLevel marks the old
	// world's objects as garbage. Give each world its own transient buses.
	USoundSubmix* Main = Cast<USoundSubmix>(GetDefault<UAudioSettings>()->MasterSubmix.TryLoad());
	UPackage* MixerOuter = GetTransientPackage();
	SwapPreset = NewObject<USubmixEffectEISwapPreset>(MixerOuter, NAME_None, RF_Transient);
	ReverbPreset = NewObject<USubmixEffectReverbPreset>(MixerOuter, NAME_None, RF_Transient);
	// The presets' settings before the mixer makes their effects (applied
	// again once the effects exist: Tick).
	ApplyEffects();
	auto Make = [&](const TCHAR* Name, bool bSwap)
	{
		const FName Unique = MakeUniqueObjectName(MixerOuter, USoundSubmix::StaticClass(), FName(Name));
		USoundSubmix* S = NewObject<USoundSubmix>(MixerOuter, Unique, RF_Transient);
		S->ParentSubmix = Main;
		// Always processing, as the remake's buses (a silent submix would skip its effects).
		S->bAutoDisable = false;
		if (bSwap)
		{
			S->SubmixEffectChain.Add(SwapPreset);
		}
		S->SubmixEffectChain.Add(ReverbPreset);
		SubmixDevice->RegisterSoundSubmix(S, true);
		return S;
	};
	SfxSubmix = Make(TEXT("EISfxSubmix"), true);
	VoiceSubmix = Make(TEXT("EIVoiceSubmix"), false);
	bSubmixes = true;
}

void UEIAudioSubsystem::ApplyEffects()
{
	if (!SwapPreset || !ReverbPreset)
	{
		return;
	}
	bSwapOn = EIOptions::Get("reverse_stereo") != 0;
	bReverbOn = ei::soundfx::reverbOn(bCaveZone, EIOptions::Get("cave_echo"));
	SwapPreset->SetSwap(bSwapOn);
	// AIL_set_sample_reverb(0.3, 1.0, 3.0) as the remake's reverb: wet 0.3,
	// dry 1, a 3 s decay, 100 ms before the first reflections.
	const ei::soundfx::Reverb Cave = ei::soundfx::caveReverb();
	FSubmixEffectReverbSettings R;
	R.WetLevel = Cave.wet;
	R.DryLevel = Cave.dry;
	R.DecayTime = Cave.decaySeconds;
	R.ReflectionsDelay = Cave.reflectionsDelay;
	R.LateDelay = Cave.lateDelay;
	R.bBypass = !bReverbOn;
	ReverbPreset->Settings = R;  // as the swap's: kept by the preset's Init
	ReverbPreset->SetSettings(R);
}

void UEIAudioSubsystem::ApplySoundOptions(const UObject* WorldContext)
{
	if (UEIAudioSubsystem* Self = Get(WorldContext))
	{
		Self->ApplyEffects();
	}
}

namespace
{
// The process's sfx store: one sfx.res index, ack table and decoded-sound cache for every level, kept while the
// file and its mod overrides stay the same (a campaign switch or a remount opens them again).
struct FEISfxStore
{
	FString Path;
	std::map<std::string, std::string> Overrides;
	std::shared_ptr<ei::ResArchive> Archive;
	FString AcksKey;
	ei::acks::Table Acks;
	TSharedPtr<TMap<FString, TSharedPtr<ei::audio::Pcm>>> Pcm;
	// AUD-a4293f2: every decoded cache entry by address, so MakeWave plays it from its own buffer. The weak pointer
	// proves the address is still that entry (a freed one's address may hold another Pcm later).
	TMap<const ei::audio::Pcm*, TWeakPtr<ei::audio::Pcm>> Cached;
};
FEISfxStore& SfxStore()
{
	static FEISfxStore Store;
	return Store;
}
std::map<std::string, std::string> SfxOverrides()
{
	const auto& Overrides = EIMods::Current().overrides;
	const auto It = Overrides.find("sfx.res");
	return It == Overrides.end() ? std::map<std::string, std::string>() : It->second;
}
}

bool UEIAudioSubsystem::EnsureOpen()
{
	if (bOpened)
	{
		return SfxArchive != nullptr;
	}
	bOpened = true;
	bBoredSmoke = FParse::Param(FCommandLine::Get(), TEXT("EIPlayBored"));
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen())
	{
		bOpened = false;  // try again once the game data is there
		return false;
	}
	ei::GameData& Game = Data->Game();
	FEISfxStore& Store = SfxStore();
	const FString Path = UTF8_TO_TCHAR(Game.findFile("res/sfx.res").c_str());
	std::map<std::string, std::string> Overrides = SfxOverrides();
	if (!Store.Archive || Store.Path != Path || Store.Overrides != Overrides)
	{
		Store.Archive = ei::ResArchive::open(TCHAR_TO_UTF8(*Path));
		if (Store.Archive) EIMods::Overlay("sfx.res", *Store.Archive);
		Store.Path = Path;
		Store.Overrides = MoveTemp(Overrides);
		Store.Pcm = MakeShared<TMap<FString, TSharedPtr<ei::audio::Pcm>>>();
		Store.Cached.Reset();
	}
	SfxArchive = Store.Archive;
	Cache = Store.Pcm;
	const FString AcksKey = FString::Printf(TEXT("%s|%d"), UTF8_TO_TCHAR(Game.root.c_str()), Game.codePage);
	if (Store.AcksKey != AcksKey)
	{
		Store.Acks = Game.database && Game.database->has("acks.db") ? ei::acks::parse(Game.database->read("acks.db"), Game.codePage) : ei::acks::Table();
		Store.AcksKey = AcksKey;
	}
	AckTable = Store.Acks;
	return SfxArchive != nullptr;
}

const ei::audio::Pcm* UEIAudioSubsystem::Sfx(const FString& Path)
{
	return SfxShared(Path).Get();
}

TSharedPtr<ei::audio::Pcm> UEIAudioSubsystem::SfxShared(const FString& Path)
{
	const FString Key = Path.ToLower().Replace(TEXT("\\"), TEXT("/"));
	EnsureOpen();  // the process's store, before the lookup
	if (!Cache.IsValid()) Cache = MakeShared<TMap<FString, TSharedPtr<ei::audio::Pcm>>>();  // before the game data opens
	if (const TSharedPtr<ei::audio::Pcm>* Hit = Cache->Find(Key))
	{
		return Hit->IsValid() && (*Hit)->valid() ? *Hit : nullptr;
	}
	TSharedPtr<ei::audio::Pcm> Pcm = MakeShared<ei::audio::Pcm>();
	const std::string Name = TCHAR_TO_UTF8(*Key);
	if (EnsureOpen() && SfxArchive->has(Name))
	{
		*Pcm = ei::audio::decodeWav(SfxArchive->read(Name));
	}
	Cache->Add(Key, Pcm);
	if (!Pcm->valid())
	{
		++SfxMissing;
		LastMissing = Key;
		return nullptr;
	}
	++SfxDecoded;
	SfxSecondsDecoded += Pcm->seconds();
	SfxStore().Cached.Add(Pcm.Get(), Pcm);
	return Pcm;
}

USoundWaveProcedural* UEIAudioSubsystem::MakeLoopWave(const TSharedPtr<ei::audio::Pcm>& Pcm)
{
	// The generator starts the PCM over at its end (Miles loop count 0). Kept as a one-shot until the caller hands
	// it to its component (AUD-3f52084: held by the subsystem, every loop wave and its samples lived as long as the
	// world, through every ambient change, torch and spell circle).
	USoundWaveProcedural* Wave = MakeWave(*Pcm, false, true);
	Wave->Duration = INDEFINITELY_LOOPING_DURATION;
	Wave->bLooping = true;
	Wave->VirtualizationMode = EVirtualizationMode::Restart;  // a loop comes back when a voice frees up
	return Wave;
}

USoundWaveProcedural* UEIAudioSubsystem::MakeWave(const ei::audio::Pcm& Pcm, bool bVoice, bool bLoop)
{
	// EIPcmWave.h: a generator that ends with its samples, so a one-shot gives its voice back.
	// A cached sample plays from the cache's buffer; another (a decoded line) is copied for the wave.
	TSharedPtr<ei::audio::Pcm> Shared;
	if (const TWeakPtr<ei::audio::Pcm>* Known = SfxStore().Cached.Find(&Pcm)) Shared = Known->Pin();
	USoundWaveProcedural* Wave = Shared.Get() == &Pcm
		? EIAudioRetain::NewPcmWave(Shared.ToSharedRef(), bLoop)
		: EIAudioRetain::NewPcmWave(Pcm.samples.data(), int32(Pcm.samples.size()), bLoop);
	EIAudioRetain::HoldFor(Wave, Pcm.seconds());
	Wave->SetSampleRate(Pcm.rate);
	Wave->NumChannels = Pcm.channels;
	Wave->Duration = Pcm.seconds();
	Wave->SoundGroup = bVoice ? SOUNDGROUP_Voice : SOUNDGROUP_Effects;
	Wave->bLooping = false;
	// A one-shot the mixer has no voice for is dropped, as Miles drops a sample with no free channel.
	Wave->VirtualizationMode = EVirtualizationMode::Disabled;
	EIOptions::Track(Wave, bVoice ? EIOptions::ESound::Voice : EIOptions::ESound::Sfx);  // volume_voice / volume_sfx
	// reverse_stereo / cave_echo: the samples' submixes.
	EnsureSubmixes();
	if (bSubmixes)
	{
		Wave->SoundSubmixObject = bVoice ? VoiceSubmix : SfxSubmix;
		++SubmixWaves;
	}
	return Wave;
}

EEIAckDelivery UEIAudioSubsystem::Ack(AActor* Body, int32 Code, int32 Said, int64 Context)
{
	EIUnitView::Presentation Pose;
	if (!EIUnitView::ReadPresentation(Body, Pose, EIUnitView::EDetail::Body) || !Pose.Alive || !Pose.Party)
		return EEIAckDelivery::Refused;

	// unit.gd ack: a party unit is named. The issuing stance determines the quiet line (CL-373).
	// A later pose on the receiving seat must never change a line the authority already picked.
	if (Said < 0) Said = ei::acks::ackSaid(Code, 0, true, Pose.Stance == uint8(ei::play::StanceStand));
	if (const auto* Unit = Cast<AEIUnit>(Body))
	{
		if (auto* Session = UEICoopSessionSubsystem::Get(Unit))
		{
			const auto Delivery = Session->RouteGuestAck(*Unit, Code, Said, Context);
			if (Delivery != EEIAckDelivery::Local) return Delivery;
		}
	}
	AckShown(Body, Body, Pose.VoicePrototype(), Code, Said, Context);
	return EEIAckDelivery::Local;
}

void UEIAudioSubsystem::AckShown(const UObject* WorldContext, AActor* Body, const FString& Prototype, int32 Code, int32 Said, int64 Context)
{
	// The party face reacts even when the line is not said (Game.issue nods the ordered members).
	if (AEIPortraits* Faces = Body ? AEIPortraits::Find(Body->GetWorld()) : nullptr)
	{
		Faces->AcknowledgeView(Body, Code);
	}
	if (UEIAudioSubsystem* Self = Get(WorldContext))
	{
		Self->SayLine(Body, Prototype, Code, Said, Body ? Body->GetActorLocation() : FVector::ZeroVector, Context);
	}
}

void UEIAudioSubsystem::React(AEIUnit* Unit, int32 Code)
{
	UEIAudioSubsystem* Self = Unit && !Unit->bPlayerUnit && Unit->IsAlive() ? Get(Unit) : nullptr;
	if (!Self)
	{
		return;
	}
	++Self->ReactsRequested;
	// PAR-dcfa2e9: the remark is raised on the unit's AI (0x5aea60) and said at its next voice step, unless a nearby
	// ally is already saying the same or a higher one (before: every unit of a group said it).
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(Unit->GetController()))
	{
		ei::acks::raiseRemark(AI->Remarks, ei::acks::remarkLevel(Code));
	}
}

void UEIAudioSubsystem::SayRemark(AEIUnit* Unit, int32 Code)
{
	auto* Self = Unit && !Unit->bPlayerUnit && Unit->IsAlive() && ei::acks::remarkLevel(Code) ? Get(Unit) : nullptr;
	if (!Self) return;

	// ai.gd _react and unit_fog.gd noticed_for: one notice reaches the whole campaign.
	// In LMP it reaches only the player who commands that witness. A hire is another
	// pair of eyes, never a second copy of the same line.
	const bool bShared = !EILmp::Active(Unit);
	bool bNoticed = false;
	TSet<int64> Audience;
	for (TActorIterator<AEIUnitAI> It(Unit->GetWorld()); It; ++It)
	{
		const auto* Member = Cast<AEIUnit>(It->GetPawn());
		if (!Member || !Member->bPlayerUnit) continue;
		const bool bWitness = !(bShared && bNoticed) && Member->IsAlive() && !Member->bScriptHidden
			&& !Unit->bScriptHidden && (It->HasNoticed(Unit) || It->Sees(Unit));
		if (bShared || bWitness) Audience.Add(EICoopCommand::Commander(Member));
		bNoticed |= bWitness;
	}
	if (!bNoticed)
	{
		++Self->ReactsUnheard;
		return;
	}
	if (Audience.Remove(0)) HearRemark(Unit, Code);
	if (!Audience.IsEmpty())
		if (auto* Session = UEICoopSessionSubsystem::Get(Unit)) Session->GuestRemark(*Unit, Code, Audience);
}

bool UEIAudioSubsystem::HearRemark(AActor* Speaker, int32 Code)
{
	// NPC_KILL is also a private hero reply. Validate the speaker as well as the reaction code.
	EIUnitView::Presentation Pose;
	if (!ei::acks::remarkLevel(Code) || !EIUnitView::ReadPresentation(Speaker, Pose, EIUnitView::EDetail::Body)
		|| Pose.Party || !Pose.Alive) return false;
	AckShown(Speaker, Speaker, Pose.VoicePrototype(), Code, Code);
	return true;
}

void UEIAudioSubsystem::SayLine(AActor* Voice, const FString& Prototype, int32 Code, int32 Said, const FVector& At, int64 Context)
{
	UEIAudioSubsystem* Self = this;
	// An empty prototype still counts its ack and plays item sounds; it only finds no voice line.
	// The ack handler's item sounds: crash for a broken piece, timecrash for a
	// critical one (whose codes have no voice lines).
	const std::string Item = ei::acks::itemSound(Code);
	if (!Item.empty() && Self->EnsureOpen())
	{
		++Self->ItemSounds;
		if (const ei::audio::Pcm* Pcm = Self->Sfx(UTF8_TO_TCHAR(Item.c_str())))
		{
			Self->Spawn3D(Self->MakeWave(*Pcm, false), At, Self->AttenuationFor(ei::acks::ITEM_SOUND_MIN, ei::acks::ITEM_SOUND_MAX));
		}
		if (Code == ei::acks::ARMOR_CRITICAL || Code == ei::acks::WEAPON_CRITICAL)
		{
			return;
		}
	}
	if (AEIPlayGameMode::AbsenceRunning(this))
	{
		return;
	}
	++Self->AcksRequested;
	Self->AcksByCode.FindOrAdd(Code)++;
	if (!Self->EnsureOpen() && Self->AckTable.empty())
	{
		++Self->AcksSilent;
		return;
	}
	const std::vector<ei::acks::Line>* Lines = ei::acks::lines(Self->AckTable, {TCHAR_TO_UTF8(*Prototype)}, Said);
	const ei::acks::Line* Line = !Lines ? nullptr
		: Context >= 0 ? ei::acks::pickMasked(*Lines, uint32(Context), bBoredSmoke ? 0 : FMath::RandRange(0, 99), FMath::RandRange(0, 1 << 20))
		: ei::acks::pick(*Lines, FMath::RandRange(0, 99), FMath::RandRange(0, 1 << 20));
	if (!Line)
	{
		++Self->AcksSilent;
		return;
	}
	if (Code == ei::acks::BORED)
	{
		Self->BoredLastContext = Context;
		Self->BoredLastMask = int32(Line->mask);
		Self->BoredLastWav = UTF8_TO_TCHAR(Line->wav.c_str());
	}
	// The order's own code keeps its urgency and replacement; the quiet variant only chose the line (AUD-8c4728d).
	const FString Wav = UTF8_TO_TCHAR(Line->wav.c_str());
	if (Voice)
	{
		Self->Queue(Voice, Code, Wav);
		return;
	}
	if (const ei::audio::Pcm* Pcm = Self->Sfx(Wav))
	{
		++Self->AcksPlayed;
		Self->LastAck = FString::Printf(TEXT("0x%x %s"), Said, *Wav);
		UGameplayStatics::SpawnSound2D(Self, Self->MakeWave(*Pcm), 1.0f);
	}
}

bool UEIAudioSubsystem::FVoice::Playing() const
{
	const UAudioComponent* Component = Sound.Get();
	return Component && Component->IsPlaying();
}

void UEIAudioSubsystem::Queue(AActor* Unit, int32 Code, const FString& Wav)
{
	if (bDialogue && !Scenario(Code))
	{
		++ChatterBlocked;
		return;
	}
	FVoice& V = Voices.FindOrAdd(Unit);
	const double Now = VoiceNow();
	// ACK_REPLACES: the superseded lines stop and leave the queue.
	AcksReplaced += V.Pending.RemoveAll([Code](const TPair<int32, FString>& P) { return ei::acks::replaces(Code, P.Key); });
	if (Now < V.Until && ei::acks::replaces(Code, V.Code))
	{
		if (UAudioComponent* C = V.Sound.Get())
		{
			C->Stop();
		}
		V.Until = Now;
		++AcksReplaced;
	}
	// GH-350. Fast game time can pass Until halfway through a spoken line.
	// The mixer plays speech at normal speed. Drop chatter while this
	// particular speaker is still audible, even after the script unblocks.
	if (Now < V.Until || !V.Pending.IsEmpty() || (Code == ei::acks::BORED && V.Playing()))
	{
		if (ei::acks::urgent(Code))
		{
			V.Pending.Add({Code, Wav});
			++AcksQueued;
		}
		else
		{
			++AcksDropped;
		}
		return;
	}
	Play(Unit, Code, Wav);
}

FString UEIAudioSubsystem::ScenarioLine(AActor* Voice, const FString& Prototype, const FString& Id, bool bBlock)
{
	if (!EnsureOpen())
	{
		return FString();
	}
	// Only the prototype's record (GameSound.voice_name).
	const ei::acks::Line* Line = ei::acks::scenarioLine(AckTable, {TCHAR_TO_UTF8(*Prototype)}, TCHAR_TO_UTF8(*Id));
	if (!Line)
	{
		++ScenarioMissing;
		return FString();
	}
	++ScenarioSaid;
	const FString Wav = UTF8_TO_TCHAR(Line->wav.c_str());
	if (Voice) Queue(Voice, bBlock ? ei::acks::SCENARIO_BLOCK : ei::acks::SCENARIO, Wav);
	else if (const ei::audio::Pcm* Pcm = Sfx(Wav)) UGameplayStatics::SpawnSound2D(this, MakeWave(*Pcm), 1.0f);
	return UTF8_TO_TCHAR(Line->id.c_str());
}

FString UEIAudioSubsystem::SayScenario(const UObject* WorldContext, AActor* Voice, const FString& Prototype, const FString& Id, bool bBlock)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	return Self ? Self->ScenarioLine(Voice, Prototype, Id, bBlock) : FString();
}

void UEIAudioSubsystem::Play(AActor* Unit, int32 Code, const FString& Wav)
{
	if (bDialogue && !Scenario(Code))
	{
		++ChatterBlocked;
		return;
	}
	FVoice& V = Voices.FindOrAdd(Unit);
	const double Now = VoiceNow();
	const double GameNow = GetWorld()->GetTimeSeconds();  // the units' attack channel runs on world time
	// AUD-e71294b: the attack lines (2, 0x1c) are not said over the unit's attack sound, as game_sound.gd _ack_play.
	const bool bAttackChannel = ei::acks::usesAttackChannel(Code);
	if (const FUnitVoice* Channel = bAttackChannel ? UnitStates.Find(Unit) : nullptr;
		Channel && ei::unitsound::voiceWaits(GameNow, Channel->AttackUntil))
	{
		++AcksAttackBusy;
		return;
	}
	// The mixer does not repeat a unit's line within 5000 ms.
	if (const double* Last = V.LastPlayed.Find(Wav); Last && Now - *Last < 5.0)
	{
		++AcksRepeated;
		return;
	}
	const ei::audio::Pcm* Pcm = Sfx(Wav);
	if (!Pcm)
	{
		++AcksSilent;
		return;
	}
	// game_sound.gd _ack_play: only the unit's last line is compared, so A, B, A plays the second A (AUD-94235da).
	V.LastPlayed.Reset();
	V.LastPlayed.Add(Wav, Now);
	V.Until = Now + Pcm->seconds();
	if (auto* Simulation = Cast<AEIUnit>(Unit); Simulation && Code == ei::acks::SCENARIO_BLOCK)
	{
		// The unit's flag goes with the line (GameUnit.blocked, one bit).
		V.BlockUntil = V.Until;
		Simulation->bScriptBlocked = true;
		++ScenarioBlocks;
	}
	++AcksPlayed;
	LastAck = FString::Printf(TEXT("0x%x %s"), Code, *Wav);
	// Playing is 2D, full volume, centred, in the speech category.
	if (Code == ei::acks::BORED && V.Playing()) ++BoredOverSpeech;
	V.Code = Code;
	V.Sound = UGameplayStatics::SpawnSound2D(this, MakeWave(*Pcm), 1.0f);
	if (Code == ei::acks::BORED && V.Playing()) ++BoredPlayed;
	// CL-561: a line said in the world moves the speaker's lips while it plays, as a conversation's (DialogueMouth):
	// the figure in the world, and so the bottom panel's figure, which copies its unit's speech (CopySpeechFrom).
	// Every seat plays its lines here, with its own body for the speaker.
	if (UEIFigureComponent* Lips = SpeakerFigure(Unit))
	{
		Lips->SetSpeaking(true);
		V.bLips = true;
	}
	if (bAttackChannel)
	{
		// units.set_attack: the line holds the attack channel, so the animation's attack sound waits for it. A unit
		// not yet heard is entered as out of range, so its first frame starts silently (UnitFrame).
		FUnitVoice* Channel = UnitStates.Find(Unit);
		if (!Channel)
		{
			Channel = &UnitStates.Add(Unit);
			Channel->bFar = true;
		}
		Channel->Attack = V.Sound;
		Channel->AttackUntil = GameNow + Pcm->seconds();
	}
}

float UEIAudioSubsystem::Speech(const UObject* WorldContext, const FString& Brief, int32 N)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	if (!Self)
	{
		return 0.0f;
	}
	StopSpeech(WorldContext);
	if (!Self->bSpeechOpened)
	{
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Self);
		if (!Data || !Data->IsOpen())
		{
			return 0.0f;
		}
		Self->bSpeechOpened = true;
		// Load audit LDP: each level read speech.res's index again at its first line. The archive is kept for the
		// process while its file and the speech overrides are those it was opened with (as the sfx store).
		static FString KeptPath;
		static std::map<std::string, std::string> KeptOverrides;
		static std::shared_ptr<ei::ResArchive> Kept;
		const std::string File = Data->Game().findFile("res/speech.res");
		const FString Path = UTF8_TO_TCHAR(File.c_str());
		const auto& Mounted = EIMods::Current().overrides;
		const auto Speech = Mounted.find("speech.res");
		const std::map<std::string, std::string> Overrides = Speech == Mounted.end() ? std::map<std::string, std::string>() : Speech->second;
		if (!Kept || KeptPath != Path || KeptOverrides != Overrides)
		{
			std::shared_ptr<ei::ResArchive> Opened = ei::ResArchive::open(File);
			if (Opened) EIMods::Overlay("speech.res", *Opened);
			Kept = Opened;
			KeptPath = Path;
			KeptOverrides = Overrides;
		}
		Self->SpeechArchive = Kept;
	}
	const ei::ResArchive* Archive = Self->SpeechArchive.get();
	const std::string Key = Archive ? ei::talk::speechKey([Archive](const std::string& K) { return Archive->has(K); },
		TCHAR_TO_UTF8(*Brief), N, FMath::RandRange(0, 1)) : std::string();
	if (Key.empty())
	{
		++Self->SpeechMissing;
		return 0.0f;
	}
	const ei::Bytes Bytes = Archive->read(Key);
	TArray<uint8> Data(Bytes.data(), int32(Bytes.size()));
	const uint64 Request = ++GSpeechRequests.FindOrAdd(Self);
	// AUD-cabb7c9: the whole line decoded on the game thread when it opened (5.8 ms for a median 9 s line, 29 ms for
	// the longest, 40 s). Its length comes from the frame headers (the same samples as the decode for every line of
	// speech.res) and the samples decode on a worker, as the music's do; a line stopped or replaced meanwhile is
	// dropped. A stream the headers do not describe still decodes here.
	ei::mp3::Length Length;
	if (ei::mp3::length(Data.GetData(), size_t(Data.Num()), Length) && Length.rate > 0 && Length.channels > 0)
	{
		++Self->SpeechPlayed;
		Self->LastSpeech = UTF8_TO_TCHAR(Key.c_str());
		// Pcm::seconds of the decoded samples.
		Self->LastSpeechSeconds = float(Length.samples * Length.channels) / float(Length.channels * Length.rate);
		++GEISpeechWorkerDecodes;
		Self->bSpeechPending = true;
		TWeakObjectPtr<UEIAudioSubsystem> Weak(Self);
		Async(EAsyncExecution::ThreadPool, [Weak, Request, Data = MoveTemp(Data)]()
			{
				TSharedRef<ei::audio::Pcm> Pcm = MakeShared<ei::audio::Pcm>();
				TArray<int16> Samples;
				int32 Channels = 1, Rate = 22050;
				const double T0 = FPlatformTime::Seconds();
				const bool bOk = UEIMusicSubsystem::DecodeMp3(Data, Samples, Channels, Rate);
				const float Ms = float((FPlatformTime::Seconds() - T0) * 1000.0);
				Pcm->channels = Channels;
				Pcm->rate = Rate;
				Pcm->samples.assign(Samples.GetData(), Samples.GetData() + Samples.Num());
				AsyncTask(ENamedThreads::GameThread, [Weak, Request, Pcm, bOk, Ms]()
					{
						UEIAudioSubsystem* Me = Weak.Get();
						const uint64* Current = Me ? GSpeechRequests.Find(Me) : nullptr;
						if (!Me || !Current || *Current != Request || !bOk)
						{
							// A line that failed to decode is over; a stopped or replaced one leaves the newer state.
							if (Me && Current && *Current == Request) Me->bSpeechPending = false;
							++GEISpeechDropped;
							return;
						}
						Me->bSpeechPending = false;
						Me->SpeechDecodeMs = Ms;
						++GEISpeechStarted;
						Me->SpeechSound = UGameplayStatics::SpawnSound2D(Me, Me->MakeWave(*Pcm), 1.0f);
					});
			});
		return Self->LastSpeechSeconds;
	}
	TArray<int16> Samples;
	int32 Channels = 1, Rate = 22050;
	const double T0 = FPlatformTime::Seconds();
	++GEISpeechGameThreadDecodes;
	if (!UEIMusicSubsystem::DecodeMp3(Data, Samples, Channels, Rate))
	{
		++Self->SpeechMissing;
		return 0.0f;
	}
	Self->SpeechDecodeMs = float((FPlatformTime::Seconds() - T0) * 1000.0);
	ei::audio::Pcm Pcm;
	Pcm.channels = Channels;
	Pcm.rate = Rate;
	Pcm.samples.assign(Samples.GetData(), Samples.GetData() + Samples.Num());
	++Self->SpeechPlayed;
	Self->LastSpeech = UTF8_TO_TCHAR(Key.c_str());
	Self->LastSpeechSeconds = Pcm.seconds();
	++GEISpeechStarted;
	Self->SpeechSound = UGameplayStatics::SpawnSound2D(Self, Self->MakeWave(Pcm), 1.0f);
	return Self->LastSpeechSeconds;
}

void UEIAudioSubsystem::StopSpeech(const UObject* WorldContext)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	if (!Self)
	{
		return;
	}
	++GSpeechRequests.FindOrAdd(Self);  // a line still decoding is not started (AUD-cabb7c9)
	if (Self->SpeechSound.IsValid())
	{
		Self->SpeechSound->Stop();
		++Self->SpeechStopped;
	}
	Self->SpeechSound.Reset();
	Self->bSpeechPending = false;
}

bool UEIAudioSubsystem::SpeechHeld(const UObject* WorldContext)
{
	const UEIAudioSubsystem* Self = Get(WorldContext);
	if (!Self) return false;
	const UAudioComponent* Sound = Self->SpeechSound.Get();
	return Self->bSpeechPending || (Sound && Sound->IsPlaying());
}

bool UEIAudioSubsystem::FollowsSpeech(const UObject* WorldContext)
{
	const UEIAudioSubsystem* Self = Get(WorldContext);
	const UWorld* World = Self ? Self->GetWorld() : nullptr;
	// The master volume is the device's primary volume, applied after the sounds: a line under master 0 still plays.
	return World && World->GetAudioDevice().IsValid() && EIOptions::Gain(EIOptions::ESound::Voice) > 0.0f;
}

void UEIAudioSubsystem::At(const UObject* WorldContext, const FString& Path, const FVector& Location)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	if (Self && Self->EnsureOpen())
	{
		++Self->ObjectSounds;
		Self->Play3D(Path, Location);
	}
}

void UEIAudioSubsystem::ScriptFx(const UObject* WorldContext, const FString& Path, const FVector& Location, float MinM, float MaxM)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	if (!Self || !Self->EnsureOpen() || Path.IsEmpty())
	{
		return;
	}
	if (!EIArenaHooks::SoundLocal(Self, Location))
	{
		return;
	}
	EIArenaHooks::Sound(Self, 2, Path, Location, MinM, MaxM, nullptr);
	++Self->ScriptFxSounds;
	Self->LastScriptFx = Path;
	if (const ei::audio::Pcm* Pcm = Self->Sfx(Path))
	{
		Self->Spawn3D(Self->MakeWave(*Pcm, false), Location, Self->AttenuationFor(MinM, MaxM));
	}
}

bool UEIAudioSubsystem::SpellSound(const UObject* WorldContext, const FString& Path, const FVector& Location, float MinM, float MaxM,
	TWeakObjectPtr<UAudioComponent>* OutPlaying)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	const ei::audio::Pcm* Pcm = Self && Self->EnsureOpen() && !Path.IsEmpty() ? Self->Sfx(Path) : nullptr;
	if (!Pcm || !EIArenaHooks::SoundLocal(Self, Location))
	{
		return false;
	}
	EIArenaHooks::Sound(Self, 2, Path, Location, MinM, MaxM, nullptr);
	++Self->SpellSoundsPlayed;
	UAudioComponent* Playing = Self->Spawn3D(Self->MakeWave(*Pcm, false), Location, Self->AttenuationFor(MinM, MaxM));
	if (OutPlaying) *OutPlaying = Playing;
	return true;
}

UAudioComponent* UEIAudioSubsystem::SpellLoop(const UObject* WorldContext, const FString& Path, const FVector& Location, float MinM, float MaxM)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	if (!Self || !Self->EnsureOpen() || !Self->Sfx(Path) || !EIArenaHooks::SoundLocal(Self, Location))
	{
		return nullptr;
	}
	++Self->SpellLoopsStarted;
	UAudioComponent* Loop = Self->PlayLoop(Path, Location, Self->AttenuationFor(MinM, MaxM), 1.0f);
	EIArenaHooks::Sound(Self, 3, Path, Location, MinM, MaxM, Loop);
	return Loop;
}

UAudioComponent* UEIAudioSubsystem::WeatherLoop(const UObject* WorldContext, const FString& Path, const FVector& Location, float MinM, float MaxM)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	if (!Self || !Self->EnsureOpen() || !Self->Sfx(Path))
	{
		return nullptr;
	}
	return Self->PlayLoop(Path, Location, Self->AttenuationFor(MinM, MaxM), 1.0f);
}

UAudioComponent* UEIAudioSubsystem::RainLoop(const UObject* WorldContext, float Volume)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	const FString Path = UTF8_TO_TCHAR(ei::weather::RainLoopSound);
	if (!Self || !Self->EnsureOpen() || !Self->Sfx(Path))
	{
		return nullptr;
	}
	// game.exe 0x4e3fc0 plays it without a position; a near-silent floor keeps the loop from being virtualised.
	return Self->Play2DPanned(Path, FMath::Max(Volume, 0.001f), 0.0f, true);
}

float UEIAudioSubsystem::SfxSeconds(const UObject* WorldContext, const FString& Path)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	const ei::audio::Pcm* Pcm = Self && Self->EnsureOpen() && !Path.IsEmpty() ? Self->Sfx(Path) : nullptr;
	return Pcm ? Pcm->seconds() : 0.0f;
}

void UEIAudioSubsystem::ScriptFxSource(const UObject* WorldContext, int32 Id, const FString& Path, const FVector& Location, float MinM, float MaxM)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	if (!Self || !Self->EnsureOpen())
	{
		return;
	}
	DeleteScriptFxSource(WorldContext, Id);
	--Self->ScriptFxSourcesDeleted;  // a replacement, not a deletion
	++Self->ScriptFxSources;
	Self->LastScriptFx = Path;
	if (UAudioComponent* C = Self->PlayLoop(Path, Location, Self->AttenuationFor(MinM, MaxM), 1.0f))
	{
		Self->FxSources.Add(Id, C);
	}
}

void UEIAudioSubsystem::DeleteScriptFxSource(const UObject* WorldContext, int32 Id)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	if (!Self)
	{
		return;
	}
	++Self->ScriptFxSourcesDeleted;
	if (TWeakObjectPtr<UAudioComponent> C; Self->FxSources.RemoveAndCopyValue(Id, C) && C.IsValid())
	{
		C->Stop();
	}
}

void UEIAudioSubsystem::Ui(const UObject* WorldContext, const FString& Path)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	if (!Self || !Self->EnsureOpen())
	{
		return;
	}
	++Self->UiSounds;
	Self->LastUi = Path;
	if (Self->UiLog.Num() >= 32) Self->UiLog.RemoveAt(0);
	Self->UiLog.Add(Path);
	if (const ei::audio::Pcm* Pcm = Self->Sfx(Path))
	{
		UGameplayStatics::PlaySound2D(Self, Self->MakeWave(*Pcm, false), 1.0f);
	}
}

FString UEIAudioSubsystem::VoicePreview(const UObject* WorldContext, const FString& Voice)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	if (!Self || Voice.IsEmpty() || (!Self->EnsureOpen() && Self->AckTable.empty()))
	{
		return FString();
	}
	const std::vector<std::string> Names{TCHAR_TO_UTF8(*Voice)};
	const std::vector<ei::acks::Line>* Lines = ei::acks::lines(Self->AckTable, Names, ei::acks::SELECTED);
	if (!Lines || Lines->empty())
	{
		Lines = ei::acks::lines(Self->AckTable, Names, ei::acks::MOVE);
	}
	if (!Lines || Lines->empty())
	{
		return FString();
	}
	// The audition says one of the lines the data can play: an acknowledgement may name a sound its archive lacks (the GOG
	// English sfx.res has no Acks\HMKT\Move\5.wav), and choosing the voice then said nothing one time in six. In play an
	// unreadable line stays silent, as in the original.
	TArray<TPair<FString, const ei::audio::Pcm*>> Readable;
	for (const ei::acks::Line& L : *Lines)
	{
		const FString Wav = UTF8_TO_TCHAR(L.wav.c_str());
		if (const ei::audio::Pcm* Pcm = Self->Sfx(Wav)) Readable.Emplace(Wav, Pcm);
	}
	if (!Readable.IsEmpty())
	{
		const auto& [Wav, Pcm] = Readable[FMath::RandRange(0, Readable.Num() - 1)];
		UGameplayStatics::PlaySound2D(Self, Self->MakeWave(*Pcm, true), 1.0f);
		Self->LastVoicePreview = Wav;
		return Wav;
	}
	UE_LOG(LogEIAudio, Warning, TEXT("voice preview: no line of %s can be read"), *Voice);
	return FString();
}

namespace
{
// SoundMixer.volume_pan: 100 within min, linear to 0 at max, by the HORIZONTAL distance (the original's gain and Godot's
// ignore the height of the sound and the listener; the camera height fades everything apart, Spatial). A vertical capsule
// far taller than any map: Unreal measures from its surface, which is the horizontal distance less min.
void HorizontalFalloff(FSoundAttenuationSettings& A, float MinM, float MaxM)
{
	A.AttenuationShape = EAttenuationShape::Capsule;
	A.AttenuationShapeExtents = FVector(1.0e7f, FMath::Min(MinM, MaxM) * 100.0f, 0.0f);  // half height, radius
	A.FalloffDistance = FMath::Max(1.0f, (MaxM - MinM) * 100.0f);
	A.DistanceAlgorithm = EAttenuationDistanceModel::Linear;
}
}

USoundAttenuation* UEIAudioSubsystem::UnitAttenuation()
{
	if (!Attenuation)
	{
		// SoundMixer.volume_pan: 100 within MIN_D, linear to 0 at MAX_D.
		Attenuation = NewObject<USoundAttenuation>(this);
		FSoundAttenuationSettings& A = Attenuation->Attenuation;
		A.bAttenuate = true;
		A.bSpatialize = true;
		HorizontalFalloff(A, ei::unitsound::MIN_D, ei::unitsound::MAX_D);
	}
	return Attenuation;
}

UAudioComponent* UEIAudioSubsystem::Play3D(const FString& Path, const FVector& At, float* OutSeconds)
{
	const ei::audio::Pcm* Pcm = Sfx(Path);
	if (OutSeconds)
	{
		*OutSeconds = Pcm ? Pcm->seconds() : 0.0f;
	}
	if (!Pcm)
	{
		++UnitMissing;
		return nullptr;
	}
	if (!bUnitSounds)
	{
		// Online autochess: the host's fight sound reaches its guests, whose own copy is off while the room fights.
		if (!EIArenaHooks::SoundLocal(this, At))
		{
			return nullptr;
		}
		EIArenaHooks::Sound(this, 1, Path, At, 0.0f, 0.0f, nullptr);
	}
	LastUnitSound = Path;
	// SoundMixer._start: a one-shot that would be silent is never started.
	if (bListenerSet && (ei::unitsound::volume(float(FVector::Dist2D(At, ListenerAt)) / 100.0f) == 0 || CamFadeNow <= 0.0f))
	{
		++OneShotsFar;
		return nullptr;
	}
	return Spawn3D(MakeWave(*Pcm, false), At, UnitAttenuation());
}

void UEIAudioSubsystem::OnlineReplaySound(int32 Kind, const FString& Path, const FVector& At, float MinM, float MaxM)
{
	if (!EnsureOpen()) return;
	if (Kind == 2) SpellSound(this, Path, At, MinM, MaxM);
	else Play3D(Path, At);
}

void UEIAudioSubsystem::PresentWeaponSound(const FString& Path, const FVector& At)
{
	++Impacts;
	LastImpact = Path;
	if (EnsureOpen()) Play3D(Path, At);
}

void UEIAudioSubsystem::Miss(AEIUnit* Unit)
{
	UEIAudioSubsystem* Self = Unit && Unit->Stats.bCharacter ? Get(Unit) : nullptr;
	if (!Self || !Self->EnsureOpen())
	{
		return;
	}
	if (UEIBriefingSubsystem::IsVillage(Unit))
	{
		++Self->VillageAttacksSilent;  // the miss sounds in the attack branch, silent in a village
		return;
	}
	// unit.gd strike_miss: the fact goes to every guest with the hits; each seat sounds it (ONE-miss).
	if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(Unit)) Session->QueueHitFeedback(*Unit, 0, ei::coopguest::HitMiss);
	Self->PresentMiss(Unit->GetActorLocation());
}

void UEIAudioSubsystem::PresentMiss(const FVector& At)
{
	++UnitMisses;
	if (EnsureOpen()) Play3D(TEXT("weapons\\miss.wav"), At);
}

FString UEIAudioSubsystem::Impact(AEIUnit* Target, AEIUnit* Source, int32 Part, float Amount)
{
	UEIAudioSubsystem* Self = Target && Source && Amount > 0.0001f ? Get(Target) : nullptr;
	UEIGameDataSubsystem* Data = Self ? UEIGameDataSubsystem::Get(Target) : nullptr;
	if (!Self || !Data || !Data->IsOpen())
	{
		return {};
	}
	const FEIUnitStats& A = Source->Stats;
	const FEIUnitStats& T = Target->Stats;
	const int32 Type = ei::impact::attackerType(A.bCharacter, A.HeldWeaponType, A.WeaponTypeId, A.RealWeaponType);
	std::map<int, std::string> Worn;
	if (T.bCharacter && Data->Game().db)
	{
		std::vector<std::string> Ids;
		for (const FString& Id : Target->Armors)
		{
			Ids.push_back(TCHAR_TO_UTF8(*Id));
		}
		Worn = ei::impact::wornMaterials(*Data->Game().db, Ids);
	}
	const std::string Path = ei::impact::path(Type, ei::impact::material(TCHAR_TO_UTF8(*T.SkinType), T.bCharacter, Worn, Part));
	if (Path.empty())
	{
		++Self->ImpactsSilent;
		return {};
	}
	Self->PresentWeaponSound(UTF8_TO_TCHAR(Path.c_str()), Target->GetActorLocation());
	return Self->LastImpact;
}

int64 UEIAudioSubsystem::FirstTorchId() const
{
	return Torches.IsEmpty() ? 0 : Torches[0].Id;
}

void UEIAudioSubsystem::TickTorches()
{
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	for (FTorch& T : Torches)
	{
		const bool bShown = !(Script && T.Id != 0) || Script->ShowsObject(T.Id);  // a removed torch is silent (AUD-ee8940c)
		if (bShown == T.bShown)
		{
			continue;
		}
		T.bShown = bShown;
		if (UAudioComponent* C = T.Loop.Get())
		{
			C->Stop();
			ZoneLoops.Remove(C);
			C->DestroyComponent();
		}
		T.Loop.Reset();
		if (bShown)
		{
			++TorchRestarts;
			T.Loop = PlayLoop(T.Wav, T.At, AttenuationFor(1.0f, FMath::Max(1.5f, T.Radius * 3.0f)), 1.0f, /*bAmbience=*/true);
		}
		else
		{
			++TorchStops;
		}
	}
}

void UEIAudioSubsystem::TickBored()
{
	// GameSound._bored_tick: each living party unit's idle counter.
	if (bDialogue)
	{
		return;
	}
	const UEIDaylightSubsystem* Day = GetWorld()->GetSubsystem<UEIDaylightSubsystem>();
	const UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(this);
	TMap<int64, int32> Flags;  // per player: game_sound.gd _sent_flags[u.controller] (PAR-3b115c9)
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	// GitHub #249: the original's server sends Bored (ack 0x29, CUnitServer::RunTick 0x552300) in a village too, but
	// the client hands unit speech only to the screen on top (CInterface3D::OnUnitSpeech 0x5f82a0): the battle screen
	// says it (0x6366b0 -> SayAck 0x6d83f0), the village's briefing screen drops it (0x5795f0, RET). The counters run.
	const bool bVillage = UEIBriefingSubsystem::IsVillage(this);
	++BoredTicks;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		AEIUnit* U = *It;
		const AEIUnitAI* AI = U->bPlayerUnit && U->IsAlive() ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
		if (!AI)
		{
			continue;
		}
		FString Held = U->Weapons.IsEmpty() ? FString() : U->Weapons[0];
		Held.Split(TEXT("@"), &Held, nullptr);
		ei::acks::Bored& B = BoredStates.FindOrAdd(U);
		const int32 Roll = bBoredSmoke ? 0 : int32(FMath::Rand());
		const int64 Owner = EICoopCommand::Commander(U);
		if (!Flags.Contains(Owner)) Flags.Add(Owner, Music ? Music->CombatFlagFor(Owner) : 0);
		if (ei::acks::boredStep(B, U->Gait(), TCHAR_TO_UTF8(*Held.ToLower()), AI->IsIdle(), Roll, Flags[Owner]))
		{
			// GitHub #249: 0x6d83f0 drops the due line unless the shown clip is a run, walk or idle (the counter
			// is reset all the same). A hero standing in a village shows its special idle there.
			const ei::anim::AdbClip* Rec = Data && U->Figure ? Data->AdbRecord(U->Figure->Template(), U->Figure->CurrentClip()) : nullptr;
			BoredLastClip = U->Figure ? U->Figure->Template() + TEXT("/") + U->Figure->CurrentClip() : FString();
			BoredLastClipCode = Rec ? int64(Rec->code) : -1;
			if (bVillage || (Rec && !ei::acks::boredClipAllowed(Rec->code)))
			{
				++BoredGated;
				BoredMaxCounter = FMath::Max(BoredMaxCounter, B.counter);
				continue;
			}
			const float Hour = Day ? Day->ShownHourOr(12.0f) : 12.0f;
			// GitHub #233: the shown rain or snow picks the weather lines (game.exe 0x56d9f0).
			const AEIRainSnow* Weather = AEIRainSnow::Find(this);
			const int64 Context = int64(ei::acks::boredContext(U->Gait(), Day ? Day->Zone.allod : std::string(), Hour,
				Day && Day->Zone.sky == "cave", Weather ? Weather->Shown() : 0));
			const auto Delivery = Ack(U, ei::acks::BORED, -1, Context);
			if (Delivery == EEIAckDelivery::Routed) ++BoredRouted;
			if (Delivery == EEIAckDelivery::Local) ++BoredSaid;
		}
		BoredMaxCounter = FMath::Max(BoredMaxCounter, B.counter);
	}
	for (auto It = BoredStates.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
}

void UEIAudioSubsystem::UpdateListener()
{
	if (auto Arena = AEIArenaGameMode::Get(this))
	{
		auto S = Arena->State(); auto PC = (GEngine ? GEngine->GetFirstLocalPlayerController(GetWorld()) : nullptr); if (!S || !PC) return;
		auto P = ei::arena::boardWorld(S->Watched,{32,32}); const float A = FMath::DegreesToRadians(S->CameraYaw);
		ListenerAt = FVector(P.x*100,-P.y*100,200); ListenerForward = FVector(-FMath::Sin(A),-FMath::Cos(A),0); ListenerRight = FVector(FMath::Cos(A),-FMath::Sin(A),0);
		PC->SetAudioListenerOverride(nullptr,ListenerAt,ListenerForward.Rotation()); bListenerSet = true; return;
	}
	// GameSound._update_listener: the camera's look-at point 2 m above the
	// ground, facing along the view axis.
	// The local player's own controller: on a co-op host a travel can put a guest's controller first in the world's list
	// (CL-170: the listener froze on another view and every impact judged silent until a reload).
	APlayerController* PC = (GEngine ? GEngine->GetFirstLocalPlayerController(GetWorld()) : nullptr);
	if (!PC)
	{
		return;
	}
	const AEICameraPawn* Cam = Cast<AEICameraPawn>(PC->GetViewTarget());
	FVector P;
	FRotator View;
	if (Cam && Cam->Camera)
	{
		// CL-415: a direct view (first or third person, the host's unit or a guest's replica) hears from its subject and
		// faces the view, as direct_control.gd's rig stands on the subject (game_sound.gd _update_listener). The camera
		// pawn itself stays where the tactical view left it, so in first person the listener fell behind as the hero
		// walked on, and Play3D's impacts grew quiet, then went unstarted as out of hearing.
		const AActor* Subject = Cam->DirectSubject();
		P = Subject ? Subject->GetActorLocation() : Cam->GetActorLocation();
		if (const AEIMapActor* M = Map.Get())
		{
			P.Z = M->HeightAtEI(float(P.X / 100.0), float(-P.Y / 100.0)) * 100.0f + 200.0f;
		}
		View = Subject ? Cam->DirectAim() : Cam->Camera->GetComponentRotation();
	}
	else if (const AActor* Held = PC->GetViewTarget())
	{
		// rig.held: a held view (a dialogue shot, a replica's camera) hears from its eye (AUD-72cfb23). Before, the
		// listener stayed where the camera pawn had been, so every impact could be judged out of hearing (CL-170).
		Held->GetActorEyesViewPoint(P, View);
		if (const UCameraComponent* Lens = Held->FindComponentByClass<UCameraComponent>())
		{
			P = Lens->GetComponentLocation();
			View = Lens->GetComponentRotation();
		}
	}
	else
	{
		return;
	}
	PC->SetAudioListenerOverride(nullptr, P, View);
	ListenerAt = P;
	ListenerForward = FRotator(0.0, View.Yaw, 0.0).Vector();
	ListenerRight = FRotator(0.0, View.Yaw + 90.0, 0.0).Vector();
	bListenerSet = true;
	ListenerSetAt = GetWorld()->GetRealTimeSeconds();
	UpdateSpatialFade();
	FollowPannedOneShots();
}

UAudioComponent* UEIAudioSubsystem::Spawn3D(USoundBase* Wave, const FVector& At, USoundAttenuation* Att)
{
	return Spatial(UGameplayStatics::SpawnSoundAtLocation(this, Wave, At, FRotator::ZeroRotator, CamFadeNow, 1.0f, 0.0f, Att), 1.0f);
}

UAudioComponent* UEIAudioSubsystem::Spatial(UAudioComponent* C, float Volume)
{
	if (!C) return nullptr;
	if (SpatialVolumes.Num() >= 256)
	{
		for (auto It = SpatialVolumes.CreateIterator(); It; ++It) if (!It.Key().IsValid()) It.RemoveCurrent();
	}
	SpatialVolumes.Add(C, Volume);
	C->SetVolumeMultiplier(Volume * CamFadeNow);
	return C;
}

void UEIAudioSubsystem::UpdateSpatialFade()
{
	// SoundMixer._cam_fade on the listener's height: whole below 30 m, none from 70 m.
	const float Fade = ei::ambient::camFade(float(ListenerAt.Z / 100.0));
	if (FMath::Abs(Fade - CamFadeNow) < 1.0e-4f) return;
	CamFadeNow = Fade;
	++SpatialFadeUpdates;
	for (auto It = SpatialVolumes.CreateIterator(); It; ++It)
	{
		if (UAudioComponent* C = It.Key().Get()) C->SetVolumeMultiplier(It.Value() * Fade);
		else It.RemoveCurrent();
	}
}

USoundAttenuation* UEIAudioSubsystem::AttenuationFor(float MinM, float MaxM, bool bAttenuate)
{
	const FString Key = FString::Printf(TEXT("%g/%g/%d"), MinM, MaxM, bAttenuate ? 1 : 0);
	if (const TObjectPtr<USoundAttenuation>* Hit = Attenuations.Find(Key))
	{
		return *Hit;
	}
	USoundAttenuation* Att = NewObject<USoundAttenuation>(this);
	FSoundAttenuationSettings& A = Att->Attenuation;
	A.bAttenuate = bAttenuate;
	A.bSpatialize = true;
	HorizontalFalloff(A, MinM, MaxM);  // silent past max (AUD-2cef429)
	Attenuations.Add(Key, Att);
	return Att;
}

FVector UEIAudioSubsystem::PanPoint(float Pan) const
{
	// The original's pan is negative right of the view; it folds what is
	// behind to the front, so the point stays on the front half circle.
	const float P = FMath::Clamp(-Pan / 100.0f, -1.0f, 1.0f);
	return ListenerAt + (ListenerRight * P + ListenerForward * FMath::Sqrt(1.0f - P * P)) * 100.0f;
}

UAudioComponent* UEIAudioSubsystem::PlayLoop(const FString& Path, const FVector& At, USoundAttenuation* Att, float Volume, bool bAmbience)
{
	const TSharedPtr<ei::audio::Pcm> Pcm = SfxShared(Path);
	if (!Pcm)
	{
		return nullptr;
	}
	PruneLoops();
	USoundWaveProcedural* Wave = MakeLoopWave(Pcm);
	UAudioComponent* C = bAmbience ? PlayAmbientWave(Wave, At, Att, Volume, true)
		: UGameplayStatics::SpawnSoundAtLocation(this, Wave, At, FRotator::ZeroRotator, Volume, 1.0f, 0.0f, Att, nullptr, false);
	if (C)
	{
		EIAudioRetain::HoldWhile(Wave, C);  // released once the loop's component is gone (PruneLoops, the world's end)
		ZoneLoops.Add(C);
		if (Att && Att->Attenuation.bAttenuate) Spatial(C, Volume);
	}
	return C;
}

UAudioComponent* UEIAudioSubsystem::PlayAmbientWave(USoundWaveProcedural* Wave, const FVector& At, USoundAttenuation* Att, float Volume, bool bLoop)
{
	UWorld* World = GetWorld();
	if (!GEngine || !GEngine->UseSound() || !World || !World->bAllowAudioPlayback || World->IsNetMode(NM_DedicatedServer)) return nullptr;
	FAudioDevice::FCreateComponentParams Params(World);
	Params.SetLocation(At);
	Params.AttenuationSettings = Att;
	UAudioComponent* Component = FAudioDevice::CreateComponent(Wave, Params);
	if (Component)
	{
		// Unreal uses this flag to keep a sound playing while the world is paused.
		Component->SetUISound(true);
		Component->bAllowSpatialization = Params.ShouldUseAttenuation();
		Component->bAutoDestroy = !bLoop;
		Component->SetVolumeMultiplier(Volume);
		Component->Play();
	}
	return Component;
}

UAudioComponent* UEIAudioSubsystem::Play2DPanned(const FString& Path, float Volume, float Pan, bool bLoop)
{
	USoundAttenuation* Att = AttenuationFor(0.0f, 1.0f, false);
	if (bLoop)
	{
		return PlayLoop(Path, PanPoint(Pan), Att, Volume, /*bAmbience=*/true);
	}
	const ei::audio::Pcm* Pcm = Sfx(Path);
	UAudioComponent* C = Pcm ? PlayAmbientWave(MakeWave(*Pcm, false), PanPoint(Pan), Att, Volume, false) : nullptr;
	if (C) PannedOneShots.Add({C, Pan});  // SoundMixer passes a stereo pan: it follows the listener
	return C;
}

void UEIAudioSubsystem::FollowPannedOneShots()
{
	// A finished one-shot destroys itself (bAutoDestroy), so its entry goes with it.
	PannedOneShots.RemoveAll([](const TPair<TWeakObjectPtr<UAudioComponent>, float>& S) { return !S.Key.IsValid() || !S.Key->IsRegistered(); });
	for (const TPair<TWeakObjectPtr<UAudioComponent>, float>& S : PannedOneShots) S.Key->SetWorldLocation(PanPoint(S.Value));
}

int32 UEIAudioSubsystem::AmbientCount(int32 Type)
{
	// AmbientSound._count: ambient\<set>\<type>\day\1.wav, 2.wav ... while they exist.
	if (const int32* N = AmbientCounts.Find(Type))
	{
		return *N;
	}
	int32 N = 0;
	for (;; ++N)
	{
		std::string P = ei::ambient::oneShotPath(TCHAR_TO_UTF8(*AmbientSet), Type, "day", N + 1);
		std::replace(P.begin(), P.end(), '\\', '/');
		if (!SfxArchive || !SfxArchive->has(P))
		{
			break;
		}
	}
	AmbientCounts.Add(Type, N);
	return N;
}

void UEIAudioSubsystem::StartZone()
{
	const AEIMapActor* M = Map.Get();
	const UEIDaylightSubsystem* Day = GetWorld()->GetSubsystem<UEIDaylightSubsystem>();
	if (!M || !M->TerrainData())
	{
		return;
	}
	// A map without a zone record keeps the Gipat set (ei::daylight::zoneOfMap).
	const bool bDungeon = Day && Day->Zone.sky == "cave";
	const std::string Allod = Day ? Day->Zone.allod : std::string();
	bZoneStarted = true;
	// GameSound: mixer.set_reverb(the zone's sky is the cave).
	bCaveZone = bDungeon;
	EnsureSubmixes();
	ApplyEffects();
	AmbientSet = UTF8_TO_TCHAR(ei::ambient::setName(Allod, bDungeon).c_str());
	const double Now = GetWorld()->GetRealTimeSeconds();
	// Ambient rolls during pause must not consume the simulation's random stream.
	AmbientRandom.Initialize(int32(FPlatformTime::Cycles()));
	if (const ei::Mob* Mob = M->MobData())
	{
		// .mob SOUND objects: a loop of the first wave (inner / outer radius),
		// or with the random flag a randomized source of all of them.
		for (const ei::MobSound& S : Mob->sounds)
		{
			if (S.waves.empty())
			{
				continue;
			}
			const FVector At(S.position.x * 100.0f, -S.position.y * 100.0f, S.position.z * 100.0f);
			if (S.random)
			{
				if (RandomSources.Num() >= 16)  // SoundMixer.add_random keeps 16
				{
					continue;
				}
				FRandomSource R;
				for (const std::string& W : S.waves)
				{
					R.Waves.Add(UTF8_TO_TCHAR(W.c_str()));
				}
				R.At = At;
				R.Inner = float(S.inner);
				R.Outer = float(S.outer);
				R.MinMs = float(S.minMs);
				R.MaxMs = float(S.maxMs);
				R.Last = Now;
				RandomSources.Add(MoveTemp(R));
				++MobRandomSources;
			}
			else
			{
				++MobLoops;
				PlayLoop(UTF8_TO_TCHAR(S.waves[0].c_str()), At, AttenuationFor(float(S.inner), float(S.outer)), 1.0f, /*bAmbience=*/true);
			}
		}
		// Torches loop their fire sound at the object: 1 m / radius (size x 10) x 5.
		for (const ei::MobObject& O : Mob->objects)
		{
			if (O.kind != "TORCH" || O.torchSound.empty())
			{
				continue;
			}
			const float Ground = M->HeightAtEI(O.position.x, O.position.y);
			FTorch T;
			T.Id = int64(O.nid);
			T.Wav = UTF8_TO_TCHAR(O.torchSound.c_str());
			T.At = FVector(O.position.x * 100.0f, -O.position.y * 100.0f, (Ground + O.position.z) * 100.0f);
			T.Radius = O.torchStrength * 10.0f;
			++TorchLoops;
			T.Loop = PlayLoop(T.Wav, T.At, AttenuationFor(1.0f, FMath::Max(1.5f, T.Radius * 5.0f)), 1.0f, /*bAmbience=*/true);
			Torches.Add(T);
		}
	}
}

void UEIAudioSubsystem::SilenceForGameOver(const UObject* WorldContext)
{
	UEIAudioSubsystem* Self = Get(WorldContext);
	if (!Self) return;
	StopSpeech(WorldContext);
	Self->bGameOverSilent = true;
	for (const TObjectPtr<UAudioComponent>& L : Self->ZoneLoops)
	{
		if (!IsValid(L)) continue;
		L->Stop();
		L->DestroyComponent();
		++Self->GameOverLoopsStopped;
	}
	Self->ZoneLoops.Reset();
	Self->AmbientSlots.Reset();
	for (FTorch& T : Self->Torches) T.Loop.Reset();
}

void UEIAudioSubsystem::TickZoneAmbience(double TerrainDelta, double RealDelta)
{
	if (bGameOverSilent) return;  // PAR-14f779f: terrain->StopAmbience() behind the game-over box
	// Terrain votes every 55 ms. Original random emitters poll a real-time clock every 100 ms.
	AmbientAcc = FMath::Min(AmbientAcc + TerrainDelta, 0.5);
	for (; AmbientAcc >= 0.055; AmbientAcc -= 0.055) TickAmbient();
	RandomAcc = FMath::Min(RandomAcc + RealDelta, 0.5);
	for (; RandomAcc >= 0.1; RandomAcc -= 0.1) TickRandomSources();
}

void UEIAudioSubsystem::TickAmbient()
{
	const AEIMapActor* M = Map.Get();
	const ei::Terrain* T = M ? M->TerrainData() : nullptr;
	if (!T || !bListenerSet)
	{
		return;
	}
	++AmbientTicks;
	const float Lx = float(ListenerAt.X / 100.0), Ly = float(-ListenerAt.Y / 100.0), Lz = float(ListenerAt.Z / 100.0);
	const ei::ambient::Vote V = ei::ambient::vote(Lx, Ly, Lz,
		[T, &Counts = GAmbientCounts.FindOrAdd(this)](int Sx, int Sy) { return Counts(*T, Sx, Sy); },
		[M](float X, float Y) { return M->HeightAtEI(X, Y); });
	const UEIDaylightSubsystem* Day = GetWorld()->GetSubsystem<UEIDaylightSubsystem>();
	const float Hour = Day ? Day->ShownHourOr(12.0f) : 12.0f;
	const float Fade = ei::ambient::camFade(Lz);
	// The view and right axes in EI xy (Unreal y is EI -y).
	const float Vx = float(ListenerForward.X), Vy = float(-ListenerForward.Y), Rx = float(ListenerRight.X), Ry = float(-ListenerRight.Y);
	TArray<FAmbientSlot> Old = MoveTemp(AmbientSlots);
	AmbientSlots.Reset();
	AmbientTop.Reset();
	for (const ei::ambient::Voice& Voice : V.top)
	{
		const float Lim = float(ei::ambient::TYPES[Voice.type].panLimit);
		const float Pan = FMath::RoundHalfToEven(FMath::Clamp(ei::ambient::screenPan(Voice.dir.x, Voice.dir.y, Vx, Vy, Rx, Ry), -Lim, Lim));
		AmbientTop += FString::Printf(TEXT("%d:%d "), Voice.type, Voice.vol);
		++AmbientTypeTicks.FindOrAdd(Voice.type);
		// The one-shot: chance % per tick, from a random sector of this type,
		// +-16 m around its centre, 3D (32 / 48 m).
		if (AmbientRandom.RandRange(1, 100) <= ei::ambient::TYPES[Voice.type].chance)
		{
			const int32 N = AmbientCount(Voice.type);
			TArray<const ei::ambient::Cell*> Cells;
			for (const ei::ambient::Cell& C : V.cells)
			{
				if (C.type == Voice.type)
				{
					Cells.Add(&C);
				}
			}
			if (N > 0 && Cells.Num() > 0)
			{
				const ei::ambient::Cell& C = *Cells[AmbientRandom.RandRange(0, Cells.Num() - 1)];
				const std::string Path = ei::ambient::oneShotPath(TCHAR_TO_UTF8(*AmbientSet), Voice.type, ei::ambient::daytime(Hour),
					AmbientRandom.RandRange(1, N));
				const float S = ei::ambient::ONESHOT_SPREAD;
				const FVector At((Lx + C.rel.x + AmbientRandom.FRandRange(-S, S)) * 100.0f, -(Ly + C.rel.y + AmbientRandom.FRandRange(-S, S)) * 100.0f,
					(Lz + C.rel.z) * 100.0f);
				if (const ei::audio::Pcm* Pcm = Sfx(UTF8_TO_TCHAR(Path.c_str())))
				{
					++AmbientOneShots;
					Spatial(PlayAmbientWave(MakeWave(*Pcm, false), At, AttenuationFor(ei::ambient::ONESHOT_MIN, ei::ambient::ONESHOT_MAX), 1.0f, false), 1.0f);
				}
			}
		}
		// A type still in the top three keeps its loop (new volume and pan);
		// a new one starts its circle.wav; the others stop.
		FAmbientSlot Slot;
		Slot.Type = Voice.type;
		Slot.Volume = float(Voice.vol) / 100.0f * Fade;
		Slot.Pan = Pan;
		const int32 Kept = Old.IndexOfByPredicate([&](const FAmbientSlot& O) { return O.Type == Voice.type; });
		if (Kept != INDEX_NONE)
		{
			Slot.Loop = Old[Kept].Loop;
			Old.RemoveAt(Kept);
			if (UAudioComponent* C = Slot.Loop.Get())
			{
				C->SetVolumeMultiplier(FMath::Max(Slot.Volume, 0.001f));
				C->SetWorldLocation(PanPoint(Pan));
			}
		}
		else
		{
			++AmbientLoopsStarted;
			Slot.Loop = Play2DPanned(UTF8_TO_TCHAR(ei::ambient::loopPath(TCHAR_TO_UTF8(*AmbientSet), Voice.type).c_str()),
				FMath::Max(Slot.Volume, 0.001f), Pan, true);
		}
		AmbientSlots.Add(Slot);
	}
	for (FAmbientSlot& O : Old)
	{
		++AmbientLoopsStopped;
		if (UAudioComponent* C = O.Loop.Get())
		{
			C->Stop();
			ZoneLoops.Remove(C);
			C->DestroyComponent();
		}
	}
}

void UEIAudioSubsystem::TickRandomSources()
{
	const double Now = GetWorld()->GetRealTimeSeconds();
	for (FRandomSource& R : RandomSources)
	{
		const float D = float(FVector::Dist2D(R.At, ListenerAt) / 100.0);
		if (ei::ambient::randomSourceDue(D, R.Inner, R.Outer, R.MinMs, R.MaxMs, float((Now - R.Last) * 1000.0), int32(AmbientRandom.GetUnsignedInt() & MAX_int32)))
		{
			R.Last = Now;
			++MobRandomPlays;
			// 2D, volume 50 + rand % 51, pan rand % 101.
			Play2DPanned(R.Waves[AmbientRandom.RandRange(0, R.Waves.Num() - 1)], float(50 + AmbientRandom.RandRange(0, 50)) / 100.0f,
				float(AmbientRandom.RandRange(0, 100)), false);
		}
	}
}

bool UEIAudioSubsystem::StepsOffTerrain(const AEIMapActor& Map, float X, float Y)
{
	return ei::unitsound::stepsOffTerrain(Map.StandableHeightAtEI(X, Y), Map.HeightAtEI(X, Y));
}

FString UEIAudioSubsystem::StepPath(const EIUnitView::Presentation& U,const FSoundProfile& Profile,bool Crawling)
{
	const AEIMapActor* M = Map.Get();
	const ei::Terrain* T = M ? M->TerrainData() : nullptr;
	const FVector Foot = U.Figure->GetComponentLocation();
	const float X = float(Foot.X / 100.0), Y = float(-Foot.Y / 100.0);
	const FVector2D Local = M ? M->TerrainLocalEI(X,Y) : FVector2D(X,Y);
	const int32 Ground = T ? T->groundType(float(Local.X), float(Local.Y)) : 0;
	// A unit off the terrain (a bridge, a low deck) steps on stone: the map's ground against its terrain there.
	const bool bOff = M && StepsOffTerrain(*M, X, Y);
	std::vector<std::string> Paths;
	for (const FString& S : Profile.StepsPath)
	{
		Paths.push_back(TCHAR_TO_UTF8(*S));
	}
	const std::string Path = ei::unitsound::stepPath(Paths, Ground, bOff, Crawling,
		[this](const std::string& Dir)
		{
			const FString Key = UTF8_TO_TCHAR(Dir.c_str());
			if (const int32* N = StepCounts.Find(Key))
			{
				return int(*N);
			}
			const int32 N = SfxArchive ? ei::audio::dirCount(*SfxArchive, Dir) : 0;
			StepCounts.Add(Key, N);
			return int(N);
		},
		int(FMath::Rand()));
	UnitStepsOffTerrain += bOff && !Path.empty() ? 1 : 0;
	UnitCrawlSteps += Path.find("crawl") != std::string::npos ? 1 : 0;
	return UTF8_TO_TCHAR(Path.c_str());
}

void UEIAudioSubsystem::UnitFrame(const EIUnitView::Presentation& U,const FSoundProfile& Profile,FUnitVoice& St,const ei::anim::AdbClip& Rec,float Prev,float Cur)
{
	using namespace ei::unitsound;
	const int32 Act = int32(Rec.action());
	auto Stop = [this](TWeakObjectPtr<UAudioComponent>& C)
	{
		if (UAudioComponent* A = C.Get(); A && A->IsPlaying())
		{
			A->Stop();
			++UnitSoundsStopped;
		}
		C.Reset();
	};
	const double Now = GetWorld()->GetTimeSeconds();
	if (Act == WALK || Act == RUN)
	{
		UnitStepsSilenced += U.Silenced && stepSounds(Rec.steps, Prev, Cur) ? 1 : 0;
		if (stepHeard(Rec.steps, Prev, Cur, U.Silenced))
		{
			const FString Path = StepPath(U,Profile,(Rec.code & 0x38000u)==ei::anim::ST_LIE);
			if (!Path.IsEmpty())
			{
				++UnitSteps;
				Play3D(Path, U.Figure->GetComponentLocation());
			}
		}
		return;
	}
	if (Act == ATTACK && UEIBriefingSubsystem::IsVillage(this))
	{
		++VillageAttacksSilent;  // no attack sound at all in a village ("brief" zone)
		return;
	}
	if (Act == ATTACK)
	{
		Stop(St.Idle);
		St.IdleUntil = 0.0;
		// AUD-d59c337: unit_sounds.gd ACT_ATTACK: a blow rolled a miss at the swing's start sounds "weapons\miss.wav" when
		// the clip crosses its sound frame, besides the attack voice (the original's miss branch, 534b60). The host's
		// unit decides it; Miss sends it to every guest.
		if (AEIUnit* Native = Cast<AEIUnit>(U.Actor); Native && Native->bStrikeMiss && voiceFrame(Rec.soundFrame, Prev, Cur))
		{
			Native->bStrikeMiss = false;
			++Native->MissesAtSoundFrame;
			Miss(Native);
		}
	}
	else if (Act == DEATH)
	{
		Stop(St.Idle);
		Stop(St.Attack);
		St.AttackUntil = St.IdleUntil = 0.0;
	}
	// _voice: one of the record's sound numbers at its sound frame.
	const int32 Count = soundCount(Rec.sounds);
	if (!voiceFrame(Rec.soundFrame, Prev, Cur) || Count == 0)
	{
		return;
	}
	if (bDialogue)
	{
		++DialogueVoicesSkipped;
		return;
	}
	const int32 N = Rec.sounds[size_t(FMath::RandRange(0, Count - 1))];
	const FString& WeaponType = U.Figure->WeaponType();
	const bool bBow = Profile.bCharacter && (WeaponType == TEXT("bow") || WeaponType == TEXT("crossbow"));
	if (Act == IDLE && FMath::RandRange(0, 99) >= Profile.IdleSoundP)
	{
		return;
	}
	if (Act == ATTACK && !bBow && FMath::RandRange(0, 99) >= Profile.AttackSoundP)
	{
		return;
	}
	const std::string Path = voicePath(Act, Rec.code, TCHAR_TO_UTF8(*Profile.VoiceDir), N, bBow);
	if (Path.empty())
	{
		return;
	}
	if (Act == ATTACK && voiceWaits(Now, St.AttackUntil))
	{
		++UnitAttackBusy;  // only one attack sound per unit at a time
		return;
	}
	if (Act == IDLE && voiceWaits(Now, St.IdleUntil))
	{
		++UnitIdleBusy;  // CL-150: nor an idle voice over the last one
		return;
	}
	++UnitVoices;
	++UnitVoicesByAct.FindOrAdd(Act);
	float Seconds = 0.0f;
	UAudioComponent* C = Play3D(UTF8_TO_TCHAR(Path.c_str()), U.Centre(), &Seconds);
	if (Act == ATTACK)
	{
		St.Attack = C;
		St.AttackUntil = Now + Seconds;
	}
	else if (Act == IDLE)
	{
		St.Idle = C;
		St.IdleUntil = Now + Seconds;
		UE_LOG(LogEIAudio, VeryVerbose, TEXT("Idle voice actor=%s start=%.4f duration=%.4f component=%d path=%s"),
			*U.Actor->GetName(), Now, Seconds, C != nullptr, UTF8_TO_TCHAR(Path.c_str()));
	}
}

void UEIAudioSubsystem::TickUnits()
{
	TGuardValue<bool> UnitSounds(bUnitSounds, true);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !EnsureOpen())
	{
		return;
	}
	if (auto Arena = AEIArenaGameMode::Get(this)) Map = Arena->Map;
	if (!Map.IsValid())
	{
		TActorIterator<AEIMapActor> It(GetWorld());
		Map = It ? *It : nullptr;
	}
	UpdateListener();
	++Stamp;
	int32 Heard = 0;
	EIUnitView::ForEachPresentation(*GetWorld(),[&](const EIUnitView::Presentation& U)
	{
		if (auto Arena = AEIArenaGameMode::Get(this))
		{
			const auto* Board = Arena->BoardFor(Cast<AEIUnit>(U.Actor));
			const auto* State = Arena->State();
			if (!Board || !State || State->bLanding || Board->Player != State->Watched || !Board->IsPresentingCombat()) return;
		}
		if (!U.Figure)
		{
			return;
		}
		FUnitVoice* St = UnitStates.Find(U.Actor);
		// A unit beyond MAX_D would sound at volume 0: skipped, resynchronised
		// without a sound when it comes back in range.
		if (bListenerSet && FVector::Dist2D(U.Centre(), ListenerAt) > ei::unitsound::MAX_D * 100.0f)
		{
			if (St)
			{
				St->Seen = Stamp;
				St->bFar = true;
			}
			++UnitFar;
			return;
		}
		const FString& Clip = U.Figure->CurrentClip();
		if (Clip.IsEmpty())
		{
			if (St)
			{
				St->Seen = Stamp;
				St->bFar = true;
			}
			return;
		}
		const float Cur = U.Figure->ClipFrame();
		if (!St || St->bFar)  // first sight / back in range: no sound
		{
			FUnitVoice& New = St ? *St : UnitStates.Add(U.Actor);
			New.Clip = Clip;
			New.Frame = Cur;
			New.Seen = Stamp;
			New.bFar = false;
			return;
		}
		St->Seen = Stamp;
		++Heard;
		float Prev = St->Frame;
		if (Clip != St->Clip)  // a new clip record: the previous frame restarts at 0
		{
			St->Clip = Clip;
			Prev = 0.0f;
		}
		St->Frame = Cur;
		if (Cur == Prev || !U.Visible)
		{
			return;
		}
		const ei::anim::AdbClip* Rec = Data->AdbRecord(U.Figure->Template(), Clip);
		if (Rec && ei::unitsound::sounding(int(Rec->action())))
		{
			const FString Prototype=U.Prototype(),Voice=U.VoicePrototype();
            // AUD-5a0db2b: the voice folder is the chosen voice's; steps and the rest stay the face's own.
            const FString Key=Voice==Prototype?Prototype:Prototype+TEXT("|")+Voice;
            FSoundProfile* Profile=SoundProfiles.Find(Key);
            if(!Profile) {
                const auto Stats=Data->UnitStats(Prototype);
                const auto Spoken=Voice==Prototype?Stats:Data->UnitStats(Voice);
                Profile=&SoundProfiles.Add(Key,{Spoken.bFound?Spoken.VoiceDir:Stats.VoiceDir,Stats.StepsPath,Stats.IdleSoundP,Stats.AttackSoundP,Stats.bCharacter});
            }
            UnitFrame(U,*Profile,*St,*Rec,Prev,Cur);
		}
	});
	UnitsHeard = FMath::Max(UnitsHeard, Heard);
	for (auto It = UnitStates.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || It.Value().Seen != Stamp)
		{
			It.RemoveCurrent();
		}
	}
}

void UEIAudioSubsystem::SilenceForDialogue()
{
	// UnitSounds.silence_dialogue: the idle and attack voices stop;
	// _silence_chatter: queued and playing lines stop except the Scenario
	// ones, and the Bored counters start again.
	++DialogueStarts;
	auto Stop = [this](TWeakObjectPtr<UAudioComponent>& C)
	{
		if (C.IsValid())
		{
			C->Stop();
			++DialogueStopped;
		}
		C.Reset();
	};
	for (auto& [Unit, St] : UnitStates)
	{
		Stop(St.Idle);
		Stop(St.Attack);
		St.AttackUntil = St.IdleUntil = 0.0;
	}
	const double Now = VoiceNow();
	for (auto& [Unit, V] : Voices)
	{
		V.Pending.RemoveAll([](const TPair<int32, FString>& P) { return !Scenario(P.Key); });
		if (Now < V.Until && !Scenario(V.Code))
		{
			Stop(V.Sound);
			V.Until = Now;
		}
	}
	BoredStates.Empty();
}

void UEIAudioSubsystem::Tick(float DeltaTime)
{
	const double RealTime = GetWorld()->GetRealTimeSeconds();
	const double RealDelta = RealTime - LastAmbientRealTime;
	LastAmbientRealTime = RealTime;
	// Master volume below 100: the engine sets the device's volume back to 1 on every map change (and at camera fades),
	// so it is held here. At 100 the engine's own value stands.
	if (EIOptions::MasterGain() < 1.0f)
	{
		if (FAudioDevice* Device = GetWorld() ? GetWorld()->GetAudioDeviceRaw() : nullptr)
		{
			Device->SetTransientPrimaryVolume(EIOptions::MasterGain());
		}
	}
	if (AEIPlayGameMode::AbsenceRunning(this))
	{
		return;  // the load's catch-up is silent
	}
	if (RealTime - VoiceCountAt >= 5.0)
	{
		VoiceCountAt = RealTime;
		CountVoices();
	}
	if (GetWorld()->IsPaused())
	{
		UpdateListener();
		TickZoneAmbience(RealDelta, RealDelta);
		// PAR-63936ce: the voice queue keeps time through a pause.
		VoicePause += RealDelta;
		TickVoices(VoiceNow());
		return;
	}
	// The submixes' effects made on the audio render thread: the settings once
	// more, as a change they all receive.
	if (bSubmixes && !bEffectsSettled && SwapPreset->NumInstances() > 0)
	{
		bEffectsSettled = true;
		ApplyEffects();
	}
	// GameSound._dialogue_tick: a conversation's start and end.
	const UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(this);
	const bool bTalking = Briefings && Briefings->IsTalking();
	if (bTalking != bDialogue)
	{
		bDialogue = bTalking;
		if (bTalking)
		{
			SilenceForDialogue();
		}
		if (UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(this))
		{
			Music->Conversation(bTalking);
		}
	}
	TickUnits();
	if (!AEIArenaGameMode::Get(this) && !bZoneStarted && Map.IsValid() && EnsureOpen())
	{
		StartZone();
	}
	if (bZoneStarted && !bGameOverSilent)
	{
		TickZoneAmbience(DeltaTime, RealDelta);
		BoredAcc = FMath::Min(BoredAcc + DeltaTime, 0.5);
		for (; BoredAcc >= 0.055; BoredAcc -= 0.055)
		{
			TickTorches();
			TickBored();
		}
	}
	TickVoices(VoiceNow());
}

void UEIAudioSubsystem::PruneLoops()
{
	// A spell circle, a lasting effect or a script source stops its loop and forgets it; the zone held every one, so
	// a long fight kept thousands of stopped components until the next map (1480 in a five-minute co-op battle).
	ZoneLoops.RemoveAll([this](const TObjectPtr<UAudioComponent>& L)
	{
		if (IsValid(L) && L->IsPlaying())
		{
			return false;
		}
		if (IsValid(L))
		{
			L->DestroyComponent();
		}
		++ZoneLoopsReleased;
		return true;
	});
}

int32 UEIAudioSubsystem::HeldLoopsStopped() const
{
	int32 N = 0;
	for (const TObjectPtr<UAudioComponent>& L : ZoneLoops)
	{
		N += IsValid(L) && L->IsPlaying() ? 0 : 1;
	}
	return N;
}

void UEIAudioSubsystem::LogMixerVoices() const
{
	const UWorld* World = GetWorld();
	if (!World) return;
	const FAudioDeviceHandle Device = World->GetAudioDevice();
	if (!Device) return;
	FAudioThread::RunCommandOnAudioThread([Device, Map = World->GetMapName()]
	{
		int32 Componentless = 0;
		for (const auto& [Wave, Source] : Device->GetWaveInstanceSourceMap())
		{
			if (Source && Source->IsPlaying() && Wave && Wave->ActiveSound && !Wave->ActiveSound->GetAudioComponentID())
				++Componentless;
		}
		UE_LOG(LogEIAudio, Log, TEXT("mixer sources=%d max=%d componentless=%d sfx_frames=%lld map=%s"),
			Device->GetNumActiveSources(), Device->GetMaxChannels(), Componentless, FSubmixEffectEISwap::ProcessedFrames(), *Map);
	});
}

void UEIAudioSubsystem::CountVoices()
{
	PruneLoops();
	UWorld* World = GetWorld();
	int32 Playing = 0, Looping = 0;
	TMap<FString, int32> Loops;
	for (TObjectIterator<UAudioComponent> It; It; ++It)
	{
		UAudioComponent* C = *It;
		if (!IsValid(C) || C->GetWorld() != World || !C->IsPlaying()) continue;
		++Playing;
		if (C->Sound && C->Sound->IsLooping())
		{
			++Looping;
			++Loops.FindOrAdd(C->Sound->GetName());
		}
	}
	VoicesPlaying = Playing;
	VoicesLooping = Looping;
	VoicesPeak = FMath::Max(VoicesPeak, Playing);
	const FAudioDevice* Device = World ? World->GetAudioDeviceRaw() : nullptr;
	VoicesMax = Device ? Device->GetMaxChannels() : 0;
	ZoneLoopsHeld = ZoneLoops.Num();
	// CL-170: once a minute in the log, so a player's report shows what the hits met when they went quiet.
	const double Now = World ? World->GetRealTimeSeconds() : 0.0;
	if (VoiceLogAt < 0.0 || Now - VoiceLogAt >= 60.0)
	{
		VoiceLogAt = Now;
		LogMixerVoices();
		// The view the local player sees and how far the listener is from it (CL-170: a listener left behind judges
		// every impact out of hearing), and a paused world (it starts no 3D sound).
		const APlayerController* PC = GEngine && World ? GEngine->GetFirstLocalPlayerController(World) : nullptr;
		const AActor* View = PC ? PC->GetViewTarget() : nullptr;
		const double ViewGap = PC && PC->PlayerCameraManager ? FVector::Dist2D(ListenerAt, PC->PlayerCameraManager->GetCameraLocation()) / 100.0 : -1.0;
		UE_LOG(LogEIAudio, Log, TEXT("voices playing=%d looping=%d peak=%d max=%d loops_held=%d released=%d impacts=%d far=%d listener_age=%.1f allowed=%d view=%s listener_to_camera=%.1fm paused=%d"),
			Playing, Looping, VoicesPeak, VoicesMax, ZoneLoopsHeld, ZoneLoopsReleased, Impacts, OneShotsFar,
			ListenerSetAt < 0.0 ? -1.0 : Now - ListenerSetAt, World && World->bAllowAudioPlayback ? 1 : 0,
			View ? *View->GetClass()->GetName() : TEXT("none"), ViewGap, World && World->IsPaused() ? 1 : 0);
	}
}

UEIFigureComponent* UEIAudioSubsystem::SpeakerFigure(AActor* Speaker)
{
	if (AEIUnit* Unit = Cast<AEIUnit>(Speaker)) return Unit->IsAlive() ? Unit->Figure : nullptr;
	if (AEICoopReplica* Replica = Cast<AEICoopReplica>(Speaker)) return Replica->Dead ? nullptr : Replica->Figure.Get();
	return nullptr;
}

void UEIAudioSubsystem::TickVoices(double Now)
{
	for (auto It = Voices.CreateIterator(); It; ++It)
	{
		AActor* U = It.Key().Get();
		if (!U)
		{
			if (auto* Sound = It.Value().Sound.Get()) Sound->Stop();
			It.RemoveCurrent();
			continue;
		}
		FVoice& V = It.Value();
		if (V.bLips && Now >= V.Until)
		{
			V.bLips = false;
			if (UEIFigureComponent* Lips = SpeakerFigure(U)) Lips->SetSpeaking(false);
		}
		if (V.BlockUntil >= 0.0 && Now >= V.BlockUntil)
		{
			V.BlockUntil = -1.0;
			if (auto* Simulation = Cast<AEIUnit>(U)) Simulation->bScriptBlocked = false;
		}
		if (V.Pending.IsEmpty())
		{
			V.NextAt = -1.0;
		}
		else if (Now >= V.Until)
		{
			// A queued line reaches the front when the one before it ends and counts down three ticks (165 ms at
			// normal speed) before it plays, as Godot's queue does; a line said to a silent unit still plays at once
			// (Queue).
			if (V.NextAt < 0.0)
			{
				V.NextAt = Now + 3.0 * double(ei::play::LogicTick);
			}
			if (Now >= V.NextAt)
			{
				V.NextAt = -1.0;
				const TPair<int32, FString> Next = V.Pending[0];
				V.Pending.RemoveAt(0);
				Play(U, Next.Key, Next.Value);
			}
		}
	}
}
