#include "EIHUD.h"

#include "Components/CapsuleComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EICameraPawn.h"
#include "EIDaylightSubsystem.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

// Opt-in rendered regression. It only exists in the isolated command-line
// profile; normal play never changes units/options/camera for this fixture.
struct FEIEnemyBarProbe
{
	FString Output, Error, Helm;
	TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Stages, Screenshots;
	TWeakObjectPtr<AEIUnit> Hero;
	TArray<TWeakObjectPtr<AEIUnit>> Crowd;
	float Age = 0, PhaseTime = 0;
	int32 Phase = -1, ReleaseKeyFrames = 0, BeforeCasts = 0, PhaseFrames = 0;
	bool bFinished = false, bCommitted = false, bCast = false, bShotRequested = false;
	double HeadLow = TNumericLimits<double>::Max(), HeadHigh = -TNumericLimits<double>::Max();
	FVector Origin;
};

namespace
{
void EnemyBarProbeHealth(AEIUnit* Unit, float Fraction)
{
	// A real unit regenerates from its body parts, not the display pool alone.
	// Keep both authoritative health representations consistent.
	if (!Unit->Body.empty) ei::play::riseBody(Unit->Body,Unit->Stats.MaxHP*Fraction);
	Unit->HP = Unit->Body.empty ? Unit->Stats.MaxHP*Fraction : ei::play::bodyHp(Unit->Body);
	Unit->Stats.HealthRegen = 0;
	Unit->Stats.RegenHpPercent = 0;
}
}

