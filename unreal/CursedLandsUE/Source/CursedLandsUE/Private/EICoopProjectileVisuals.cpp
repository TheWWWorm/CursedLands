#include "EICoopProjectileVisuals.h"
#include "EICoopSessionPlayerController.h"
#include "EIMissile.h"
#include "Engine/World.h"
#include "EngineUtils.h"

namespace EICoopProjectileVisuals
{
namespace
{
constexpr double CapturePeriod = 0.05;
constexpr int32 PoseValues = 6;
constexpr int32 HeaderValues = 2;
}

void FAuthority::Capture(UWorld& World, double Now)
{
	if (Now < NextCapture || Version == MAX_int64)
	{
		return;
	}
	NextCapture = Now + CapturePeriod;
	for (auto It = Ids.CreateIterator(); It; ++It)
	{
		const AEIMissile* Missile = It.Key().Get();
		if (!Missile || Missile->IsActorBeingDestroyed())
		{
			It.RemoveCurrent();
		}
	}
	TArray<FPose> Current;
	for (TActorIterator<AEIMissile> It(&World); It; ++It)
	{
		const AEIMissile* Missile = *It;
		if (Missile->IsActorBeingDestroyed() || !Missile->VisibleToCoop())
		{
			continue;
		}
		const TWeakObjectPtr<AEIMissile> Key(*It);
		int64* Id = Ids.Find(Key);
		if (!Id)
		{
			if (NextId == MAX_int64) continue;
			Id = &Ids.Add(Key, NextId++);
		}
		Current.Add({*Id, Missile->IsDirectShot(), Missile->GetActorLocation(), Missile->GetActorRotation()});
	}
	// A stable set under load keeps older observed arrows from blinking in and out.
	Current.Sort([](const FPose& A, const FPose& B) { return A.Id < B.Id; });
	if (Current.Num() > MaxVisuals)
	{
		Current.SetNum(MaxVisuals, EAllowShrinking::No);
	}
	if (Current != Poses)
	{
		Poses = MoveTemp(Current);
		++Version;
	}
}

FEICoopGuestEvent FAuthority::Encode(int64 Epoch, int64 Baseline) const
{
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::WeaponProjectiles;
	Event.Entity = Epoch;
	Event.Entities.Reserve(HeaderValues + Poses.Num());
	Event.Entities.Add(Baseline);
	Event.Entities.Add(Version);
	Event.Slots.Reserve(Poses.Num());
	Event.Hours.Reserve(Poses.Num() * PoseValues);
	for (const FPose& Pose : Poses)
	{
		Event.Entities.Add(Pose.Id);
		Event.Slots.Add(Pose.bDirect ? 1 : 0);
		Event.Hours.Append({
			float(Pose.At.X), float(Pose.At.Y), float(Pose.At.Z),
			float(Pose.Rotation.Pitch), float(Pose.Rotation.Yaw), float(Pose.Rotation.Roll)
		});
	}
	return Event;
}

bool Decode(const FEICoopGuestEvent& Event, TArray<FPose>& Out)
{
	const int32 Count = Event.Slots.Num();
	if (Event.Kind != EEICoopGuestEvent::WeaponProjectiles || Event.Entity <= 0 || Count > MaxVisuals
		|| Event.Entities.Num() != HeaderValues + Count || Event.Hours.Num() != PoseValues * Count
		|| Event.Entities[0] <= 0 || Event.Entities[1] <= 0)
	{
		return false;
	}
	Out.Reset(Count);
	int64 Previous = 0;
	for (int32 I = 0; I < Count; ++I)
	{
		const int64 Id = Event.Entities[I + HeaderValues];
		const int32 Kind = Event.Slots[I];
		const float* Values = Event.Hours.GetData() + I * PoseValues;
		bool bPoseValid = true;
		for (int32 J = 0; J < PoseValues; ++J)
		{
			const float Limit = J < 3 ? 1.0e8f : 360.0f;
			bPoseValid &= FMath::IsFinite(Values[J]) && FMath::Abs(Values[J]) <= Limit;
		}
		if (Id <= Previous || Kind < 0 || Kind > 1 || !bPoseValid)
		{
			Out.Reset();
			return false;
		}
		Out.Add({Id, Kind != 0, FVector(Values[0], Values[1], Values[2]), FRotator(Values[3], Values[4], Values[5])});
		Previous = Id;
	}
	return true;
}

void Show(UWorld& World, const TArray<FPose>& Poses, FShown& Shown)
{
	TSet<int64> Active;
	FActorSpawnParameters Spawn;
	Spawn.ObjectFlags |= RF_Transient;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	for (const FPose& Pose : Poses)
	{
		Active.Add(Pose.Id);
		AEIMissile* Visual = Shown.FindRef(Pose.Id).Get();
		if (Visual)
		{
			Visual->SetActorLocationAndRotation(Pose.At, Pose.Rotation);
		}
		else if ((Visual = World.SpawnActor<AEIMissile>(Pose.At, Pose.Rotation, Spawn)))
		{
			Visual->BeginReplicaVisual(Pose.bDirect);
			Shown.Add(Pose.Id, Visual);
		}
	}
	for (auto It = Shown.CreateIterator(); It; ++It)
	{
		if (Active.Contains(It.Key())) continue;
		if (AEIMissile* Visual = It.Value().Get()) Visual->Destroy();
		It.RemoveCurrent();
	}
}

void Clear(FShown& Shown)
{
	for (const auto& Pair : Shown)
		if (AEIMissile* Visual = Pair.Value.Get()) Visual->Destroy();
	Shown.Reset();
}
}

void AEICoopSessionPlayerController::ApplyProjectileVisuals(const FEICoopGuestEvent& Event)
{
	using namespace EICoopProjectileVisuals;
	TArray<FPose> Poses;
	if (Event.Entity != PendingGameplay.Epoch || !Decode(Event, Poses)
		|| Event.Entities[0] != PendingGameplay.Baseline
		|| Event.Entities[1] < ProjectileVisualRevision
		|| (ProjectileVisualBaseline == Event.Entities[0] && ProjectileVisualRevision == Event.Entities[1]))
	{
		return;
	}
	ProjectileVisualBaseline = Event.Entities[0];
	ProjectileVisualRevision = Event.Entities[1];
	Show(*GetWorld(), Poses, ProjectileVisuals);
}

void AEICoopSessionPlayerController::ResetProjectileVisuals()
{
	EICoopProjectileVisuals::Clear(ProjectileVisuals);
	ProjectileVisualBaseline = ProjectileVisualRevision = 0;
}
