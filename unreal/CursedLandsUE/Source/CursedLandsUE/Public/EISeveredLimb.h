#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EISeveredLimb.generated.h"

class UBoxComponent;
class UStaticMeshComponent;

// A severed limb thrown off the body (the remake's SeveredLimb, option
// gfx_severed_limbs; the original keeps the part on the figure). Here it is a
// Chaos rigid body: a box around the copied part meshes, launched outward and
// up with a spin (ei::play::limbThrow), resting 30 s and then sinking 0.35 m
// over 2 s before it is removed. It blocks the world but not pawns.
UCLASS()
class CURSEDLANDSUE_API AEISeveredLimb : public AActor
{
	GENERATED_BODY()

public:
	AEISeveredLimb();

	// Copies the part meshes (their world transforms and materials), sizes the
	// box round them and launches it; velocity in cm/s, spin in rad/s.
	void Launch(const TArray<UStaticMeshComponent*>& Parts, const FVector& Velocity, float Spin);

	virtual void Tick(float DeltaSeconds) override;

	UPROPERTY(VisibleAnywhere, Category = "EI")
	TObjectPtr<UBoxComponent> Box;

	static int32 Thrown;

private:
	float Age = 0.0f;
	float SinkFrom = 0.0f;
	bool bSinking = false;
};
