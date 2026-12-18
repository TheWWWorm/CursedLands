#include "EIMissile.h"
#include "EIArenaHooks.h"
#include "EIDirectAim.h"

#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EIFormats.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/DamageEvents.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/ConstructorHelpers.h"

int32 AEIMissile::Launched = 0;
int32 AEIMissile::Arrived = 0;
int32 AEIMissile::DirectLaunched = 0;
int32 AEIMissile::DirectArrived = 0;
int32 AEIMissile::DirectBlocked = 0;
int32 AEIMissile::DirectExpired = 0;

AEIMissile::AEIMissile()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;  // world.gd: projectiles fly after every unit's tick
	Shaft = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Shaft"));
	RootComponent = Shaft;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (Cylinder.Succeeded())
	{
		Shaft->SetStaticMesh(Cylinder.Object);
	}
	// projectile.gd: a 0.9 m shaft of radius 0.015 m along the flight (the
	// engine cylinder is 1 m tall, 0.5 m in radius, along Z).
	Shaft->SetRelativeScale3D(FVector(0.03f, 0.03f, 0.9f));
	Shaft->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Shaft->SetCastShadow(false);
	Shaft->SetCanEverAffectNavigation(false);
}

void AEIMissile::SaveRunning(UWorld* World, TArray<FEISavedPhysicalShot>& Out,
	TFunctionRef<FEISavedMissileActorRef(const AEIUnit*)> RefOf)
{
	Out.Reset();
	const auto RefTo = [&RefOf](const AEIUnit* Unit, const FString& Key) -> FEISavedMissileActorRef
	{
		if (!Key.IsEmpty()) return {EISavedMissileActorKind::Guest, INDEX_NONE, Key};  // still waiting for it
		return Unit ? RefOf(Unit) : FEISavedMissileActorRef{};
	};
	for (TActorIterator<AEIMissile> It(World); It; ++It)
	{
		const AEIMissile& Shot = **It;
		if (Shot.IsActorBeingDestroyed() || Shot.bReplicaVisual) continue;
		const AEIUnit* Shooter = Shot.Source.Get();
		const AEIUnit* Victim = Shot.Target.Get();
		if (Shot.bDirect ? (!Shooter && Shot.SourceKey.IsEmpty()) || Shot.Remaining <= 0.0f
			: Shot.TargetKey.IsEmpty() && (!Victim || !Victim->IsAlive())) continue;
		const FEISavedMissileActorRef SourceRef = RefTo(Shooter, Shot.SourceKey);
		const FEISavedMissileActorRef TargetRef = Shot.bDirect ? FEISavedMissileActorRef{} : RefTo(Victim, Shot.TargetKey);
		if ((Shooter && SourceRef.Kind == EISavedMissileActorKind::None)
			|| (!Shot.bDirect && TargetRef.Kind == EISavedMissileActorKind::None)) continue;

		FEISavedPhysicalShot& Saved = Out.AddDefaulted_GetRef();
		Saved.Source = SourceRef;
		Saved.Target = TargetRef;
		Saved.Position = Shot.GetActorLocation();
		Saved.bDirect = Shot.bDirect;
		Saved.bHit = Shot.bHit;
		if (Shot.bDirect)
		{
			Saved.Direction = Shot.DirectDirection;
			Saved.Remaining = Shot.Remaining;
			Saved.LaunchWeaponInstance = Shot.LaunchWeaponInstance;
			if (const auto& Accuracy = Shot.DirectRecord.accuracy)
			{
				Saved.bHasLaunchAccuracy = true;
				Saved.LaunchAttackRating = Accuracy->rating;
				Saved.LaunchHitRandom = Accuracy->spread;
			}
		}
		Saved.RawDamage = Shot.DirectRecord.raw;
		Saved.DamageTypes.Append(Shot.DirectRecord.types.data(), int32(Shot.DirectRecord.types.size()));
		Saved.Aim = Shot.DirectRecord.aim;
		Saved.bAllLocations = Shot.DirectRecord.allLocations;
	}
}

