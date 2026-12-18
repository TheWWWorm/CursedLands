#include "EICoopSessionPlayerController.h"

#include "EICoopReplica.h"
#include "EICoopState.h"
#include "EIWorldPresentation.h"
#include "EIFigureComponent.h"
#include "EIGroundMarks.h"
#include "EIOptions.h"
#include "EngineUtils.h"
#include "EIParticles.h"
#include "EIOrderMarks.h"
#include "Engine/World.h"
#include "EIAmbientLife.h"
#include "EIDaylightSubsystem.h"
#include "EIGrass.h"
#include "EIMapActor.h"
#include "EIWaterMist.h"
#include "EIWaterfalls.h"
#include "EIWindSubsystem.h"
#include "EIRainSnow.h"
#include "EISandStorm.h"
#include "EITornadoes.h"
#include "EIQuestLights.h"
#include "EIUnitFog.h"
#include "EIHeroLights.h"
#include "EIAudioSubsystem.h"
#include "EIGameData.h"
#include "EIPlayGameState.h"
#include "EIUnitView.h"
#include "EIFormats_coopguest.h"
#include "EICoopBroadcast.h"
#include "EISaveGame.h"
#include "EIFormats_progression.h"
#include "EISpells.h"
#include "EISpellScriptCue.h"
#include "EIFormats_marks.h"
#include "EIScriptSubsystem.h"
#include "ProceduralMeshComponent.h"
#include "EIFormats.h"
#include "EIHitFeedback.h"

namespace
{
AEIGroundMarks* OwnedHitMarks(APlayerController& PC)
{
	for (TActorIterator<AEIGroundMarks> It(PC.GetWorld()); It; ++It)
	{
		if (It->GetOwner() == &PC)
		{
			return *It;
		}
	}
	return nullptr;
}
}

AEIGroundMarks* AEICoopSessionPlayerController::EnsureGuestGroundMarks(bool bCreate)
{
	if (!ReplicaMap || !GetWorld()) return nullptr;
	if (auto* Marks = OwnedHitMarks(*this)) return Marks;
	if (!bCreate) return nullptr;

	FActorSpawnParameters Params;
	Params.Owner = this;
	auto* Marks = GetWorld()->SpawnActor<AEIGroundMarks>(Params);
	if (Marks) Marks->Setup(ReplicaMap, true);
	return Marks;
}

void AEICoopSessionPlayerController::PresentHitFeedback(int64 Entity, int32 Number, uint8 Flags,
	int32 BloodPart, int32 BloodType, float BloodLoss, float AgeSeconds)
{
	if (GetNetMode() != NM_Client || !HasGameplayBaseline())
	{
		return;
	}
	// session.gd "hitnum" and "blood" on every peer (EIHitFeedback::Present, CL-326): the host's row on this seat's
	// replica. Seat primitives: the replica for the entity, this seat's particles and ground marks. A body this seat
	// cannot see gets no number, spark or spray there, as the host's unit (CL-506).
	auto* Replica = Cast<AEICoopReplica>(PresentationActor(Entity));
	if (!Replica)
	{
		return;
	}
	const bool bBlood = BloodLoss > 0.0f;
	if ((bBlood || (Flags & 4)) && !HitFeedbackParticles.IsValid())
	{
		HitFeedbackParticles = GetWorld()->SpawnActor<AEIParticles>();
	}
	FEIHitShown Shown;
	Shown.Number = Number;
	Shown.Flags = Flags;
	Shown.BloodPart = BloodPart;
	Shown.BloodType = BloodType;
	Shown.BloodLoss = BloodLoss;
	Shown.AgeSeconds = AgeSeconds;
	EIHitFeedback::Present(*Replica, Shown, Replica->FlyingNumbers, HitFeedbackParticles.Get(),
		ReplicaMap ? EnsureGuestGroundMarks(bBlood) : nullptr);
}

void AEICoopSessionPlayerController::InstallGuestPresentation()
{
    if (GetNetMode() != NM_Client || !ReplicaMap || !GetWorld()) return;
    ++GuestPresentationInstalls;
    const auto Scene = EIWorldPresentation::Spawn(*this, *ReplicaMap, PendingGameplay.Map);
    GuestSceneActors = Scene.Actors;
    GuestRain = Scene.Rain;
    GuestTornadoes = Scene.Tornadoes;
    GuestQuestLights = Scene.QuestLights;
    ApplyGuestPresentation();
}

