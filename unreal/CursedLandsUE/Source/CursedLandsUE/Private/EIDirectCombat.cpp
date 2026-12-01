#include "EIUnitAI.h"
#include "EIUnit.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIDirectAim.h"
#include "EIMissile.h"
#include "EIArenaHooks.h"
#include "EIFormats_direct.h"
#include "EIGameMode.h"
#include "EngineUtils.h"
#include "EIAudioSubsystem.h"
#include "EIFormats_audio.h"

void AEIUnitAI::SetDirectControlled(bool bOn)
{
	if (!bOn)
	{
		CancelDirectInput();
		// AUD-3a5232a: unit.gd cancel_direct_attack (session.gd release) drops an accepted strike that has not
		// started; one already swinging (DirectImpactIn) still lands.
		bDirectStrikeDue = false;
		if (auto* Actor = Unit()) Actor->StopDirectSteering();
	}
	bDirectControlled = bOn;
	if (bOn && Unit() && !Unit()->bScriptBlocked)
	{
		ScriptStop();
		PartyLeader.Reset();
		bFollowMove = bSwarm = bSwarmWaiting = false;
		RetryUntil = -1.0;
	}
}

bool AEIUnitAI::DirectMelee(const FVector& Direction, int32 Aim)
{
    return Unit() && !Unit()->Stats.bRanged && DirectAttack(Direction,Aim);
}

bool AEIUnitAI::DirectInputBusy() const
{
    return bDirectStrikeDue || RecoveringFromAttack() || DirectCastProtected() || (Unit() && Unit()->InAction());
}
void AEIUnitAI::UpdateDirectAim(const FVector& Offset, const FVector& Direction)
{
    if(!ei::direct::validView({float(Offset.X/100),float(Offset.Y/100),float(Offset.Z/100)},
        {float(Direction.X),float(Direction.Y),float(Direction.Z)})) return;
    DirectViewOffset=Offset; DirectViewDirection=Direction.GetSafeNormal();
    DirectViewUntil=GetWorld()->GetRealTimeSeconds()+.5;
}
void AEIUnitAI::FaceDirectHeading(float Heading)
{
    auto* Actor = Unit();
    if (Actor && !DirectCombatTurning() && (Actor->IsDirectSteering() || (!Actor->bScriptBlocked && IsIdle())))
        Actor->SetActorRotation(FRotator(0, Heading, 0));
}
void AEIUnitAI::DirectMissileContact(AEIUnit* Victim, const ei::direct::Shot& Carried, const FGuid& LaunchWeapon)
{
    if(!Unit() || !Victim || !Victim->IsAlive()) return;
    ResolveHitWith(Victim, &Carried, false, false, LaunchWeapon);
    ++DirectContacts;
}

bool AEIUnitAI::SubmitDirectAttack(const FVector& Direction,int32 Aim,bool bAck)
{
    AEIUnit* U=Unit();
    if(!HasAuthority() || !bDirectControlled || !U || !U->IsAlive() || U->bScriptBlocked
        || !FMath::IsFinite(Direction.SizeSquared()) || Direction.IsNearlyZero())return false;
    ++DirectAttackRequests;
    if(DirectInputBusy())
    {
        DirectInputs.post({float(Direction.X),float(Direction.Y),float(Direction.Z),Aim});
        QueuedAttackView.Reset();
        if (DirectViewUntil >= GetWorld()->GetRealTimeSeconds())
            QueuedAttackView.Emplace(DirectViewOffset, DirectViewDirection);
        bDirectInputAck=bAck;++DirectBufferPosts;return true;
    }
    CancelDirectInput();
    if(!DirectAttack(Direction,Aim))return false;
    if(bAck)UEIAudioSubsystem::Ack(U,ei::acks::ATTACK);
    return true;
}
void AEIUnitAI::TickDirectInput()
{
    AEIUnit* U=Unit();
    if(!HasAuthority() || !bDirectControlled || !U || !U->IsAlive() || U->bScriptBlocked)
    {CancelDirectInput();return;}
    ei::direct::MeleeInput Input;
    if(!DirectInputs.take(!DirectInputBusy(),Input))return;
    const bool Ack=bDirectInputAck;bDirectInputAck=false;
    const TOptional<FRay> TapView = QueuedAttackView;
    QueuedAttackView.Reset();
    if (!DirectAttack(FVector(Input.x, Input.y, Input.z), Input.aim)) return;
    if (!U->Stats.bRanged)
    {
        bDirectStrikeView = TapView.IsSet();
        if (TapView)
        {
            DirectStrikeViewOffset = TapView->Origin;
            DirectStrikeViewDirection = TapView->Direction;
        }
    }
    ++DirectBufferFired;
    if (Ack) UEIAudioSubsystem::Ack(U, ei::acks::ATTACK);
}

