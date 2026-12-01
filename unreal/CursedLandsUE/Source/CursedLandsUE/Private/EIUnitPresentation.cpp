#include "EIUnitAI.h"

#include "Dom/JsonObject.h"
#include "EIFormats_enemybars.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"

void AEIUnitAI::ClearUICombat()
{
	UIHitTarget.Reset(); UICastTarget.Reset();
	UIHitUntil = UICastUntil = UIActionUntil = -1.0;
	UIActionClip.Reset();
}

void AEIUnitAI::NoteUICombatAction(float Length)
{
	const AEIUnit* U = Unit();
	UIActionClip = U && U->Figure ? U->Figure->CurrentClip() : FString();
	UIActionUntil = GetWorld()->GetTimeSeconds() + Length;
}

void AEIUnitAI::NoteUICommittedHit(AEIUnit* Victim, float ImpactSeconds, float ClipSeconds)
{
	UIHitTarget = Victim;
	UIHitUntil = GetWorld()->GetTimeSeconds() + ImpactSeconds;
	NoteUICombatAction(ClipSeconds);
}

void AEIUnitAI::NoteUIPaidCast(AEIUnit* Victim, float Duration)
{
	UICastTarget = Victim;
	UICastUntil = GetWorld()->GetTimeSeconds() + Duration;
	NoteUICombatAction(Duration);
}

bool AEIUnitAI::UICombatAction() const
{
	const AEIUnit* U = Unit();
	return U && U->IsAlive() && U->InAction() && U->Figure && U->Figure->CurrentClip() == UIActionClip
		&& GetWorld()->GetTimeSeconds() < UIActionUntil;
}

AEIUnit* AEIUnitAI::UICombatTarget() const
{
	using namespace ei::enemybars;
	const AEIUnit* U = Unit();
	Relationship Relation;
	Relation.dead = !U || !U->IsAlive();
	Relation.time = GetWorld()->GetTimeSeconds();
	auto TargetOf = [](const AEIUnit* T) -> ei::enemybars::Target
	{
		return T ? ei::enemybars::Target{Id(T->GetUniqueID()), true, true, !T->IsAlive()} : ei::enemybars::Target{};
	};
	AEIUnit* Hit = UIHitTarget.Get();
	if (Relation.time < UIHitUntil) Relation.pendingHit = TargetOf(Hit);
	AEIUnit* Ordered = State == EState::Fighting ? Target.Get() : State == EState::Casting && CastPhase < 2 ? CastTarget.Get() : nullptr;
	Relation.current.present = State == EState::Fighting || (State == EState::Casting && CastPhase < 2);
	Relation.current.kind = State == EState::Fighting ? OrderKind::Attack : State == EState::Casting ? OrderKind::Cast : OrderKind::Other;
	Relation.current.target = TargetOf(Ordered);
	AEIUnit* Cast = UICastTarget.Get();
	Relation.paidCast = TargetOf(Cast);
	Relation.castUntil = UICastUntil;
	const Id Result = combatTarget(Relation);
	for (AEIUnit* T : {Hit, Ordered, Cast}) if (T && Id(T->GetUniqueID()) == Result) return T;
	return nullptr;
}

void AEIUnitAI::UICombatFields(FJsonObject& Json) const
{
	Json.SetNumberField(TEXT("ui_combat_now"),GetWorld()->GetTimeSeconds());
	Json.SetNumberField(TEXT("ui_combat_real_time"),GetWorld()->GetRealTimeSeconds());
	Json.SetNumberField(TEXT("ui_time_dilation"),GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation());
	Json.SetBoolField(TEXT("ui_world_paused"),GetWorld()->IsPaused());
	Json.SetNumberField(TEXT("ui_pending_hit_until"),UIHitUntil);
	Json.SetNumberField(TEXT("ui_paid_cast_until"),UICastUntil);
	Json.SetNumberField(TEXT("ui_combat_state"),int32(State));
	Json.SetNumberField(TEXT("ui_order_target"),Target.IsValid() ? double(Target->GetUniqueID()) : -1.0);
	Json.SetNumberField(TEXT("ui_hit_target"),UIHitTarget.IsValid() ? double(UIHitTarget->GetUniqueID()) : -1.0);
	Json.SetNumberField(TEXT("ui_cast_target"),UICastTarget.IsValid() ? double(UICastTarget->GetUniqueID()) : -1.0);
}