void AEICoopSessionPlayerController::ApplyGuestPresentation()
{
	if (GetNetMode() != NM_Client || !ReplicaMap) return;
	// world.gd set_water_state: the host's absolute offsets; a material left out goes back to its authored level.
	if (!GuestState.WaterLevels.OrderIndependentCompareEqual(AppliedWaterLevels))
	{
		for (const TPair<int32, FVector>& Old : AppliedWaterLevels)
			if (!GuestState.WaterLevels.Contains(Old.Key)) ReplicaMap->SetWaterOffset(Old.Key, 0.0f, false);
		for (const TPair<int32, FVector>& P : GuestState.WaterLevels)
			ReplicaMap->SetWaterOffset(P.Key, float(P.Value.Y), P.Value.X >= 1.0);
		ReplicaMap->FlushWaterRebuild();
		AppliedWaterLevels = GuestState.WaterLevels;
	}
	// Weather.on_event: the host's precipitation with the fade its change took (CL-384), not one guessed here.
	if (AEIRainSnow* Rain = GuestRain.Get()) Rain->ShowWeather(GuestState.Weather, GuestState.WeatherFade);
	// CL-547: the host's sand storm through the same ShowStorm its own change takes.
	if (AEISandStorm* Sand = AEISandStorm::Find(this)) Sand->ShowStorm(GuestState.Sand, GuestState.SandFade);
	if (AEIQuestLights* Lights = GuestQuestLights.Get())
	{
		// Seat primitive: the host's carrier ids to this guest's replicas; the light follows them as the host's do.
		TArray<AActor*> Carriers;
		for (int32 I = 0; I < GuestState.QuestPoints.Num(); ++I)
			Carriers.Add(GuestState.QuestPointCarriers.IsValidIndex(I) && GuestState.QuestPointCarriers[I] ? PresentationActor(GuestState.QuestPointCarriers[I]) : nullptr);
		Lights->ShowReplica(GuestState.QuestPoints, Carriers);
	}
	if (auto* Fog = UEIUnitFogSubsystem::Get(this)) Fog->SetPeerSight(GuestState.bSightFogging, GuestState.SightCircles);
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this)) Script->ApplyReplicaWorldFx(GuestState.WorldFx, ReplicaMap);
}

void AEICoopSessionPlayerController::TickGuestPresentation(float DeltaSeconds)
{
	// GameHUD._play_quest_sound: one a frame, the highest priority, as on the host (CL-253).
	if (UEIScriptSubsystem* QuestScript = UEIScriptSubsystem::Get(this)) QuestScript->PlayQuestSound();
	// Spell visuals advance through the ordinary spell subsystem's presentation tick.
	// A Field of Vision the host stopped refreshing (a lost end) goes after 1.5 s.
	if (AActor* Vision = GuestVisionActor.Get(); Vision && GetWorld()->GetTimeSeconds() > GuestVisionUntil)
	{
		Vision->Destroy();
		GuestVisionActor.Reset();
	}
	// CL-385: the host's carrier and talk whites on this seat's bodies. Seat primitive: its replicas of the host's
	// entities, resolved each frame as replicas come and go; AEIQuestLights::Whiten, the host's step, applies them.
	if (AEIQuestLights* Lights = GuestQuestLights.Get(); Lights && HasGameplayBaseline())
	{
		TArray<AActor*> White, Talk;
		for (const int64 Id : GuestState.QuestCarriers) if (AActor* Body = PresentationActor(Id)) White.Add(Body);
		for (const int64 Id : GuestState.TalkLit) if (AActor* Body = PresentationActor(Id)) Talk.Add(Body);
		Lights->ShowReplicaWhites(White, Talk);
	}
}

void AEICoopSessionPlayerController::ApplyGuestTornadoes(const FEICoopGuestEvent& Event)
{
	AEITornadoes* Tornadoes = GuestTornadoes.Get();
	if (!Tornadoes || !HasGameplayBaseline() || Event.Entities.Num() != 2) return;
	if (Event.Entity != PendingGameplay.Epoch || Event.Entities[0] != PendingGameplay.Baseline || Event.Entities[1] < GuestTornadoRevision) return;
	if (Tornadoes->ApplyReplica(Event.Hours)) GuestTornadoRevision = Event.Entities[1];
}

