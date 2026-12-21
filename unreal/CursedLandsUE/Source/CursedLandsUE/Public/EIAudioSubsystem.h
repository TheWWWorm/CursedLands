#pragma once

#include "CoreMinimal.h"
#include "AudioDeviceHandle.h"
#include "Subsystems/WorldSubsystem.h"
#include "EIFormats_audio.h"
#include "EIAudioSubsystem.generated.h"

class AEIMapActor;
class AEIUnit;
class AActor;
namespace EIUnitView { struct Presentation; }
class UAudioComponent;
class USoundAttenuation;
class USoundWaveProcedural;
class USoundSubmix;
class USubmixEffectEISwapPreset;
class USubmixEffectReverbPreset;

enum class EEIAckDelivery : uint8 { Refused, Local, Routed };

// The installation's sounds (EIAudio) and the party's acknowledgement voices
// (GameSound.ack / _ack_queue). A sfx.res WAV is decoded once (ei::audio)
// and played as a UE procedural sound wave in the Voice sound group, 2D.
// Only party units speak (GameUnit.ack: a hero with a player). Per unit: a
// line still playing drops a new one unless its code is urgent (0x1d..0x1f,
// 0x23..0x26, 0x2a), which waits for it; the same line is not repeated within
// 5 s.
//
// UnitSounds (unit_sounds.gd): each frame every unit's clip position is
// compared with its .adb record. Walk / run records sound a footstep from the
// race's steps_path folder of the ground; idle / attack / hit / death /
// special records the voice at their sound frame. The sounds are 3D (UE
// attenuation: full volume within 8 m, linear to silence at 40 m) heard from
// the camera's look-at point 2 m above the ground (GameSound._update_listener,
// an audio listener override). Units beyond 40 m are skipped and resync
// without a sound when they come back.
//
// Zone sounds (GameSound._zone_start, AmbientSound, SoundMixer): every world
// tick (55 ms) the 3 x 3 terrain sectors around the listener vote for their
// ground type (ei::ambient); the three loudest play their circle.wav loop and
// by chance a one-shot near one of their sectors (3D, 32 / 48 m). The .mob's
// SOUND objects loop their first wave in 3D (inner / outer radius) or, when
// random, play one of their waves now and then; each torch loops its fire
// sound (1 m / its light radius x 5). The remake's 2D pan is a spatialized,
// unattenuated source placed on the listener's unit circle at the pan angle.
UCLASS()
class CURSEDLANDSUE_API UEIAudioSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UEIAudioSubsystem* Get(const UObject* WorldContext);
	// A Scenario line playing holds the unit's block flag until it ends (FVoice::BlockUntil).
	bool HoldsSpeechBlock(const AEIUnit* Unit) const;
	virtual void Deinitialize() override;
	// Options reverse_stereo and cave_echo on the samples (game_data.gd
	// _apply_audio, sound_mixer.gd _apply_reverb): the effects' waves play on a
	// submix that swaps left and right and takes the cave's reverb, the voices'
	// on one with the reverb only; music and movies stay on the main submix.
	// Applied at once when either option changes.
	static void ApplySoundOptions(const UObject* WorldContext);
	// Smoke: the submixes are registered; the swap and the reverb are on;
	// waves routed through them.
	bool bSubmixes = false, bSwapOn = false, bReverbOn = false, bCaveZone = false, bEffectsSettled = false;
	int32 SubmixWaves = 0;
	// Both seats use the live party body. A delivered order keeps the authority's original line and context.
	static EEIAckDelivery Ack(AActor* Body, int32 Code, int32 Said = -1, int64 Context = -1);
	// ai.gd _react: an NPC's reaction line (acks.db section 2), heard when a
	// party unit has noticed the NPC (UnitFog.noticed_for, retained notice
	// or current perception). Campaign parties share notice. LMP keeps it personal.
	static void React(AEIUnit* Unit, int32 Code);
	// PAR-dcfa2e9: the voice step's decided remark (AEIUnitAI::StepRemarks), heard as React's comment says.
	static void SayRemark(AEIUnit* Unit, int32 Code);
	// An already addressed reaction, using the same shown body and voice on every seat.
	static bool HearRemark(AActor* Speaker, int32 Code);

	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickableWhenPaused() const override { return bZoneStarted; }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEIAudioSubsystem, STATGROUP_Tickables); }

	// A character's parried blow: "weapons\miss.wav" at the unit (3D, priority 1000). The host decides it (not in a
	// village) and sends the fact with the hits; every seat sounds it through PresentMiss (ONE-miss).
	static void Miss(AEIUnit* Unit);
	void PresentMiss(const FVector& At);
	// GameSound.impact: a weapon blow that did damage sounds
	// weapons\<kind>\<material>\1.wav at the target (3D, 8 / 40 m).
	void PresentWeaponSound(const FString& Path, const FVector& At);
	// A host's fight sound on an online autochess guest (kind 1 unit one-shot, 2 ranged one-shot).
	void OnlineReplaySound(int32 Kind, const FString& Path, const FVector& At, float MinM, float MaxM);
	// TickUnits' own clip sounds: each side makes them from the same clips, never captured or gated.
	bool bUnitSounds = false;
	static FString Impact(AEIUnit* Target, AEIUnit* Source, int32 Part, float Amount);
	// GameSound.say (script "say" / "say_block") on every seat, one function (ONE-say, PAR-8f8eb12): the Scenario
	// line `Id` of the speaker's `Prototype` into Voice's queue (nullptr: 2D without one) as 0x2a (queued behind a
	// pending line) or 0x2b (dropped while one is pending; the unit refuses orders while it plays, the host's
	// block). The host passes its unit, a guest the speaker's shown actor. No life gate: game_sound.gd say and
	// session.gd _say only need the unit to exist, so a fallen speaker says its line on every seat alike.
	// Returns the line's id, empty when the record has none.
	static FString SayScenario(const UObject* WorldContext, AActor* Voice, const FString& Prototype, const FString& Id, bool bBlock);
	// GameSound.ack on its seat: `Code`'s item sound at Body and the line of `Prototype` for `Said` (the quiet code,
	// settled where the unit lives) through Body's queue (nullptr: 2D without one); Context >= 0: a Bored line's
	// context mask (Say's pickMasked), as the host chose it.
	// An acknowledgement shown on its seat, the host's unit or a guest's replica alike (CL-519): the party face reacts
	// (PartyFaces.acknowledge: the kill smiles, refusals shake, orders nod), then the line (SayLine; an empty prototype
	// still counts and plays its item sounds). Ack resolves life, party membership and stance before presentation.
	static void AckShown(const UObject* WorldContext, AActor* Body, const FString& Prototype, int32 Code, int32 Said, int64 Context = -1);
	// GameSound.ui: an interface sound (sfx.res path), 2D at full volume.
	static void Ui(const UObject* WorldContext, const FString& Path);
	// mp_char_panel._apply_voice(true): a voice picked on the character screen says one of its "selected" lines
	// (else a "move" one), 2D on the voice volume (GitHub #154). Returns the line's sound, empty for none.
	static FString VoicePreview(const UObject* WorldContext, const FString& Voice);
	// GameSound.at: a map object's sound (levers), 3D at 8 / 40 m.
	static void At(const UObject* WorldContext, const FString& Path, const FVector& Location);
	// GameSound._script_fx: CreateFX plays a sound once at a point (3D,
	// full within MinM, silent at MaxM); CreateFXSource loops one under its
	// id (the same id replaces it) until DeleteFXSource. UE positions.
	static void ScriptFx(const UObject* WorldContext, const FString& Path, const FVector& Location, float MinM, float MaxM);
	static void ScriptFxSource(const UObject* WorldContext, int32 Id, const FString& Path, const FVector& Location, float MinM, float MaxM);
	static void DeleteScriptFxSource(const UObject* WorldContext, int32 Id);
	// SpellSounds: a spell's one-shot (priority 1000) at a point, 3D at MinM /
	// MaxM; and its loop there (circle.wav), which the caller moves and stops.
	// False / nullptr when the sound is missing (or no audio).
	// OutPlaying: the sound playing on this seat, for a caller that stops it later (a Fireworks burst, AUD-e166ff6).
	static bool SpellSound(const UObject* WorldContext, const FString& Path, const FVector& Location, float MinM = 10.0f, float MaxM = 50.0f,
		TWeakObjectPtr<UAudioComponent>* OutPlaying = nullptr);
	static UAudioComponent* SpellLoop(const UObject* WorldContext, const FString& Path, const FVector& Location, float MinM = 10.f, float MaxM = 50.f);
	// Weather.on_tornado: a looped 3D sound at a point (full within MinM, silent
	// at MaxM) that the caller moves and stops; nullptr when missing.
	static UAudioComponent* WeatherLoop(const UObject* WorldContext, const FString& Path, const FVector& Location, float MinM, float MaxM);
	// RainSnow's rain (GitHub #227): nature\rain\circle.wav, 2D and looped, that the caller fades and stops.
	static UAudioComponent* RainLoop(const UObject* WorldContext, float Volume);
	// An sfx.res sound's length in seconds (0 when missing).
	static float SfxSeconds(const UObject* WorldContext, const FString& Path);

	// The PCM of a sfx.res path ("zak\\move1.wav"); nullptr when missing.
	const ei::audio::Pcm* Sfx(const FString& Path);

	// GameSound.speech: conversation `Brief`'s voice line N (speech.res,
	// 2D, voice category), stopping the one before. Returns its length in
	// seconds (the phrase lasts until it ends), 0 when the line has none.
	static float Speech(const UObject* WorldContext, const FString& Brief, int32 N);
	static void StopSpeech(const UObject* WorldContext);
	// PAR-14f779f: the single-player game-over box (ei-rebuild BattleScreen::GameOver: sounds->StopAll(true),
	// terrain->StopAmbience()): every zone loop and the speech stop, and the terrain ambience and random sources stay
	// silent in this world from then on (the box then plays gameover.wav). An ordinary pause keeps them (GH-222).
	static void SilenceForGameOver(const UObject* WorldContext);
	bool bGameOverSilent = false;
	int32 GameOverLoopsStopped = 0;
	// game_sound.speaking (AUD-7f21755): the last line is still being prepared (decoding) or plays.
	static bool SpeechHeld(const UObject* WorldContext);
	// Whether a line's playback can be followed: a sound device and a voice volume above zero (a silent one-shot is
	// dropped at once, its virtualization being off).
	static bool FollowsSpeech(const UObject* WorldContext);
	int32 SpeechPlayed = 0, SpeechMissing = 0, SpeechStopped = 0;
	FString LastSpeech;  // its speech.res key
	float LastSpeechSeconds = 0.0f, SpeechDecodeMs = 0.0f;

	// Smoke counters.
	int32 ReactsRequested = 0, ReactsUnheard = 0;
	int32 AcksRequested = 0, AcksPlayed = 0, AcksSilent = 0, AcksDropped = 0, AcksQueued = 0, AcksRepeated = 0;
	int32 AcksAttackBusy = 0;  // AUD-e71294b: attack lines left unsaid while the unit's attack sound played
	int32 SfxDecoded = 0, SfxMissing = 0;
	FString LastMissing;  // the last sfx.res path not found or not decodable
	float SfxSecondsDecoded = 0.0f;
	FString LastAck;  // "code wav"
	TMap<int32, int32> AcksByCode;
	// Unit sounds: steps, voices by act, skipped units beyond 40 m, sounds whose
	// file is missing, attack voices held back by one still playing, misses.
	int32 UnitSteps = 0, UnitVoices = 0, UnitFar = 0, UnitMissing = 0, UnitAttackBusy = 0, UnitIdleBusy = 0, UnitMisses = 0, UnitCrawlSteps = 0;
	int32 UnitStepsOffTerrain = 0, UnitSoundsStopped = 0, UnitsHeard = 0;
	int32 UnitStepsSilenced = 0;  // crossed steps a Silence held back (AUD-a9542e1)
	TMap<int32, int32> UnitVoicesByAct;
	FString LastUnitSound;
	FVector ListenerAt = FVector::ZeroVector;
	bool bListenerSet = false;
	// Zone sounds.
	FString AmbientSet;
	int32 AmbientTicks = 0, AmbientLoopsStarted = 0, AmbientLoopsStopped = 0, AmbientOneShots = 0;
	int32 MobLoops = 0, MobRandomSources = 0, MobRandomPlays = 0, TorchLoops = 0, TorchStops = 0, TorchRestarts = 0;
	FString AmbientTop;  // "type:volume" of the last vote
	TMap<int32, int32> AmbientTypeTicks;  // type -> ticks among the top three
	// Impacts and the Bored lines.
	int32 Impacts = 0, ImpactsSilent = 0, BoredSaid = 0, BoredTicks = 0, BoredMaxCounter = 0;
	int32 BoredPlayed = 0, BoredOverSpeech = 0;
	// CL-170: the world's playing sounds against the device's voices, counted every 5 s and logged (LogEIAudio).
	int32 VoicesPlaying = 0, VoicesLooping = 0, VoicesPeak = 0, VoicesMax = 0, ZoneLoopsHeld = 0, ZoneLoopsReleased = 0;
	int32 OneShotsFar = 0;  // one-shots Play3D left unstarted as out of the listener's hearing
	double VoiceCountAt = -1.0, VoiceLogAt = -1.0, ListenerSetAt = -1.0;
	void CountVoices();
	// Lets go of the loops that have stopped (CL-170): their owners keep only weak pointers.
	void PruneLoops();
	// Held loops that are no longer playing (0 once pruned).
	int32 HeldLoopsStopped() const;
	int32 BoredGated = 0;  // due Bored lines the hero's clip held back (not a run, walk or idle; GitHub #249)
	int32 BoredRouted = 0;  // due Bored lines of a co-op guest's units, sent to that guest to say (CL-131)
	FString BoredLastClip;  // the clip shown when the last Bored line came due, and its ADB code (-1: no record)
	int64 BoredLastClipCode = -1;
	// GitHub #233: the last Bored line's context, its line's mask and wave.
	int64 BoredLastContext = -1;
	int32 BoredLastMask = 0;
	FString BoredLastWav;
	int32 ScenarioSaid = 0, ScenarioMissing = 0, ScenarioBlocks = 0, ItemSounds = 0;
	int32 UiSounds = 0, AcksReplaced = 0, ObjectSounds = 0;
	TArray<FString> UiLog;  // the last 32 interface sounds, oldest first (pair reports: CL-120)
	int32 ScriptFxSounds = 0, ScriptFxSources = 0, ScriptFxSourcesDeleted = 0;
	// Spell sounds found in sfx.res and played, loops started.
	int32 SpellSoundsPlayed = 0, SpellLoopsStarted = 0;
	FString LastScriptFx;
	TMap<int32, TWeakObjectPtr<UAudioComponent>> FxSources;
	FString LastUi, LastVoicePreview;
	FString LastImpact;
	// The first torch's script id (smoke: HideObject(GetObject(id), 1)).
	int64 FirstTorchId() const;
	// -EIPlayBored: every roll past the 500 idle ticks succeeds, and the
	// Bored line's chance roll too (smoke).
	bool bBoredSmoke = false;
	// A running conversation (GameSound.chatter_blocked / UnitSounds.dialogue_silent):
	// the units' voices stop and stay silent, chatter is dropped except the
	// script's Scenario lines, the Bored counters reset, the music fades.
	bool bDialogue = false;
	int32 DialogueStarts = 0, ChatterBlocked = 0, DialogueVoicesSkipped = 0, DialogueStopped = 0;
	int32 VillageAttacksSilent = 0;

