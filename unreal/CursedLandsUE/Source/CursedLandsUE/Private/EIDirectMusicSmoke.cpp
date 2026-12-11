// -EIPlayDirectMusic (GitHub #175): the leader in first-person direct control swings at a hostile creature of the
// map, as a player clicks, with the creature's own AI on. It records when the music's combat flag rises and when
// the combat music takes over, from the first swing, and how the creature answers.
#include "EIPlayerController.h"
#include "EIOptions.h"
#include "EIMusicSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
struct FEIDirectMusic
{
	bool bStarted = false;
	double StartAt = 0.0, FirstSwingAt = -1.0, NextLog = 0.0;
	double FlagAt = -1.0, CombatAt = -1.0, VictimActAt = -1.0, ContactAt = -1.0;
	int32 Swings = 0, Contacts = 0;
	TWeakObjectPtr<AEIUnit> Victim;
	FString Name, Log;
};
FEIDirectMusic GMusic;
}

void AEIPlayerController::DirectMusicSmoke()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayDirectMusic"));
	if (!bOn || Selected.IsEmpty() || !Selected[0].IsValid() || !DirectUsable()) return;
	AEIUnit* U = Selected[0].Get();
	// The zone's opening story blocks the hero while its line plays (a SCENARIO_BLOCK ack). The Russian voice's opening
	// outlasts the whole run, so the fight never began (no swing, test_unreal_combat_sound). Once he is up from the
	// floor the smoke clears it, as the aim wheel's and the click smokes do (CL-639).
	if (!GMusic.bStarted && !U->InAction()) U->bScriptBlocked = false;
	if (U->bScriptBlocked || (!GMusic.bStarted && U->InAction())) return;
	AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
	if (!AI) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (!GMusic.bStarted)
	{
		GMusic.bStarted = true;
		GMusic.StartAt = Now;
		DirectMode = 3;
		EIOptions::Keep("control_mode", 3);  // CL-203: kept as the chosen view, as F6 does; under Auto (control_mode 0, the default) a keyboard key put the view back to tactical
		float Nearest = TNumericLimits<float>::Max();
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		{
			AEIUnit* T = *It;
			if (T == U || !T->IsAlive() || T->bPlayerUnit || T->bScriptHidden || !AI->IsHostile(T) || !Cast<AEIUnitAI>(T->GetController())) continue;
			const float D = FVector::Dist2D(T->GetActorLocation(), U->GetActorLocation());
			if (D < Nearest) { Nearest = D; GMusic.Victim = T; }
		}
		if (GMusic.Victim.IsValid()) GMusic.Name = GMusic.Victim->Prototype;
		return;
	}
	AEIUnit* T = GMusic.Victim.Get();
	if (!T) return;
	const double Age = Now - GMusic.StartAt;
	const UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(this);
	const AEIUnitAI* TAI = Cast<AEIUnitAI>(T->GetController());
	// The calm music has started (the hold ends on world tick 90) before the fight.
	if (Age < 12.0)
	{
		const FVector Forward = FRotator(0, DirectHeading, 0).Vector();
		T->SetActorLocation(U->FeetLocation() + Forward * 120.f + FVector(0, 0, T->GetSimpleCollisionHalfHeight()), false, nullptr, ETeleportType::TeleportPhysics);
		T->GetCharacterMovement()->StopMovementImmediately();
		return;
	}
	if (GMusic.FirstSwingAt >= 0.0)
	{
		const double Since = Now - GMusic.FirstSwingAt;
		if (GMusic.FlagAt < 0.0 && Music && Music->CombatFlag == 2) GMusic.FlagAt = Since;
		if (GMusic.CombatAt < 0.0 && Music && Music->Rules().combat) GMusic.CombatAt = Since;
		if (GMusic.VictimActAt < 0.0 && TAI && TAI->HostileAct()) GMusic.VictimActAt = Since;
		if (GMusic.ContactAt < 0.0 && AI->DirectContacts > 0) GMusic.ContactAt = Since;
		if (Now >= GMusic.NextLog)
		{
			GMusic.NextLog = Now + 0.5;
			GMusic.Log += FString::Printf(TEXT("%.1f:%s%s%s hp%.0f "), Since, Music && Music->CombatFlag == 2 ? TEXT("F") : TEXT("-"),
				TAI && TAI->HostileAct() ? TEXT("A") : TEXT("-"), Music && Music->Rules().combat ? TEXT("C") : TEXT("-"), T->HP);
		}
	}
	GMusic.Swings = AI->DirectSwings;
	GMusic.Contacts = AI->DirectContacts;
	// Swing whenever the hero can, at the creature (the view turned to it), as a held button does.
	if (!T->IsAlive() || AI->DirectInputBusy()) return;
	const FVector To = T->GetActorLocation() - U->GetActorLocation();
	DirectHeading = To.Rotation().Yaw;
	DirectTilt = -7.f;
	if (GMusic.FirstSwingAt < 0.0) { GMusic.FirstSwingAt = Now; GMusic.NextLog = Now; }
	DirectAction(false);
}

void AEIPlayerController::DirectMusicFields(FJsonObject& J) const
{
	J.SetStringField(TEXT("direct_music_victim"), GMusic.Name);
	J.SetNumberField(TEXT("direct_music_swings"), GMusic.Swings);
	J.SetNumberField(TEXT("direct_music_contacts"), GMusic.Contacts);
	J.SetNumberField(TEXT("direct_music_swing_at"), GMusic.FirstSwingAt < 0.0 ? -1.0 : GMusic.FirstSwingAt - GMusic.StartAt);
	J.SetNumberField(TEXT("direct_music_contact_s"), GMusic.ContactAt);
	J.SetNumberField(TEXT("direct_music_flag_s"), GMusic.FlagAt);
	J.SetNumberField(TEXT("direct_music_combat_s"), GMusic.CombatAt);
	J.SetNumberField(TEXT("direct_music_victim_act_s"), GMusic.VictimActAt);
	J.SetStringField(TEXT("direct_music_log"), GMusic.Log);
}
