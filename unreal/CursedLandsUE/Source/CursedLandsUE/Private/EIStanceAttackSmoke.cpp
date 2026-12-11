// -EIPlayStanceAttack[=1|2] (GitHub #118, #120): the leader crawls (2, the default) or kneels (1), then gets an attack
// order on a hostile creature a few metres ahead, as a player clicks it. It records whether the leader's stand-up
// ("cross") clip played before the first strike, and how fast the leader moved when it stood.
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFigureComponent.h"
#include "EIFormats.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
struct FEIStanceAttack
{
	int32 Step = 0, Stance = 2, CrossesAtOrder = 0, CrossesAtStand = -1, StrikesAtStand = -1;
	double At = 0.0, OrderAt = -1.0, StoodAt = -1.0;
	float SpeedAtStand = -1.0f;
	bool bStood = false;
	FString Victim, Cross, Log;
	TWeakObjectPtr<AEIUnit> Target;
};
FEIStanceAttack GStance;
}

void AEIPlayerController::StanceAttackSmoke()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayStanceAttack")) || FCString::Strifind(FCommandLine::Get(), TEXT("-EIPlayStanceAttack=")) != nullptr;
	if (!bOn || Selected.IsEmpty() || !Selected[0].IsValid()) return;
	AEIUnit* U = Selected[0].Get();
	AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
	if (!AI) return;
	// CL-644: zone1's opening line keeps the hero script-blocked for the whole run with the Russian voice; once Zak is
	// up and the smoke has not begun, the smoke clears it, as the escape and music smokes do.
	if (GStance.Step == 0 && U->bScriptBlocked && !U->InAction()) U->bScriptBlocked = false;
	if (U->bScriptBlocked) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (GStance.Step == 0)
	{
		if (U->InAction()) return;  // zone1's opening: Zak wakes on the floor
		int32 Want = 2;
		FParse::Value(FCommandLine::Get(), TEXT("EIPlayStanceAttack="), Want);
		GStance.Stance = FMath::Clamp(Want, 1, 2);
		float Nearest = TNumericLimits<float>::Max();
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		{
			AEIUnit* T = *It;
			if (T == U || !T->IsAlive() || T->bPlayerUnit || T->bScriptHidden || !AI->IsHostile(T) || !Cast<AEIUnitAI>(T->GetController())) continue;
			const float D = FVector::Dist2D(T->GetActorLocation(), U->GetActorLocation());
			if (D < Nearest) { Nearest = D; GStance.Target = T; }
		}
		AEIUnit* T = GStance.Target.Get();
		if (!T) { GStance.Step = 99; return; }
		GStance.Victim = T->Prototype;
		// The creature waits where it is put (its AI off): only the leader's clips are measured.
		if (AEIUnitAI* TAI = Cast<AEIUnitAI>(T->GetController()))
		{
			TAI->ScriptStop();
			TAI->SetActorTickEnabled(false);
		}
		// Out of sight until the order (a creature in view stood the leader up by itself).
		T->SetActorLocation(U->GetActorLocation() + FVector(0, 0, -20000.f), false, nullptr, ETeleportType::TeleportPhysics);
		T->GetCharacterMovement()->StopMovementImmediately();
		SetSelectionGait(GStance.Stance == 2 ? 0 : 1);  // as the posture buttons and keys do
		GStance.At = Now;
		GStance.Step = 1;
		return;
	}
	if (GStance.Step == 1)
	{
		static int32 Last = -1;
		const int32 Key = U->Stance * 100 + U->StanceCrosses * 2 + (U->InAction() ? 1 : 0);
		if (Key != Last && int32(GStance.Log.Len()) < 400) GStance.Log += FString::Printf(TEXT("w%.2f:s%d c%d a%d b%d "), Now - GStance.At, U->Stance, U->StanceCrosses, U->InAction() ? 1 : 0, U->bScriptBlocked ? 1 : 0);
		Last = Key;
		if (Now - GStance.At < 0.5 || U->InAction()) return;
		GStance.Log += FString::Printf(TEXT("before:s%d c%d "), U->Stance, U->StanceCrosses);
		if (AEIUnit* T = GStance.Target.Get())
		{
			float Ahead = 600.f;
			FParse::Value(FCommandLine::Get(), TEXT("EIPlayStanceAttackAt="), Ahead);
			T->SetActorLocation(U->FeetLocation() + U->GetActorForwardVector() * Ahead + FVector(0, 0, T->GetSimpleCollisionHalfHeight()), false, nullptr, ETeleportType::TeleportPhysics);
			T->GetCharacterMovement()->StopMovementImmediately();
		}
		GStance.CrossesAtOrder = U->StanceCrosses;
		GStance.OrderAt = Now;
		AI->OrderAttack(GStance.Target.Get());
		GStance.Step = 2;
		return;
	}
	if (GStance.Step == 2)
	{
		const float Speed = float(U->GetVelocity().Size2D());
		if (!GStance.bStood && U->Stance == ei::play::StanceStand)
		{
			GStance.bStood = true;
			GStance.StoodAt = Now - GStance.OrderAt;
			GStance.SpeedAtStand = Speed;
			GStance.CrossesAtStand = U->StanceCrosses - GStance.CrossesAtOrder;
			GStance.StrikesAtStand = AI->StoodToStrike;
		}
		if (GStance.bStood && GStance.Cross.IsEmpty() && U->StanceCrosses > GStance.CrossesAtOrder) GStance.Cross = U->LastCross;
		static int32 LastKey = -1;
		const int32 Key = U->Stance * 1000 + (U->StanceCrosses - GStance.CrossesAtOrder) * 10 + (U->InAction() ? 1 : 0) + (Speed > 10.0f ? 2 : 0) + AI->StoodToStrike * 100;
		if (Key != LastKey && int32(GStance.Log.Len()) < 900)
		{
			LastKey = Key;
			GStance.Log += FString::Printf(TEXT("%.2f:s%d v%.0f c%d a%d st%d [%s] "), Now - GStance.OrderAt, U->Stance, Speed, U->StanceCrosses - GStance.CrossesAtOrder, U->InAction() ? 1 : 0, AI->StoodToStrike, *U->Figure->CurrentClip());
		}
		if (Now - GStance.OrderAt > 16.0) GStance.Step = 3;
	}
}

void AEIPlayerController::StanceAttackFields(FJsonObject& J) const
{
	J.SetStringField(TEXT("stance_attack_victim"), GStance.Victim);
	J.SetNumberField(TEXT("stance_attack_stance"), GStance.Stance);
	J.SetNumberField(TEXT("stance_attack_step"), GStance.Step);
	J.SetBoolField(TEXT("stance_attack_stood"), GStance.bStood);
	J.SetNumberField(TEXT("stance_attack_stood_s"), GStance.StoodAt);
	J.SetNumberField(TEXT("stance_attack_speed_at_stand"), GStance.SpeedAtStand);
	J.SetNumberField(TEXT("stance_attack_crosses_at_stand"), GStance.CrossesAtStand);
	J.SetStringField(TEXT("stance_attack_cross"), GStance.Cross);
	J.SetStringField(TEXT("stance_attack_log"), GStance.Log);
}