void AEIMissile::RestoreRunning(UWorld* World, const TArray<FEISavedPhysicalShot>& In,
	TFunctionRef<AEIUnit*(const FEISavedMissileActorRef&)> UnitOf)
{
	const auto IsHere = [World](const AEIUnit* U)
	{
		return IsValid(U) && !U->IsActorBeingDestroyed() && U->GetWorld() == World;
	};
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	for (const FEISavedPhysicalShot& Saved : In)
	{
		ei::direct::Shot Record;
		if (Saved.Position.ContainsNaN() || !FMath::IsFinite(Saved.RawDamage) || Saved.RawDamage < 0.0f
			|| Saved.DamageTypes.Num() != int32(Record.types.size())
			|| Saved.DamageTypes.ContainsByPredicate([](float Factor) { return !FMath::IsFinite(Factor); })
			|| Saved.Aim < -1 || Saved.Aim >= 6) continue;
		// A guest's hero is never here yet at a load: ResumeWaiting resolves it.
		const bool bSourceWaits = Saved.Source.Kind == EISavedMissileActorKind::Guest;
		const bool bTargetWaits = !Saved.bDirect && Saved.Target.Kind == EISavedMissileActorKind::Guest;
		const bool bHasSource = !bSourceWaits && Saved.Source.Kind != EISavedMissileActorKind::None;
		AEIUnit* Shooter = bHasSource ? UnitOf(Saved.Source) : nullptr;
		if (bHasSource && !IsHere(Shooter)) continue;
		AEIUnit* Victim = nullptr;
		if (Saved.bDirect)
		{
			if ((!Shooter && !bSourceWaits) || !Saved.Direction.IsNormalized() || !FMath::IsFinite(Saved.Remaining)
				|| Saved.Remaining <= 0.0f || Saved.Remaining > 10000.0f) continue;
		}
		else if (!bTargetWaits)
		{
			Victim = Saved.Target.Kind != EISavedMissileActorKind::None ? UnitOf(Saved.Target) : nullptr;
			if (!IsHere(Victim) || !Victim->IsAlive()) continue;
		}

		if (AEIMissile* Shot = World->SpawnActor<AEIMissile>(Saved.Position, FRotator::ZeroRotator, Spawn))
		{
			Shot->Source = Shooter;
			Shot->Target = Victim;
			Shot->bDirect = Saved.bDirect;
			Shot->bHit = Saved.bHit;
			Record.raw = Saved.RawDamage;
			Record.aim = Saved.Aim;
			Record.allLocations = Saved.bAllLocations;
			for (int32 I = 0; I < Saved.DamageTypes.Num(); ++I) Record.types[I] = Saved.DamageTypes[I];
			if (Saved.bDirect && Saved.bHasLaunchAccuracy && FMath::IsFinite(Saved.LaunchHitRandom)
				&& Saved.LaunchHitRandom >= 0.0f && double(Saved.LaunchHitRandom) < double(MAX_int32))
				Record.accuracy = ei::direct::Accuracy{Saved.LaunchAttackRating, Saved.LaunchHitRandom};
			Shot->DirectRecord = Record;
			Shot->DirectDirection = Saved.Direction;
			Shot->Remaining = Saved.Remaining;
			Shot->LaunchWeaponInstance = Saved.LaunchWeaponInstance;
			Shot->PrepareVisual();
			Shot->Aim(Saved.bDirect ? Saved.Position + Saved.Direction : Shot->Goal());
			if (bSourceWaits) Shot->SourceKey = Saved.Source.Guest;
			if (bTargetWaits) Shot->TargetKey = Saved.Target.Guest;
			Shot->SetActorHiddenInGame(Shot->IsWaiting());
		}
	}
}