private:
	friend struct FEIAmbientPauseProbe;
	void LogMixerVoices() const;
	friend class FEICoopGuestStateIsolationTest;
	friend class FEIQuietAckOrderTest;
	friend class FEICoopWorldRolesTest;
	friend class FEICoopVoiceIdentityTest;
	friend class FEIVoiceHandoffTest;  // AUD-5953ee8
	friend class FEIFieldLineLipsTest;  // CL-561
	friend class FEIAckAttackChannelTest;  // AUD-e71294b
	friend class FEIPausedAckTest;  // CursedLands.Campaign.Audio.PausedOrdersAreAnswered (PAR-63936ce)
	friend class FEISayFallenSpeakerTest;  // PAR-8f8eb12
	friend class FEIPannedOneShotTest;  // CursedLands.Campaign.Audio.PannedOneShotKeepsItsSide (AUD-4707db2)
	friend class FEISpatialFalloffTest;  // CursedLands.Campaign.Audio.HorizontalFalloffAndCameraFade (AUD-7f88426)
	friend class FEITorchRemovedTest;  // CursedLands.Campaign.Audio.RemovedTorchSilent (AUD-ee8940c)
	friend class FEIGameOverSilenceTest;  // CursedLands.Campaign.Audio.GameOverSilence (PAR-14f779f)
	friend class FEISharedOneShotPcmTest;  // CursedLands.Campaign.Audio.OneShotsShareCachedPcm (AUD-a4293f2)
	friend class FEIRandomSourceMarginTest;  // CursedLands.Campaign.Audio.RandomSourceSilentAtItsOuterRadius (AUD-324fc65)
	friend class FEIVoiceLastLineTest;  // CursedLands.Campaign.Audio.RepeatFilterKeepsTheLastLine (AUD-94235da)
	struct FVoice
	{
		double Until = 0.0;  // the playing line's end (game seconds)
		TArray<TPair<int32, FString>> Pending;  // urgent lines waiting
		// AUD-5953ee8 (game_sound.gd _ack_tick counter 3): when the line at the front of Pending starts, three world
		// ticks after the line before it ended (game seconds; -1: no line at the front yet).
		double NextAt = -1.0;
		int32 Code = -1;  // the playing line's code
		TWeakObjectPtr<UAudioComponent> Sound;
		bool Playing() const;
		TMap<FString, double> LastPlayed;
		// A say_block line playing until this time holds the unit's block flag.
		double BlockUntil = -1.0;
		// CL-561: this line opened the speaker's lips (its figure speaks until Until).
		bool bLips = false;
	};
	// CL-561: the figure that speaks a line, a unit's on the host or a replica's on a guest (the seat's own body).
	static class UEIFigureComponent* SpeakerFigure(AActor* Speaker);
	bool EnsureOpen();
	// UnitSounds.VoiceState: the clip and frame last seen, and the playing
	// idle / attack voices (stopped by an attack or death clip).
	struct FUnitVoice
	{
		FString Clip;
		float Frame = 0.0f;
		bool bFar = false;
		uint32 Seen = 0;
		TWeakObjectPtr<UAudioComponent> Idle, Attack;
		// The attack and idle voices' ends (game seconds): the "still playing" test also
		// holds without an audio device (-nosound smoke runs). ei::unitsound::voiceWaits.
		double AttackUntil = 0.0, IdleUntil = 0.0;
	};
	void UpdateListener();
	// The zone's loops and random sources, once the map and game data are there.
	void StartZone();
	void TickZoneAmbience(double TerrainDelta, double RealDelta);
	void TickAmbient();
	void TickRandomSources();
	// A spatialized source without attenuation at the original's 2D pan
	// (-100..100, right of the view negative), 1 m from the listener.
	FVector PanPoint(float Pan) const;
	UAudioComponent* PlayLoop(const FString& Path, const FVector& At, USoundAttenuation* Att, float Volume, bool bAmbience = false);
	UAudioComponent* PlayAmbientWave(USoundWaveProcedural* Wave, const FVector& At, USoundAttenuation* Att, float Volume, bool bLoop);
	UAudioComponent* Play2DPanned(const FString& Path, float Volume, float Pan, bool bLoop);
	// A panned one-shot keeps its pan while it plays: each listener update moves it to PanPoint again, as the ambient
	// beds are (AUD-4707db2: a randomized MOB sound kept its first world point, so moving the camera changed its side).
	TArray<TPair<TWeakObjectPtr<UAudioComponent>, float>> PannedOneShots;
	void FollowPannedOneShots();
	USoundAttenuation* AttenuationFor(float MinM, float MaxM, bool bAttenuate = true);
	// SoundMixer.volume_pan for every 3D sound: the horizontal distance (a vertical capsule; ei::audio::horizontalFalloff)
	// times the camera-height fade (ei::ambient::camFade of the listener's height), which the loops follow (AUD-7f88426).
	UAudioComponent* Spawn3D(USoundBase* Wave, const FVector& At, USoundAttenuation* Att);
	UAudioComponent* Spatial(UAudioComponent* C, float Volume);
	void UpdateSpatialFade();
	float CamFadeNow = 1.0f;
	int32 SpatialFadeUpdates = 0;
	TMap<TWeakObjectPtr<UAudioComponent>, float> SpatialVolumes;
	int32 AmbientCount(int32 Type);
	TSharedPtr<ei::audio::Pcm> SfxShared(const FString& Path);
	// A procedural wave that queues its PCM again whenever it runs dry.
	USoundWaveProcedural* MakeLoopWave(const TSharedPtr<ei::audio::Pcm>& Pcm);
	struct FAmbientSlot
	{
		int32 Type = 0;
		float Volume = 0.0f, Pan = 0.0f;
		TWeakObjectPtr<UAudioComponent> Loop;
	};
	struct FRandomSource
	{
		TArray<FString> Waves;
		FVector At = FVector::ZeroVector;  // UE cm
		float Inner = 10.0f, Outer = 15.0f, MinMs = 1500.0f, MaxMs = 3000.0f;
		double Last = 0.0;
	};
	// GameSound._torches: a torch's fire loop, stopped while HideObject hides
	// it and restarted with 3 x its radius when shown again.
	struct FTorch
	{
		int64 Id = 0;
		FString Wav;
		FVector At = FVector::ZeroVector;
		float Radius = 0.0f;
		bool bShown = true;
		TWeakObjectPtr<UAudioComponent> Loop;
	};
	TArray<FTorch> Torches;
	void TickTorches();
	bool bZoneStarted = false;
	double AmbientAcc = 0.0, RandomAcc = 0.0, LastAmbientRealTime = 0.0;
	FRandomStream AmbientRandom;
	FVector ListenerForward = FVector::ForwardVector, ListenerRight = FVector::RightVector;
	TArray<FAmbientSlot> AmbientSlots;
	TArray<FRandomSource> RandomSources;
	TMap<int32, int32> AmbientCounts;
	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<USoundAttenuation>> Attenuations;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAudioComponent>> ZoneLoops;
	void TickUnits();
	struct FSoundProfile {FString VoiceDir;TArray<FString> StepsPath;int32 IdleSoundP=0,AttackSoundP=0;bool bCharacter=false;};
	TMap<FString,FSoundProfile> SoundProfiles;
	void UnitFrame(const EIUnitView::Presentation& Unit,const FSoundProfile& Profile,FUnitVoice& St,const ei::anim::AdbClip& Rec,float Prev,float Cur);
	FString StepPath(const EIUnitView::Presentation& Unit,const FSoundProfile& Profile,bool Crawling);