bool AEIUnitAI::DirectAttack(const FVector& Direction, int32 Aim)
{
	AEIUnit* U = Unit();
	if (!U || !U->IsAlive() || U->bScriptBlocked || DirectInputBusy() || !FMath::IsFinite(Direction.SizeSquared()) || Direction.IsNearlyZero()) return false;
	if (U->Stance != ei::play::StanceStand && !U->SetStance(ei::play::StanceStand)) return false;
	ScriptStop();
	AlertBy(2);
	DirectStrikeDirection = Direction.GetSafeNormal();
    bDirectStrikeView=DirectViewUntil>=GetWorld()->GetRealTimeSeconds();
    DirectStrikeViewOffset=DirectViewOffset; DirectStrikeViewDirection=DirectViewDirection;
	DirectStrikeAim = Aim >= 0 && Aim < 6 ? Aim : -1;
	bDirectStrikeDue = true;
	bDirectAlert = true;
	return true;
}

bool FEISavedDirectWeapon::IsValid() const
{
	return DamageTypes.Num() == 7 && !DamageTypes.ContainsByPredicate([](float Factor) { return !FMath::IsFinite(Factor); })
		&& FMath::IsFinite(DamageMin) && FMath::IsFinite(DamageMax) && DamageMin <= DamageMax
		&& FMath::IsFinite(Reach) && FMath::IsFinite(Range)
		&& FMath::IsFinite(HitRandom) && HitRandom >= 0.0f && double(HitRandom) < double(MAX_int32)
		&& FMath::IsFinite(BackstabPerk);
}

FEISavedDirectWeapon AEIUnitAI::CaptureDirectWeapon()
{
	AEIUnit* U = Unit();
	const FEIUnitStats& Stats = U->Stats;
	FEISavedDirectWeapon Weapon;
	Weapon.bPresent = true;
	Weapon.bRanged = Stats.bRanged;
	Weapon.Instance = U->RememberHeldWeapon();
	Weapon.DamageMin = Stats.DamageMin;
	Weapon.DamageMax = Stats.DamageMax;
	for (int32 I = 0; I < 7; ++I)
		Weapon.DamageTypes.Add(Stats.DamageTypes.IsValidIndex(I) ? Stats.DamageTypes[I] : (I == 2 ? 1.0f : 0.0f));
	Weapon.Reach = Stats.Reach;
	Weapon.Range = Stats.Range;
	Weapon.AttackRating = U->AttackRating(EIArenaHooks::Difficulty(U, EIDifficultyLevel()));
	Weapon.HitRandom = FMath::Max(0.0f, Stats.HitRandom);
	Weapon.BackstabPerk = Stats.BackstabPerk;
	return Weapon;
}