void AEICoopSessionPlayerController::ApplyGuestStrike(const FEICoopGuestEvent& Event)
{
	AEIRainSnow* Rain = GuestRain.Get();
	if (!Rain || !HasGameplayBaseline() || Event.Entity != PendingGameplay.Epoch || Event.Hours.Num() != 6) return;
	for (const float V : Event.Hours) if (!FMath::IsFinite(V) || FMath::Abs(V) > 1.0e6f) return;
	ei::weather::Strike S;
	S.x = Event.Hours[0];
	S.y = Event.Hours[1];
	S.z = Event.Hours[2];
	S.tx = Event.Hours[3];
	S.ty = Event.Hours[4];
	S.tz = Event.Hours[5];
	S.sound = FMath::Clamp(Event.Number, 1, 9);
	S.thunderOnly = Event.bFlag;
	++GuestStrikes;
	Rain->StrikeAt(S);
}

void AEICoopSessionPlayerController::ApplyGuestSpellCue(const FEICoopGuestEvent& Event)
{
	if (!HasGameplayBaseline() || Event.Entity != PendingGameplay.Epoch || Event.A.IsEmpty() || Event.A.Len() > 128
		|| (Event.Number != 1 && Event.Number != 2 && Event.Number != UEISpellSubsystem::CastStartCue
			&& !EISpellScriptCue::IsScript(Event.Number)) || Event.Hours.Num() != 9 || Event.Entities.Num() < 2 || Event.Entities.Num() > 66) return;
	for (const float V : Event.Hours) if (!FMath::IsFinite(V) || FMath::Abs(V) > 1.0e8f) return;
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this);
	if (!Spells) return;
	const bool bCastStart = Event.Number == UEISpellSubsystem::CastStartCue;
	if (bCastStart && (Event.Numbers.Num() != 1 || Event.Numbers[0] < 4)) return;
	++GuestCues;
	const auto P = [&Event](int32 I) { return FVector(Event.Hours[I], Event.Hours[I + 1], Event.Hours[I + 2]); };
	// Seat primitive: the host's affected unit ids to this guest's replicas; the presentation itself is shared.
	TArray<AActor*> Bodies;
	for (int32 I = 2; I < Event.Entities.Num(); ++I)
		if (AActor* Body = PresentationActor(Event.Entities[I])) Bodies.Add(Body);
	AActor* Caster = Event.Entities[0] ? PresentationActor(Event.Entities[0]) : nullptr;
	AActor* Target = Event.Entities[1] ? PresentationActor(Event.Entities[1]) : nullptr;
	Spells->PresentCue(Event.A, Event.Number, P(0), P(3), P(6), Bodies, Caster, Target, (bCastStart || EISpellScriptCue::HasHandle(Event.Number)) && Event.Numbers.Num() == 1 ? Event.Numbers[0] : 0);
}

void AEICoopSessionPlayerController::ApplyGuestVisionFog(const FEICoopGuestEvent& Event)
{
	if (!HasGameplayBaseline() || Event.Entity != PendingGameplay.Epoch || !ReplicaMap) return;
	if (Event.Number == 0)
	{
		if (AActor* Old = GuestVisionActor.Get()) Old->Destroy();
		GuestVisionActor.Reset();
		return;
	}
	if (Event.Number != 1 || Event.Hours.Num() != 14) return;
	for (const float V : Event.Hours) if (!FMath::IsFinite(V) || FMath::Abs(V) > 1.0e8f) return;
	const FVector2D Size = ReplicaMap->SizeEI();
	ei::progression::VisionParams V;
	V.x = Event.Hours[0];
	V.y = Event.Hours[1];
	V.forwardX = Event.Hours[2];
	V.forwardY = Event.Hours[3];
	V.sight = FMath::Clamp(Event.Hours[4], 0.0f, 200.0f);
	V.visionArcDegrees = FMath::Clamp(Event.Hours[5], 0.0f, 360.0f);
	V.lifeSense = FMath::Clamp(Event.Hours[6], 0.0f, 200.0f);
	V.peripheral = FMath::Clamp(Event.Hours[7], 0.0f, 200.0f);
	V.height = Event.Hours[8];
	V.gridX = int32(Size.X * 2.0);  // this player's map, the host's grid
	V.gridY = int32(Size.Y * 2.0);
	const FVector Eye(Event.Hours[11], Event.Hours[12], Event.Hours[13]);
	AActor* Actor = GuestVisionActor.Get();
	UProceduralMeshComponent* Mesh = Actor ? Cast<UProceduralMeshComponent>(Actor->GetRootComponent()) : nullptr;
	if (!Mesh)
	{
		// The host's own marker mesh (ONE-vision).
		Mesh = UEISpellSubsystem::SpawnVisionMesh(*GetWorld(), this, Actor);
		if (!Mesh) return;
		GuestVisionActor = Actor;
	}
	UEISpellSubsystem::DrawVisionCells(*Mesh, V, Eye, *ReplicaMap);
	GuestVisionUntil = GetWorld()->GetTimeSeconds() + 1.5;
	++GuestVisionDraws;
}