void AEIMissile::ResumeWaiting(UWorld* World, TFunctionRef<AEIUnit*(const FString&, bool&)> HeroOf, TFunctionRef<bool(const FString&)> Replaced)
{
	// The hero in place of its key, once its body stands here; true while the shot must wait for it.
	const auto Awaits = [&HeroOf](FString& Key, TWeakObjectPtr<AEIUnit>& Unit, bool bNeeded)
	{
		if (Key.IsEmpty()) return false;
		bool bOnWay = false;
		AEIUnit* Hero = HeroOf(Key, bOnWay);
		if (!Hero) return bOnWay || bNeeded;
		Unit = Hero;
		Key.Reset();
		return false;
	};
	for (TActorIterator<AEIMissile> It(World); It; ++It)
	{
		AEIMissile& Shot = **It;
		if (Shot.IsActorBeingDestroyed() || !Shot.IsWaiting()) continue;
		const bool bForTarget = Awaits(Shot.TargetKey, Shot.Target, true);
		const bool bForSource = Awaits(Shot.SourceKey, Shot.Source, Shot.bDirect);
		if (bForTarget || bForSource)
		{
			if (Replaced(Shot.TargetKey) || Replaced(Shot.SourceKey)) Shot.Destroy();
			continue;
		}
		Shot.SourceKey.Reset();
		const AEIUnit* Victim = Shot.Target.Get();
		if (!Shot.bDirect && (!Victim || !Victim->IsAlive()))
		{
			Shot.Destroy();  // as a shot at a dead body is not saved
			continue;
		}
		Shot.SetActorHiddenInGame(false);
		Shot.Aim(Shot.bDirect ? Shot.GetActorLocation() + Shot.DirectDirection : Shot.Goal());
	}
}

void AEIMissile::Launch(AEIUnit* Shooter, AEIUnit* InTarget, bool bInHit, const ei::direct::Shot& Record)
{
	DirectRecord = Record;
	Source = Shooter;
	Target = InTarget;
	bHit = bInHit;
	++Launched;
	PrepareVisual();
	Aim(Goal());
}


void AEIMissile::PrepareVisual()
{
	if (UMaterialInterface* Base = Shaft->GetMaterial(0))
	{
		UMaterialInstanceDynamic* M = Shaft->CreateDynamicMaterialInstance(0, Base);
		M->SetVectorParameterValue(TEXT("Color"), FLinearColor(FColor::FromHex(TEXT("734D26"))));  // 0.45, 0.3, 0.15
	}
}

void AEIMissile::BeginReplicaVisual(bool bDirectShot)
{
	bReplicaVisual = true;
	bDirect = bDirectShot;
	SetActorTickEnabled(false);
	SetActorEnableCollision(false);
	PrepareVisual();
}

bool AEIMissile::VisibleToCoop() const
{
	const AEIUnit* Shooter = Source.Get();
	return !bReplicaVisual && !IsWaiting() && (!Shooter || (!Shooter->bFogged && !Shooter->bScriptHidden));
}
void AEIMissile::LaunchDirect(AEIUnit* Shooter, const FVector& Direction, const ei::direct::Shot& Record, float RangeCm,
    TOptional<FGuid> CommittedWeapon)
{
    Source=Shooter; bDirect=true; DirectDirection=Direction.GetSafeNormal();
    LaunchWeaponInstance = CommittedWeapon.IsSet() ? CommittedWeapon.GetValue() : Shooter ? Shooter->RememberHeldWeapon() : FGuid();
    DirectRecord=Record; Remaining=FMath::Clamp(RangeCm,100.f,10000.f);
    ++Launched; ++DirectLaunched; PrepareVisual(); Aim(GetActorLocation()+DirectDirection);
}
void AEIMissile::TickDirect(float DeltaSeconds)
{
    AEIUnit* Shooter=Source.Get();
    if(!Shooter || Shooter->GetWorld()!=GetWorld() || !EIArenaHooks::Scope(Shooter,Shooter,true)
        || !EIArenaHooks::Active(Shooter)) { Destroy(); return; }
    const float Distance=FMath::Min(Remaining,2800.f*FMath::Max(0.f,DeltaSeconds));
    const FVector Start=GetActorLocation(), End=Start+DirectDirection*Distance;
    const float Wall=EIDirectAim::SceneFraction(GetWorld(),Shooter,Start,End);
    float Fraction=Wall;
    AEIUnit* Victim=EIDirectAim::RayBody(GetWorld(),Shooter,Start,End,Fraction);
    SetActorLocation(FMath::Lerp(Start,End,Fraction)); Aim(GetActorLocation()+DirectDirection);
    Remaining-=Distance;
    if(Victim)
    {
        ++Arrived; ++DirectArrived;
        if(AEIUnitAI* AI=Cast<AEIUnitAI>(Shooter->GetController())) AI->DirectMissileContact(Victim, DirectRecord, LaunchWeaponInstance);
        Destroy();
    }
    else if(Wall<1.f || Remaining<=0.f)
    {
        DirectBlocked+=Wall<1.f; DirectExpired+=Wall>=1.f;
        Destroy();
    }
}