void AEIHUD::EnemyBarSmoke(float DeltaSeconds)
{
	if (!EnemyBarProbe)
	{
		FString Output;
		if (!FParse::Value(FCommandLine::Get(), TEXT("EIEnemyBarProbe="), Output)) return;
		EnemyBarProbe = MakeShared<FEIEnemyBarProbe>();
		EnemyBarProbe->Output = Output;
	}
	FEIEnemyBarProbe& P = *EnemyBarProbe;
	if (P.bFinished) return;
	P.Age += DeltaSeconds; P.PhaseTime += DeltaSeconds;
	++P.PhaseFrames;
	AEIPlayerController* PC = Cast<AEIPlayerController>(PlayerOwner);
	AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	auto Finish = [&](const FString& Error)
	{
		P.bFinished = true;
		P.Result->SetStringField(TEXT("error"), Error);
		P.Result->SetNumberField(TEXT("phase"),P.Phase);
		P.Result->SetNumberField(TEXT("age"),P.Age);
		P.Result->SetNumberField(TEXT("phase_time"),P.PhaseTime);
		P.Result->SetNumberField(TEXT("world_time"),GetWorld()->GetTimeSeconds());
		if (const AEIUnit* Unit = P.Hero.Get()) if (const AEIUnitAI* Controller = Cast<AEIUnitAI>(Unit->GetController()))
		{
			P.Result->SetBoolField(TEXT("hero_ai_idle"),Controller->IsIdle());
			P.Result->SetBoolField(TEXT("hero_ai_casting"),Controller->IsCasting());
			P.Result->SetBoolField(TEXT("hero_ai_tick"),Controller->IsActorTickEnabled());
			P.Result->SetBoolField(TEXT("hero_ai_recovering"),Controller->RecoveringFromAttack());
			P.Result->SetBoolField(TEXT("hero_ai_has_order_target"),Controller->ActTarget() != nullptr);
			// Where a cast order waits (CastTick): its phase and counters, the action clip, posture and stance.
			P.Result->SetNumberField(TEXT("hero_cast_phase"),Controller->CastPhaseNow());
			P.Result->SetNumberField(TEXT("hero_cast_orders"),Controller->CastOrders);
			P.Result->SetNumberField(TEXT("hero_cast_ticks"),Controller->CastTicks);
			P.Result->SetNumberField(TEXT("hero_casts_started"),Controller->CastsStarted);
			P.Result->SetNumberField(TEXT("hero_casts_lost"),Controller->CastsLost);
			P.Result->SetNumberField(TEXT("hero_cast_refusals"),Controller->CastRefusals);
			P.Result->SetNumberField(TEXT("hero_cast_waits"),Controller->CastWaits);
			P.Result->SetNumberField(TEXT("hero_cast_no_path"),Controller->CastNoPath);
			P.Result->SetBoolField(TEXT("hero_in_action"),Unit->InAction());
			P.Result->SetBoolField(TEXT("hero_needs_cast_posture"),Unit->NeedsCastPosture());
			P.Result->SetBoolField(TEXT("hero_standing_cross_due"),Unit->StandingCrossDue(0.0f));
			P.Result->SetNumberField(TEXT("hero_stance"),int32(Unit->Stance));
			P.Result->SetNumberField(TEXT("hero_mana"),Unit->Mana);
			P.Result->SetNumberField(TEXT("hero_yaw"),Unit->GetActorRotation().Yaw);
			Controller->UICombatFields(*P.Result);
		}
		P.Result->SetArrayField(TEXT("stages"), P.Stages);
		P.Result->SetArrayField(TEXT("screenshots"), P.Screenshots);
		P.Result->SetNumberField(TEXT("animated_head_span_cm"), P.HeadHigh >= P.HeadLow ? P.HeadHigh-P.HeadLow : 0);
		P.Result->SetStringField(TEXT("helmet"), P.Helm);
		FString Json;
		FJsonSerializer::Serialize(P.Result, TJsonWriterFactory<>::Create(&Json));
		FFileHelper::SaveStringToFile(Json, *P.Output);
		FPlatformMisc::RequestExit(false);
	};
	if (P.Age > 55) { Finish(FString::Printf(TEXT("bar probe timed out at phase %d"), P.Phase)); return; }
	if (!PC || !Mode || P.Age < 3.0f) return;
	auto Key = [&](FKey K, bool Down) { PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, Down ? IE_Pressed : IE_Released, Down ? 1.0f : 0.0f)); };
	auto Cycle = [&]() { Key(EKeys::F6,true); P.ReleaseKeyFrames = 2; };
	if (P.ReleaseKeyFrames > 0 && --P.ReleaseKeyFrames == 0) Key(EKeys::F6,false);
	if (P.Phase < 0)
	{
		AEIUnit* Hero = AEIPlayGameMode::MainHero(this);
		AEIUnit* Hostile = nullptr;
		const AEIUnitAI* HeroAI = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr;
		for (AEIUnit* U : Mode->Units)
		{
			const AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			if (U && U->IsAlive() && Hero && ((HeroAI && HeroAI->IsHostile(U)) || (AI && AI->IsHostile(Hero)))) { Hostile = U; break; }
		}
		if (!Hero || !Hostile || !HeroAI) { Finish(TEXT("no hero/hostile fixture")); return; }
		P.Hero = Hero; P.Origin = Hero->FeetLocation();
		for (AEIUnit* U : Mode->Units) if (U)
		{
			if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController())) { AI->ScriptStop(); AI->SetActorTickEnabled(false); }
			U->GetCharacterMovement()->DisableMovement();
			if (U != Hero) U->SetScriptHidden(true);
		}
		FEIUnitSpawn Spawn = Hero->SpawnRecord;
		Spawn.Side = Hostile->Side; Spawn.bHasArmors = true; Spawn.Armors.Reset();
		for (int32 I = 0; I < 15; ++I)
		{
			Spawn.Location = P.Origin + FVector(400 + (I/5)*170, (I%5-2)*160, 0);
			Spawn.Name = FString::Printf(TEXT("enemy-bar-fixture-%d"), I);
			AEIUnit* U = AEIPlayGameMode::SpawnUnitIn(GetWorld(),Spawn,false);
			if (!U) { Finish(TEXT("fixture figure failed to spawn")); return; }
			Mode->Units.Add(U); P.Crowd.Add(U);
			U->SetScriptHidden(I != 0); U->SetFogged(false);
			U->GetCharacterMovement()->DisableMovement();
			if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController())) { AI->ScriptStop(); AI->SetActorTickEnabled(false); }
			EnemyBarProbeHealth(U,1);
		}
		EnemyBarProbeHealth(Hero,1);
		// Perception callbacks can reissue Fight even with actor tick disabled.
		// Keep this opt-in fixture on its explicit player attack/cast orders.
		Hero->bAggressive = false;
		Hero->SetActorRotation(FRotator::ZeroRotator);
		PC->SetParty({Hero}); PC->SelectOnly(Hero);
		if (AEICameraPawn* Cam = Cast<AEICameraPawn>(PC->GetPawn()))
		{
			Cam->Follow(nullptr); Cam->Focus(P.Origin+FVector(450,0,0)); Cam->SetDistance(1600);
		}
		EIOptions::Set("enemy_hp_bars",2);
		P.Phase = 0; P.PhaseTime = 0; P.PhaseFrames = 0;
		return;
	}
	AEIUnit* Hero = P.Hero.Get();
	AEIUnit* Foe = P.Crowd.IsEmpty() ? nullptr : P.Crowd[0].Get();
	AEIUnitAI* AI = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr;
	if (!Hero || !Foe || !AI) { Finish(TEXT("bar fixture disappeared")); return; }
	// Fog is normally recomputed by visibility. Keep the authored test flags
	// fixed until their stage has been painted, without replacing HUD queries.
	for (const TWeakObjectPtr<AEIUnit>& W : P.Crowd) if (AEIUnit* U = W.Get()) U->SetFogged(U == Foe && P.Phase == 5);
	if (P.Phase == 11)
	{
		FBox Bounds(ForceInit); bool bHead; float Height;
		if (Foe->Figure->RenderedHeadBounds(Bounds,bHead,Height))
		{
			P.HeadLow = FMath::Min(P.HeadLow,Bounds.Max.Z); P.HeadHigh = FMath::Max(P.HeadHigh,Bounds.Max.Z);
		}
	}
	if (P.Phase == 1)
	{
		const auto Alpha = EnemyBarState.alpha.find(Foe->GetUniqueID());
		if (Alpha != EnemyBarState.alpha.end() && Alpha->second > 0 && Alpha->second < 1) P.Result->SetBoolField(TEXT("fade_seen"),true);
		const auto Health = EnemyBarState.health.find(Foe->GetUniqueID());
		if (Health != EnemyBarState.health.end() && Health->second.value > .5 && Health->second.value < 1) P.Result->SetBoolField(TEXT("health_smoothing_seen"),true);
	}
	auto Snapshot = [&](const TCHAR* Stage)
	{
		TSharedRef<FJsonObject> S = MakeShared<FJsonObject>();
		S->SetStringField(TEXT("stage"),Stage); S->SetBoolField(TEXT("active"),bEnemyBarsActive);
		S->SetBoolField(TEXT("paused"),PC->IsPaused());
		S->SetNumberField(TEXT("selected"),PC->Selection().Num());
		S->SetNumberField(TEXT("drawn"),OverheadBarsDrawn);
		PC->DirectFields(*S);
		auto UnitFields = [&](const TCHAR* Prefix, AEIUnit* U)
		{
			const uint32 Id = U->GetUniqueID();
			S->SetNumberField(FString(Prefix)+TEXT("_hp"),U->HP);
			S->SetNumberField(FString(Prefix)+TEXT("_max_hp"),U->Stats.MaxHP);
			S->SetBoolField(FString(Prefix)+TEXT("_fogged"),U->bFogged);
			const auto It = EnemyBarState.alpha.find(Id);
			S->SetNumberField(FString(Prefix)+TEXT("_alpha"),It == EnemyBarState.alpha.end() ? 0 : It->second);
			S->SetBoolField(FString(Prefix)+TEXT("_drawn"),EnemyBarPaints.Contains(Id));
			if (const FEnemyBarPaint* Paint = EnemyBarPaints.Find(Id))
			{
				S->SetNumberField(FString(Prefix)+TEXT("_fraction"),Paint->Fraction);
				S->SetStringField(FString(Prefix)+TEXT("_head_mode"),Paint->HeadMode);
				S->SetNumberField(FString(Prefix)+TEXT("_frame_width"),Paint->Geometry.frame.w);
				S->SetNumberField(FString(Prefix)+TEXT("_frame_height"),Paint->Geometry.frame.h);
				S->SetNumberField(FString(Prefix)+TEXT("_frame_x"),Paint->Geometry.frame.x);
				S->SetNumberField(FString(Prefix)+TEXT("_frame_y"),Paint->Geometry.frame.y);
			}
		};
		UnitFields(TEXT("hero"),Hero); UnitFields(TEXT("foe"),Foe);
		S->SetBoolField(TEXT("hero_targets_foe"),AI->UICombatTarget() == Foe);
		int32 Visible = 0;
		for (const TWeakObjectPtr<AEIUnit>& W : P.Crowd) if (W.IsValid() && EnemyBarPaints.Contains(W->GetUniqueID())) ++Visible;
		S->SetNumberField(TEXT("visible_fixture_bars"),Visible);
		P.Stages.Add(MakeShared<FJsonValueObject>(S));
	};
	auto Shot = [&](const TCHAR* Name)
	{
		const FString Path = FPaths::ChangeExtension(P.Output,FString(Name)+TEXT(".png"));
		FScreenshotRequest::RequestScreenshot(Path,true,false);
		P.Screenshots.Add(MakeShared<FJsonValueString>(Path));
	};
	if (P.Phase == 30) { if (P.PhaseFrames < 2) return; }
	else if (P.Phase != 22 && P.Phase != 24 && (P.PhaseFrames < 4 || P.PhaseTime < (P.Phase == 11 ? 0.9f : 0.5f))) return;
	const TCHAR* ShotName = P.Phase == 1 ? TEXT("hurt") : P.Phase == 12 ? TEXT("helmet") : P.Phase == 13 ? TEXT("severed")
		: P.Phase == 14 ? TEXT("capped") : P.Phase == 16 ? TEXT("direct") : nullptr;
	// Screenshot readback can take longer than a whole phase. Paint its stable
	// state first; change the next phase only on a later frame.
	if (ShotName && !P.bShotRequested) { Shot(ShotName); P.bShotRequested = true; return; }
	switch (P.Phase)
	{
	case 0: Snapshot(TEXT("healthy")); EnemyBarProbeHealth(Foe,.5f); break;
	case 1: Snapshot(TEXT("hurt")); EnemyBarProbeHealth(Foe,1); AI->OrderAttack(Foe); break;
	case 2: Snapshot(TEXT("ordered")); AI->ScriptStop(); break;
	case 3: Snapshot(TEXT("stopped")); EnemyBarProbeHealth(Foe,.5f); Foe->SetScriptHidden(true); break;
	case 4: Snapshot(TEXT("hidden")); Foe->SetScriptHidden(false); Foe->SetFogged(true); break;
	case 5: Snapshot(TEXT("fogged")); Foe->SetFogged(false); EIOptions::Set("enemy_hp_bars",0); break;
	case 6: Snapshot(TEXT("off")); EIOptions::Set("enemy_hp_bars",1); Key(EKeys::ScrollLock,true); Key(EKeys::ScrollLock,false); break;
	case 7: Snapshot(TEXT("auto-keyboard")); Key(EKeys::Gamepad_FaceButton_Bottom,true); Key(EKeys::Gamepad_FaceButton_Bottom,false); break;
	case 8: Snapshot(TEXT("auto-pad")); PC->RecordInputDeviceMouse(FVector2D(10,0)); break;
	case 9: Snapshot(TEXT("auto-jitter")); PC->RecordInputDeviceMouse(FVector2D(35,0)); break;
	case 10: Snapshot(TEXT("auto-mouse")); EIOptions::Set("enemy_hp_bars",2); Foe->PlayAction(TEXT("attack")); break;
	case 11:
		Snapshot(TEXT("head"));
		if (const ei::Database* Db = UEIGameDataSubsystem::Db(this))
		{
			for (const ei::DbRow& Row : Db->table("armors")) if (ei::Database::number(Row,"type_id",-1) == 0)
			{
				const std::string Name = ei::Database::text(Row,"name");
				P.Helm = UTF8_TO_TCHAR(Name.c_str());
				FEIUnitSpawn Spawn = Foe->SpawnRecord;
				Spawn.bHasArmors = true; Spawn.Armors = {P.Helm}; Foe->SetupGear(Spawn); break;
			}
		}
		if (P.Helm.IsEmpty()) { Finish(TEXT("no original helmet fixture")); return; }
		break;
	case 12: Snapshot(TEXT("helmet")); Foe->Figure->SetSevered(1,false); break;
	case 13:
		Snapshot(TEXT("severed")); Foe->Figure->SetSevered(0,false);
		for (const TWeakObjectPtr<AEIUnit>& W : P.Crowd) if (AEIUnit* U = W.Get()) { U->SetScriptHidden(false); EnemyBarProbeHealth(U,.5f); }
		break;
	case 14: Snapshot(TEXT("capped")); Cycle(); break;
	case 15:
		Snapshot(TEXT("direct-uncapped")); EIOptions::Set("enemy_hp_bars",0); EnemyBarProbeHealth(Hero,.5f);
		for (int32 I = 1; I < P.Crowd.Num(); ++I) if (P.Crowd[I].IsValid()) P.Crowd[I]->SetScriptHidden(true);
		break;
	case 16: Snapshot(TEXT("direct-off")); Cycle(); break;
	case 17: Snapshot(TEXT("first-person")); PC->SetPause(true); break;
	case 18: Snapshot(TEXT("first-person-paused")); PC->SetPause(false); SetJournal(true); break;
	case 19: Snapshot(TEXT("direct-journal")); SetJournal(false); PC->SelectOnly(nullptr); break;
	case 20: Snapshot(TEXT("direct-no-selection")); PC->SelectOnly(Hero); Cycle(); break;
	case 21:
		// The foe has to outlive this one strike for the paid cast below: a copy of the hero at full health was
		// sometimes killed by it (a severed head or a strong hit), and the healing order on a dead target is then
		// rightly dropped, timing the probe out at phase 24 (2 to 4 of 6 runs, 2026-12-07). A larger pool keeps
		// every bar fraction the stages read.
		Foe->Stats.MaxHP *= 20.0f;
		if (!Foe->Body.empty) ei::play::setBodyMaxHp(Foe->Body,Foe->Stats.MaxHP);
		EIOptions::Set("enemy_hp_bars",2); EnemyBarProbeHealth(Hero,1); EnemyBarProbeHealth(Foe,1);
		Foe->SetActorLocation(Hero->GetActorLocation()+FVector(80,0,0),false,nullptr,ETeleportType::TeleportPhysics);
		Hero->SetActorRotation(FRotator::ZeroRotator); AI->OrderAttack(Foe); AI->SetActorTickEnabled(true);
		break;
	case 22:
		if (!AI->RecoveringFromAttack()) return;
		AI->SetActorTickEnabled(false); AI->ScriptStop(); P.bCommitted = AI->UICombatTarget() == Foe;
		P.Result->SetBoolField(TEXT("committed_hit_relationship"),P.bCommitted);
		{
			TSharedRef<FJsonObject> Stamp = MakeShared<FJsonObject>();
			AI->UICombatFields(*Stamp);
			Stamp->SetNumberField(TEXT("age"),P.Age);
			Stamp->SetNumberField(TEXT("phase_time"),P.PhaseTime);
			P.Result->SetObjectField(TEXT("hit_committed_stamp"),Stamp);
		}
		break;
	case 23:
		if (AI->UICombatTarget()) { if (P.PhaseTime < 5) return; Finish(TEXT("committed hit relationship did not expire")); return; }
		P.Result->SetBoolField(TEXT("committed_hit_expired"),true);
		Hero->Mana = FMath::Max(Hero->Stats.MaxMana,10000.0f); P.BeforeCasts = AI->CastsStarted;
		AI->OrderCast(TEXT("healing"),Foe,Foe->GetActorLocation());
		AI->SetActorTickEnabled(true);
		break;
	case 24:
		if (AI->CastsStarted <= P.BeforeCasts && !AI->IsCasting() && !P.Result->HasField(TEXT("cast_dropped_foe_fogged")))
		{
			// The order ended without a cast: note what the party knew of the foe then (AEIUnitAI::PartyKnows).
			P.Result->SetBoolField(TEXT("cast_dropped_foe_fogged"),Foe->bFogged);
			P.Result->SetBoolField(TEXT("cast_dropped_foe_script_hidden"),Foe->bScriptHidden);
			P.Result->SetBoolField(TEXT("cast_dropped_foe_hidden"),Foe->IsHidden());
			P.Result->SetBoolField(TEXT("cast_dropped_foe_alive"),Foe->IsAlive());
			P.Result->SetBoolField(TEXT("cast_dropped_party_knows"),AI->PartyKnows(Foe));
			P.Result->SetNumberField(TEXT("cast_dropped_distance_cm"),FVector::Dist2D(Hero->GetActorLocation(),Foe->GetActorLocation()));
			P.Result->SetNumberField(TEXT("cast_dropped_phase_time"),P.PhaseTime);
		}
		if (AI->CastsStarted <= P.BeforeCasts) return;
		AI->SetActorTickEnabled(false); AI->ScriptStop(); P.bCast = AI->UICombatTarget() == Foe;
		P.Result->SetBoolField(TEXT("paid_cast_relationship"),P.bCast);
		{
			TSharedRef<FJsonObject> Stamp = MakeShared<FJsonObject>();
			AI->UICombatFields(*Stamp);
			Stamp->SetNumberField(TEXT("age"),P.Age);
			Stamp->SetNumberField(TEXT("phase_time"),P.PhaseTime);
			P.Result->SetObjectField(TEXT("paid_cast_stamp"),Stamp);
		}
		break;
	case 25:
		if (AI->UICombatTarget()) { if (P.PhaseTime < 10) return; Finish(TEXT("paid cast relationship did not expire")); return; }
		P.Result->SetBoolField(TEXT("paid_cast_expired"),true);
		EnemyBarProbeHealth(Foe,.5f);
		if (UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this)) D->Zone.type = "brief";
		break;
	case 26:
		Snapshot(TEXT("village"));
		if (UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this)) D->Zone.type = "game";
		Mode->bEscLoading = true;
		break;
	case 27: Snapshot(TEXT("loading")); Mode->bEscLoading = false; Foe->Kill(ei::anim::BlowSide::Front); break;
	case 28:
		Snapshot(TEXT("dead")); P.Crowd.Swap(0,1);
		if (AEIUnit* Replacement = P.Crowd[0].Get()) { Replacement->SetScriptHidden(false); EnemyBarProbeHealth(Replacement,.5f); }
		break;
	case 29: Snapshot(TEXT("registered")); Mode->Units.Remove(Foe); break;
	case 30: Snapshot(TEXT("removed")); Mode->Units.Add(Foe); break;
	case 31: Snapshot(TEXT("restored")); Hero->Kill(ei::anim::BlowSide::Front); break;
	case 32: Snapshot(TEXT("no-living-party")); Finish(FString()); return;
	default: Finish(TEXT("unknown bar stage")); return;
	}
	++P.Phase; P.PhaseTime = 0; P.PhaseFrames = 0; P.bShotRequested = false;
}