void AEICoopSessionPlayerController::ApplyGuestMagicFx(const FEICoopGuestEvent& Event)
{
	// spells.gd effect(e) on a client: the host's own presenter on the unit's replica (ONE-magicfx).
	if (!HasGameplayBaseline() || Event.Entity != PendingGameplay.Epoch || Event.Entities.Num() != 1 || Event.A.IsEmpty() || Event.A.Len() > 64
		|| Event.Hours.Num() != 2 || Event.Numbers.Num() != 2 || !FMath::IsFinite(Event.Hours[0]) || !FMath::IsFinite(Event.Hours[1])
		|| Event.Hours[0] < 0.0f || Event.Hours[0] > 1.0e6f) return;
	// A unit out of sight carries its effect too (spells.gd checks only that it exists); the fog hides the drawing.
	AActor* Carrier = PresentationActor(Event.Entities[0]);
	if (!Carrier) return;
	if (UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this))
		Spells->PresentMagicFx(Carrier, Event.A, Event.Hours[0], Event.Hours[1], false, Event.Numbers[0] != 0, Event.Numbers[1] != 0);
	++GuestMagicFx;
}

void AEICoopSessionPlayerController::ApplyGuestRunningSpells(const FEICoopGuestEvent& Event)
{
	// session.gd's spellfx replay for a joiner: the host's running spells on this seat's bodies, by the host's own
	// replay (ReplayRunningFx), once per world (ReplayStoryEvents).
	TArray<FEISavedSpell> Rows;
	if (!HasGameplayBaseline() || Event.Entity != PendingGameplay.Epoch || !EICoopBroadcast::ReadRunningSpells(Event, Rows)) return;
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this);
	if (!Spells) return;
	const auto Body = [this, &Event](int32 I) { return Event.Entities.IsValidIndex(I) ? PresentationActor(Event.Entities[I]) : nullptr; };
	for (const FEISavedSpell& S : Rows) {Spells->ReplayRunningFx(S, Body(S.Caster), Body(S.Target));++GuestRunningSpells;}
}

void AEICoopSessionPlayerController::ApplyGuestEffects(const FEICoopGuestEvent& Event)
{
	if (Event.Entities.Num() < 2) return;
	const int32 Count = Event.Entities.Num() - 2;
	if (!ei::coopguest::validEffectLedger(Event.Entity, Event.Entities[0], Event.Entities[1], PendingGameplay.Epoch, PendingGameplay.Baseline,
		GuestEffectRevision, size_t(Count), size_t(Event.Names.Num()), size_t(Event.Values.Num()), size_t(Event.Numbers.Num()), size_t(Event.Hours.Num()),
		Event.Slots.GetData(), size_t(Event.Slots.Num()))) return;
	TMap<int64, TArray<AEICoopReplica::FEffect>> ByUnit;
	for (int32 I = 0; I < Count; ++I)
	{
		if (Event.Names[I].IsEmpty() || Event.Names[I].Len() > 64 || Event.Values[I].Len() > 64 || !FMath::IsFinite(Event.Hours[I])) return;
		ByUnit.FindOrAdd(Event.Entities[I + 2]).Add({Event.Names[I], Event.Values[I], ei::coopguest::effectTicks(Event.Numbers[I]), Event.Hours[I],
			ei::coopguest::effectNamed(Event.Numbers[I])});
	}
	// The ledger keeps the effects (stealth, the panel); the visuals come with each magicfx. A baseline's first ledger
	// replays the running ones as the host's loaded save does (MagicFx's replay).
	const bool bLive = GuestEffectRevision >= 0;
	GuestEffectRevision = Event.Entities[1];
	++GuestEffectLedgers;
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this);
	for (const auto& Pair : Replicas)
		if (AEICoopReplica* R = Pair.Value.Get())
		{
			static const TArray<AEICoopReplica::FEffect> None;
			const auto* Rows = ByUnit.Find(Pair.Key);
			R->ApplyEffects(Rows ? *Rows : None);
			// RestoreBuffs' replay: warned as a loaded save's (no automatic cast is running), named as on the host.
			if (!bLive && Rows && Spells)
				for (const auto& E : *Rows)
					if (!E.Shown.IsEmpty()) Spells->PresentMagicFx(R, E.Shown, float(E.Ticks) * ei::play::LogicTick, E.Strength, true, true, E.bNamed);
			ByUnit.Remove(Pair.Key);
		}
	CoopClient->PendingEffects = MoveTemp(ByUnit);
}