// unit.gd _do_direct_attack: the swing starts on a tick, once the clip is over, the unit faces its way,
// the strike delay has run and the cross to the combat stance has played.
void AEIUnitAI::DirectStrikeTick(float DeltaSeconds)
{
    TickDirectInput();
	AEIUnit* U = Unit();
	// _draw_step: readiness lasts through repeated swings, until the cooldown is 0.3 s over with no blow to come.
	if (bDirectAlert && !bDirectStrikeDue && DirectImpactIn < 0.0f && Cooldown <= -0.3f)
	{
		bDirectAlert = false;
	}
	if (!bDirectStrikeDue || !U || !U->IsAlive())
	{
		return;
	}
	if (U->InAction() || !bLogicFrame)
	{
		return;
	}
	FRotator Rot = U->GetActorRotation();
	const float Yaw = DirectStrikeDirection.Rotation().Yaw;
	if (FMath::Abs(FMath::FindDeltaAngleDegrees(Rot.Yaw, Yaw)) > 0.5f)
	{
		Rot.Yaw = FMath::FixedTurn(Rot.Yaw, Yaw, U->TurnRate * DeltaSeconds);
		U->SetActorRotation(Rot);
		if (FMath::Abs(FMath::FindDeltaAngleDegrees(Rot.Yaw, Yaw)) > 0.5f)
		{
			return;
		}
	}
	if (Cooldown > 0.0f || U->StandingCrossDue(U->GetVelocity().Size2D()))
	{
		return;
	}
	bDirectStrikeDue = false;
	DirectStrikeWeapon = CaptureDirectWeapon();
	const float Len = U->PlayAction(TEXT("attack"));
	NoteUICombatAction(Len);
	const FEIUnitStats& S = U->Stats;
	const int32 Delay = ei::play::strikeDelayTicks(S.bArmed ? S.WeaponActions : S.TuningActions, U->Actions(), S.bArmed);
	Cooldown = FMath::Max(Delay * ei::play::LogicTick, Len);
	StrikeDelayLeft = Delay * ei::play::LogicTick;  // rescaled with the rate (ACC-71015af)
	StrikeClipLeft = Len;
	StrikeDelayRate = U->Actions();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const int32 Frame = Data ? Data->AdbHitFrame(U->Figure->Template(), U->Figure->CurrentClip()) : -1;
	const int32 Ticks = ei::anim::hitTicks(Frame, S.AnimSpeed);
	DirectImpactIn = Ticks > 0 ? Ticks * ei::play::LogicTick : FMath::Max(ei::play::LogicTick, (Len > 0.0f ? Len : 1.2f) * .5f);
	ImpactsFromFrame += Ticks > 0;
	++DirectSwings;
}

// DirectCombat.melee_target: the nearest living unit the blow in this direction reaches, with a clear line from
// the chest to it. The reticle reads it each 0.08 s (preview), the impact once.
AEIUnit* AEIUnitAI::DirectMeleeTarget(const FVector& Direction, TOptional<float> WeaponRange) const
{
	AEIUnit* U = Unit();
	if (!U) return nullptr;
	const FVector Feet = U->FeetLocation();
	const float Height = U->GetSimpleCollisionHalfHeight() * 2.0f;
	const FVector Origin = Feet + FVector(0, 0, FMath::Max(30.0f, Height * .7f));
	AEIUnit* Best = nullptr;
	float Nearest = TNumericLimits<float>::Max();
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		AEIUnit* T = *It;
		if (T == U || !T->IsAlive() || T->bScriptHidden) continue;
		const FVector At = T->FeetLocation(), Offset = At - Feet;
		const float Distance = Offset.Size2D();
		const float TargetHeight = T->GetSimpleCollisionHalfHeight() * 2.0f;
		const float AttackReach = WeaponRange.IsSet() ? MeleeReach(T, WeaponRange.GetValue()) : Reach(T);
		if (Distance >= Nearest || !ei::direct::meleeContact(Offset.X / 100, Offset.Y / 100,
			Direction.X, Direction.Y, Direction.Z,
			T->BodyRadius() / 100, AttackReach / 100, Feet.Z / 100, Height / 100, At.Z / 100, TargetHeight / 100)) continue;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(EIDirectMelee), false, U);
		Params.AddIgnoredActor(T);
		FCollisionObjectQueryParams Objects;
		Objects.AddObjectTypesToQuery(ECC_WorldStatic);
		Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
		FHitResult Hit;
		if (GetWorld()->LineTraceSingleByObjectType(Hit, Origin, At + FVector(0, 0, FMath::Max(30.0f, TargetHeight * .7f)), Objects, Params)) continue;
		Best = T;
		Nearest = Distance;
	}
	return Best;
}