public:
	// The step on stone at an EI point (ei::unitsound::stepsOffTerrain of the map's floor-aware ground and terrain).
	static bool StepsOffTerrain(const class AEIMapActor& Map, float X, float Y);
private:
	UAudioComponent* Play3D(const FString& Path, const FVector& At, float* OutSeconds = nullptr);
	USoundAttenuation* UnitAttenuation();
	TMap<TWeakObjectPtr<AActor>, FUnitVoice> UnitStates;
	TMap<FString, int32> StepCounts;
	uint32 Stamp = 0;
	TWeakObjectPtr<AEIMapActor> Map;
	UPROPERTY(Transient)
	TObjectPtr<USoundAttenuation> Attenuation;
	// GameSound.ack's one line on every seat (ONE-ack): `Code`'s item sound at `At`, then (not during an absence)
	// the line of `Prototype` for `Said`, the quiet code, queued under the order's own `Code` through `Voice`
	// (nullptr: 2D without a queue). Context >= 0: a Bored line's mask.
	void SayLine(AActor* Voice, const FString& Prototype, int32 Code, int32 Said, const FVector& At, int64 Context);
	FString ScenarioLine(AActor* Voice, const FString& Prototype, const FString& Id, bool bBlock);
	void SilenceForDialogue();
	static bool Scenario(int32 Code) { return Code == ei::acks::SCENARIO || Code == ei::acks::SCENARIO_BLOCK; }
	void TickBored();
	TMap<TWeakObjectPtr<AEIUnit>, ei::acks::Bored> BoredStates;
	double BoredAcc = 0.0;
	void Play(AActor* Unit, int32 Code, const FString& Wav);
	// _ack_queue: play now, queue an urgent line behind one still playing, or drop it.
	void Queue(AActor* Unit, int32 Code, const FString& Wav);
	// PAR-63936ce: the voice queue's clock. World time stops in a pause, so a line said there kept the unit "speaking"
	// until the game resumed: its next order's line was dropped or held. The original's sound manager keeps ticking;
	// the real seconds spent paused are added here. The units' attack sound channel stays on world time.
	double VoicePause = 0.0;
	double VoiceNow() const { return GetWorld() ? GetWorld()->GetTimeSeconds() + VoicePause : VoicePause; }
	void TickVoices(double Now);
	USoundWaveProcedural* MakeWave(const ei::audio::Pcm& Pcm, bool bVoice = true, bool bLoop = false);
	FAudioDeviceHandle SubmixDevice;
	UPROPERTY(Transient)
	TObjectPtr<USoundSubmix> SfxSubmix;
	UPROPERTY(Transient)
	TObjectPtr<USoundSubmix> VoiceSubmix;
	UPROPERTY(Transient)
	TObjectPtr<USubmixEffectEISwapPreset> SwapPreset;
	UPROPERTY(Transient)
	TObjectPtr<USubmixEffectReverbPreset> ReverbPreset;
	void EnsureSubmixes();
	void ApplyEffects();

	bool bOpened = false;
	// Shared with the next level's subsystem (the process's sfx store, EIAudioSubsystem.cpp): reopening sfx.res and
	// decoding every sound again on each level cost a 4089-entry index and every first play (load audit LDP).
	std::shared_ptr<ei::ResArchive> SfxArchive;
	std::shared_ptr<ei::ResArchive> SpeechArchive;  // the process's speech.res, borrowed by the first line
	bool bSpeechOpened = false;
	TWeakObjectPtr<UAudioComponent> SpeechSound;
	bool bSpeechPending = false;  // a line decoding on a worker, not started yet
	ei::acks::Table AckTable;
	TSharedPtr<TMap<FString, TSharedPtr<ei::audio::Pcm>>> Cache;
	TMap<TWeakObjectPtr<AActor>, FVoice> Voices;
	friend class FEIScriptBlockSaveTest;  // CursedLands.Campaign.Save.ScriptBlock
};
