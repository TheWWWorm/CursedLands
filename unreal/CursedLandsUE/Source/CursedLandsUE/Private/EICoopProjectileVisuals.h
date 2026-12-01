#pragma once

#include "CoreMinimal.h"
#include "EICoopGuestTypes.h"

class AEIMissile;
class UWorld;

namespace EICoopProjectileVisuals
{
constexpr int32 MaxVisuals = 16;

struct FPose
{
	int64 Id = 0;
	bool bDirect = false;
	FVector At = FVector::ZeroVector;
	FRotator Rotation = FRotator::ZeroRotator;

	bool operator==(const FPose& Other) const
	{
		return Id == Other.Id && bDirect == Other.bDirect && At == Other.At && Rotation == Other.Rotation;
	}
};

class FAuthority
{
public:
	void Capture(UWorld& World, double Now);
	int64 Revision() const { return Version; }
	FEICoopGuestEvent Encode(int64 Epoch, int64 Baseline) const;

private:
	TMap<TWeakObjectPtr<AEIMissile>, int64> Ids;
	TArray<FPose> Poses;
	int64 NextId = 1;
	int64 Version = 0;
	double NextCapture = 0.0;
};

bool Decode(const FEICoopGuestEvent& Event, TArray<FPose>& Out);
}