void AEICoopSessionPlayerController::ApplyGuestOrderPath(const FEICoopGuestEvent& Event)
{
	// game.gd "order_path": OrderMarks.on_path when this player's own show_path is on (AUD-953c469).
	if (!HasGameplayBaseline() || EIOptions::Get("show_path") == 0
		|| !ei::coopguest::validOrderPath(Event.Entity, PendingGameplay.Epoch, size_t(Event.Entities.Num()), Event.Number, size_t(Event.Hours.Num()))) return;
	for (const float V : Event.Hours) if (!FMath::IsFinite(V) || FMath::Abs(V) > 1.0e6f) return;
	AEIParticles* Fx = AEIParticles::Find(this);
	if (!Fx) return;
	FEIOrderNotice N;
	N.DotsMode = Event.Number;
	N.bCross = Event.bFlag;
	const int32 Count = Event.Hours.Num() / 3;
	for (int32 I = 0; I + 1 < Count; ++I) N.Ticks.Add(FVector(Event.Hours[I * 3], Event.Hours[I * 3 + 1], Event.Hours[I * 3 + 2]));
	N.Target = FVector(Event.Hours[Count * 3 - 3], Event.Hours[Count * 3 - 2], Event.Hours[Count * 3 - 1]);
	// OrderMarks._show, the host's own function (CL-352); this seat's pause is the host clock's.
	AEIOrderMarks::ShowReplacing(*Fx, GuestPausedMarks, Event.Entities[0], GuestState.Clock == 0, N);
	++GuestOrderPaths;
}
void AEICoopSessionPlayerController::ApplyGuestScriptSound(const FEICoopGuestEvent& Event)
{
	if (!HasGameplayBaseline() || Event.Entity != PendingGameplay.Epoch || Event.A.IsEmpty() || Event.A.Len() > 256 || Event.Hours.Num() != 5) return;
	for (const float V : Event.Hours) if (!FMath::IsFinite(V) || FMath::Abs(V) > 1.0e8f) return;
	UEIAudioSubsystem::ScriptFx(this, Event.A, FVector(Event.Hours[0], Event.Hours[1], Event.Hours[2]), Event.Hours[3], Event.Hours[4]);
	++GuestScriptSounds;
}

void AEICoopSessionPlayerController::ApplyGuestSpeech(const FEICoopGuestEvent& Event)
{
	// vm.gd "say" on a client: the speaker's line and its text, as on the host (ONE-say-text).
	if (!HasGameplayBaseline() || Event.Entity != PendingGameplay.Epoch || Event.A.IsEmpty() || Event.A.Len() > 64
		|| Event.B.Len() > 128 || Event.Entities.Num() != 1) return;
	// The host's queue on the speaker's shown actor, the block flag with it (ONE-say).
	const FString Said = UEIAudioSubsystem::SayScenario(this, PresentationActor(Event.Entities[0]), Event.B, Event.A, Event.Number != 0);
	++GuestSpeech;
	// The host's line, log and running conversation alike (CL-353); the speaker's name is this seat's view of it.
	if (const auto* View = ReadView(Event.Entities[0])) AEIPlayGameState::ShowSaid(this, EIUnitView::LocalizedName(*View, this), Said);
}

void AEICoopSessionPlayerController::ResetHitFeedbackPresentation(bool bKeepGroundMarks)
{
	if (GetNetMode() != NM_Client)
	{
		return;
	}
	if (auto* Fx = HitFeedbackParticles.Get())
	{
		Fx->Destroy();
	}
	HitFeedbackParticles.Reset();
	CorpsePoolRevision = -1;
	// During a same-world refresh, the visible pools stay until the replacement ledger arrives.
	if (auto* Marks = OwnedHitMarks(*this); Marks && !bKeepGroundMarks)
	{
		Marks->Destroy();
	}
	for (const auto& Pair : Replicas)
	{
		if (auto* Replica = Pair.Value.Get())
		{
			Replica->FlyingNumbers.Reset();
		}
	}
}