void AEIUnitAI::DirectMeleeTick(float DeltaSeconds)
{
	// unit.gd: a pending hit lands on the tick it counts down to. On the float sum a blow due now can read 1e-7, which held it a tick.
	if (DirectImpactIn < 0.0f || (DirectImpactIn -= DeltaSeconds) > LogicSumSlack) return;
	DirectImpactIn = -1.0f;
	AEIUnit* U = Unit();
	if (!U || !U->IsAlive()) return;
    // Older saves carry only the timer and aim, so use the restored weapon
    // when they reach contact.
    const bool bPreparedWeapon = DirectStrikeWeapon.bPresent;
    FEISavedDirectWeapon Weapon = bPreparedWeapon ? MoveTemp(DirectStrikeWeapon) : CaptureDirectWeapon();
    DirectStrikeWeapon = {};
    // Match the reticle's camera-to-muzzle convergence. A steep eye ray is
    // too low if reused unchanged from the hands, especially against small targets.
    FVector Direction = DirectStrikeDirection;
    if (Weapon.bRanged && bDirectControlled && DirectViewUntil >= GetWorld()->GetRealTimeSeconds())
        Direction = EIDirectAim::Converged(U, DirectViewOffset, DirectViewDirection);
    else if (bDirectStrikeView)
        Direction = EIDirectAim::Converged(U, DirectStrikeViewOffset, DirectStrikeViewDirection);
    if (Weapon.bRanged)
    {
        const FBlowDamage Damage = SampleBlowDamage(false, &Weapon);
        ei::direct::Shot Record{Damage.Raw, Damage.Types, DirectStrikeAim};
        if (bPreparedWeapon) Record.accuracy = ei::direct::Accuracy{Weapon.AttackRating, Weapon.HitRandom};
        FActorSpawnParameters Params; Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        if(AEIMissile* M=GetWorld()->SpawnActor<AEIMissile>(AEIMissile::StaticClass(),EIDirectAim::Muzzle(U),FRotator::ZeroRotator,Params))
        {
            M->LaunchDirect(U, Direction, Record, Weapon.Reach, Weapon.Instance);
            ++Shots;
        }
        return;
    }
	AEIUnit* Best = DirectMeleeTarget(Direction, Weapon.Range);
	if (Best)
	{
		// Contact uses the ordinary attack/defence, armour, wounds and weapon
		// spell pipeline. Target is transient so no pursuit can survive it.
		const TWeakObjectPtr<AEIUnit> Saved = Target;
		const int32 SavedAim = StrikeAim;
		Target = Best;
		StrikeAim = DirectStrikeAim;
		const AEIUnitAI* TAI = Cast<AEIUnitAI>(Best->GetController());
		const FVector F = Best->GetActorForwardVector();
		// The feet in 3D (530a60, AUD-8091e63).
		const FVector BestFeet = Best->FeetLocation(), UFeet = U->FeetLocation();
		const bool bBackstab = ei::play::backstabs(U->bPlayerUnit, TAI && TAI->IsAlert(), {float(F.X), float(-F.Y)},
			{float(BestFeet.X), float(-BestFeet.Y), float(BestFeet.Z)}, {float(UFeet.X), float(-UFeet.Y), float(UFeet.Z)});
		if (bPreparedWeapon) ResolveHitWith(Best, nullptr, false, bBackstab, Weapon.Instance, nullptr, &Weapon);
		else ResolveHit(Best, nullptr, bBackstab);
		Target = Saved;
		StrikeAim = SavedAim;
		++DirectContacts;
	}
}