void AEIMissile::Aim(const FVector& At)
{
	// The cylinder's Z axis along the flight: pitch -90 turns Z onto X first.
	const FVector Dir = (At - GetActorLocation()).GetSafeNormal();
	if (!Dir.IsNearlyZero())
	{
		SetActorRotation(Dir.ToOrientationQuat() * FQuat(FRotator(-90.0f, 0.0f, 0.0f)));
	}
}

FVector AEIMissile::Goal() const
{
	const AEIUnit* T = Target.Get();
	if (!T)
	{
		return GetActorLocation();
	}
	// The target's centre (the capsule's foot point + 1 m in the remake's
	// ground-origin space) + 1 m.
	return T->GetActorLocation() - FVector(0, 0, T->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()) + FVector(0, 0, 100.0f);
}

void AEIMissile::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bReplicaVisual || IsWaiting() || GetNetMode() == NM_Client) return;
    if(bDirect) { TickDirect(DeltaSeconds); return; }
	AEIUnit* T = Target.Get();
	if (EIArenaHooks::IsArena(this) && !EIArenaHooks::Scope(Source.Get(), T, true)) { Destroy(); return; }
	if (!T)
	{
		Destroy();  // the target left the world (a removed body)
		return;
	}
	const FVector G = Goal(), P = GetActorLocation();
	// UE centimetres to the rule's metres and back.
	const ei::play::MissileStep S = ei::play::missileStep({float(P.X / 100.0), float(P.Y / 100.0), float(P.Z / 100.0)},
		{float(G.X / 100.0), float(G.Y / 100.0), float(G.Z / 100.0)}, DeltaSeconds);
	if (S.arrived)
	{
		++Arrived;
		if (T->IsAlive())
		{
			AEIUnit* Shooter = Source.Get();
			if (bHit)
			{
				// Combat.melee with the shot's record, the shooter looked up by id.
				if (AEIUnitAI* ShooterAI = Shooter ? Cast<AEIUnitAI>(Shooter->GetController()) : nullptr)
				{
					ShooterAI->ShotArrives(T, DirectRecord);
				}
				else
				{
					// A shooter gone by now still hits with the record it carries (553f40 with no attacker, combat.gd
					// melee(null)): the struck armour's spells, the aimed part, worn armour and its wear, as a shot whose
					// shooter is present; no weapon wears (Port audit AUD-4589d6e: natural armour and a torso hit).
					T->ArmorSpells(true);
					if (T->IsAlive())
					{
						AEIUnitAI::ApplyLandedHit(nullptr, T, DirectRecord.raw, DirectRecord.types, DirectRecord.aim, false, 1.0f,
							(G - P).GetSafeNormal(), false, DirectRecord.allLocations);
					}
				}
			}
			else if (AEIUnitAI* AI = !bHit ? Cast<AEIUnitAI>(T->GetController()) : nullptr)
			{
				AI->HateAttacker(Shooter);
				AI->OnAttacked(Shooter);  // Combat.missed: the target answers a miss too
			}
		}
		Destroy();
		return;
	}
	SetActorLocation(FVector(S.at.x, S.at.y, S.at.z) * 100.0f);
	Aim(G);
}
